#include "web/HttpServer.hpp"

#include <array>
#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstring>

#include "FreeRTOS.h"
/* cyw43.h ships without C++ linkage guards; only its static-inline helpers
 * link without this. */
extern "C" {
#include "cyw43.h"
}
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "task.h"

#include "network/DhcpServer.hpp"
#include "web/HttpRequest.hpp"
#include "web/RouteTable.hpp"
#include "web/WebAssets.hpp"

namespace gasb::web {
namespace {

constexpr std::uint16_t kHttpPort = 80U;
constexpr std::uint32_t kLoopDelayMs = 10U;
constexpr std::size_t kAssetChunk = 512U;

struct ClientSlot final {
    // One slot owns every byte of state for one client.  The arrays are part of
    // the slot rather than heap allocations, which puts a hard upper bound on
    // both RAM use and the number of clients that can consume it.
    int socket{-1};
    std::array<char, HttpServer::kRequestCapacity> request{};
    std::array<char, HttpServer::kResponseCapacity> response{};
    std::size_t request_length{0U};
    std::uint32_t deadline_ms{0U};
    std::uint32_t next_event_ms{0U};
    bool event_stream{false};
};

[[nodiscard]] std::uint32_t NowMs() noexcept {
    return to_ms_since_boot(get_absolute_time());
}

[[nodiscard]] std::uint32_t NowUs() noexcept {
    return static_cast<std::uint32_t>(time_us_64());
}

void Close(ClientSlot& client) noexcept {
    if (client.socket >= 0) {
        (void)lwip_close(client.socket);
    }
    client = ClientSlot{};
}

[[nodiscard]] bool WouldBlock() noexcept {
    return errno == EWOULDBLOCK || errno == EAGAIN;
}

[[nodiscard]] bool SendExact(int socket, const char* data, std::size_t length) noexcept {
    std::size_t sent = 0U;
    while (sent < length) {
        const int result = lwip_send(socket, data + sent, length - sent, 0);
        if (result <= 0)
            return false;
        sent += static_cast<std::size_t>(result);
    }
    return true;
}

void SendErrorAndClose(ClientSlot& client, int code, const char* reason,
                       const char* detail) noexcept {
    const int length =
        std::snprintf(client.response.data(), client.response.size(),
                      "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n"
                      "Connection: close\r\nCache-Control: no-store\r\n\r\n"
                      "{\"error\":\"%s\"}",
                      code, reason, std::strlen(detail) + 12U, detail);
    if (length > 0 && static_cast<std::size_t>(length) < client.response.size()) {
        (void)SendExact(client.socket, client.response.data(), static_cast<std::size_t>(length));
    }
    Close(client);
}

[[nodiscard]] bool SendAsset(ClientSlot& client, const WebAsset& asset) noexcept {
    const int header_length = std::snprintf(
        client.response.data(), client.response.size(),
        "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
        asset.content_type, asset.size);
    if (header_length <= 0 || static_cast<std::size_t>(header_length) >= client.response.size() ||
        !SendExact(client.socket, client.response.data(),
                   static_cast<std::size_t>(header_length))) {
        return false;
    }
    std::size_t offset = 0U;
    while (offset < asset.size) {
        const std::size_t remaining = asset.size - offset;
        const std::size_t chunk = remaining < kAssetChunk ? remaining : kAssetChunk;
        if (!SendExact(client.socket, asset.data + offset, chunk))
            return false;
        offset += chunk;
    }
    return true;
}

using JsonCallback = bool (*)(JsonWriter& json) noexcept;

[[nodiscard]] bool SendJson(ClientSlot& client, JsonCallback callback) noexcept {
    constexpr std::size_t kHeaderReserve = 256U;
    JsonWriter json(client.response.data() + kHeaderReserve,
                    client.response.size() - kHeaderReserve);
    if (!callback(json) || !json.Ok())
        return false;
    const int header_length = std::snprintf(
        client.response.data(), kHeaderReserve,
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
        json.Size());
    return header_length > 0 && static_cast<std::size_t>(header_length) < kHeaderReserve &&
           SendExact(client.socket, client.response.data(),
                     static_cast<std::size_t>(header_length)) &&
           SendExact(client.socket, json.Data(), json.Size());
}

[[nodiscard]] bool StartEventStream(ClientSlot& client, std::uint32_t now_ms) noexcept {
    constexpr char kHeaders[] =
        "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
        "Connection: keep-alive\r\nX-Accel-Buffering: no\r\n\r\n";
    if (!SendExact(client.socket, kHeaders, sizeof(kHeaders) - 1U))
        return false;
    client.event_stream = true;
    client.next_event_ms = now_ms;
    return true;
}

[[nodiscard]] bool SendEvent(ClientSlot& client, JsonCallback callback) noexcept {
    JsonWriter json(client.response.data(), client.response.size());
    if (!callback(json) || !json.Ok())
        return false;
    return SendExact(client.socket, "data: ", 6U) &&
           SendExact(client.socket, json.Data(), json.Size()) &&
           SendExact(client.socket, "\n\n", 2U);
}

[[nodiscard]] int CreateListener() noexcept {
    const int listener = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0)
        return -1;
    int enabled = 1;
    (void)lwip_setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(kHttpPort);
    address.sin_addr.s_addr = PP_HTONL(INADDR_ANY);
    if (lwip_bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
        lwip_listen(listener, static_cast<int>(HttpServer::kClientLimit)) != 0 ||
        lwip_fcntl(listener, F_SETFL, O_NONBLOCK) != 0) {
        (void)lwip_close(listener);
        return -1;
    }
    return listener;
}

[[nodiscard]] ClientSlot* FreeClient(
    std::array<ClientSlot, HttpServer::kClientLimit>& clients) noexcept {
    for (auto& client : clients) {
        if (client.socket < 0)
            return &client;
    }
    return nullptr;
}

void AcceptClient(int listener, std::array<ClientSlot, HttpServer::kClientLimit>& clients,
                  std::uint32_t deadline_ms) noexcept {
    sockaddr_in address{};
    socklen_t length = sizeof(address);
    const int socket = lwip_accept(listener, reinterpret_cast<sockaddr*>(&address), &length);
    if (socket < 0)
        return;
    if (lwip_fcntl(socket, F_SETFL, O_NONBLOCK) != 0) {
        (void)lwip_close(socket);
        return;
    }
    ClientSlot* slot = FreeClient(clients);
    if (slot == nullptr) {
        constexpr char kBusy[] =
            "HTTP/1.1 429 Too Many Requests\r\nContent-Type: application/json\r\n"
            "Content-Length: 16\r\nConnection: close\r\n\r\n{\"error\":\"busy\"}";
        (void)SendExact(socket, kBusy, sizeof(kBusy) - 1U);
        (void)lwip_close(socket);
        return;
    }
    slot->socket = socket;
    slot->deadline_ms = NowMs() + deadline_ms;
}

[[nodiscard]] bool HeaderComplete(const ClientSlot& client) noexcept {
    if (client.request_length < 4U)
        return false;
    for (std::size_t index = 0U; index <= client.request_length - 4U; ++index) {
        if (std::memcmp(client.request.data() + index, "\r\n\r\n", 4U) == 0)
            return true;
    }
    return false;
}

void Dispatch(ClientSlot& client, const HttpServerContext& context, std::uint32_t now_ms) noexcept {
    const auto parsed = HttpRequestParser::Parse(client.request.data(), client.request_length);
    if (!parsed) {
        switch (parsed.error) {
            case HttpParseError::TooLarge:
                SendErrorAndClose(client, 413, "Payload Too Large", "request_too_large");
                return;
            case HttpParseError::UnsupportedMethod:
                SendErrorAndClose(client, 405, "Method Not Allowed", "method_not_allowed");
                return;
            case HttpParseError::Incomplete:
                return;
            case HttpParseError::Malformed:
            case HttpParseError::InvalidPath:
            case HttpParseError::None:
                SendErrorAndClose(client, 400, "Bad Request", "bad_request");
                return;
        }
    }
    const RouteDefinition* route =
        RouteTable::Find(parsed.request.method, parsed.request.path.data());
    if (route == nullptr) {
        SendErrorAndClose(client, 404, "Not Found", "not_found");
        return;
    }

    bool sent = false;
    switch (route->id) {
        case RouteId::Dashboard:
            sent = SendAsset(client, DashboardAsset());
            break;
        case RouteId::Css:
            sent = SendAsset(client, CssAsset());
            break;
        case RouteId::JavaScript:
            sent = SendAsset(client, JavaScriptAsset());
            break;
        case RouteId::Status:
            sent = SendJson(client, context.write_status);
            break;
        case RouteId::Health:
            sent = SendJson(client, context.write_health);
            break;
        case RouteId::Tasks:
            sent = SendJson(client, context.write_tasks);
            break;
        case RouteId::Rc:
            sent = SendJson(client, context.write_rc);
            break;
        case RouteId::Telemetry:
            sent = SendJson(client, context.write_telemetry);
            break;
        case RouteId::Battery:
            sent = SendJson(client, context.write_battery);
            break;
        case RouteId::Barometer:
            sent = SendJson(client, context.write_barometer);
            break;
        case RouteId::Gps:
            sent = SendJson(client, context.write_gps);
            break;
        case RouteId::Imu:
            sent = SendJson(client, context.write_imu);
            break;
        case RouteId::Events:
            if (StartEventStream(client, now_ms))
                return;
            break;
    }
    (void)sent;
    Close(client);
}

void ServiceClient(ClientSlot& client, const HttpServerContext& context, std::uint32_t now_ms,
                   std::uint32_t event_period_ms) noexcept {
    if (client.socket < 0)
        return;
    if (client.event_stream) {
        if (static_cast<std::int32_t>(now_ms - client.next_event_ms) >= 0) {
            if (!SendEvent(client, context.write_events)) {
                Close(client);
                return;
            }
            client.next_event_ms = now_ms + event_period_ms;
        }
        return;
    }
    if (static_cast<std::int32_t>(now_ms - client.deadline_ms) >= 0) {
        SendErrorAndClose(client, 408, "Request Timeout", "request_timeout");
        return;
    }
    const std::size_t available = client.request.size() - client.request_length;
    const int received =
        lwip_recv(client.socket, client.request.data() + client.request_length, available, 0);
    if (received > 0) {
        client.request_length += static_cast<std::size_t>(received);
        if (HeaderComplete(client)) {
            const std::uint32_t started_us = NowUs();
            Dispatch(client, context, now_ms);
            context.request_timing(NowUs() - started_us);
        } else if (client.request_length == client.request.size()) {
            SendErrorAndClose(client, 413, "Payload Too Large", "request_too_large");
        }
    } else if (received == 0 || !WouldBlock()) {
        Close(client);
    }
}

void CloseAll(int& listener, std::array<ClientSlot, HttpServer::kClientLimit>& clients) noexcept {
    for (auto& client : clients) Close(client);
    if (listener >= 0) {
        (void)lwip_close(listener);
        listener = -1;
    }
}

}  // namespace

[[noreturn]] void HttpServer::Run(const HttpServerContext& context) noexcept {
    // This function is the Http FreeRTOS task's entire body.  Its locals live
    // on that task's static stack for the lifetime of the server; there is no
    // per-request `new`/`delete` path.  The 10 ms delay at the bottom yields to
    // higher-priority work and prevents an idle network server from spinning.
    std::array<ClientSlot, kClientLimit> clients{};
    int listener = -1;
    bool initialized = false;
    bool ap_active = false;
    network::DhcpServer dhcp_server{};

    while (true) {
        bool wanted = context.wifi_requested() && context.wifi_permitted();
        if (wanted && !initialized) {
            initialized = cyw43_arch_init() == 0;
            if (initialized) {
                TaskHandle_t const tcpip_task = xTaskGetHandle("LwipTcpip");
                if (tcpip_task == nullptr) {
                    initialized = false;
                    cyw43_arch_deinit();
                } else {
                    // lwIP owns its TCP/IP thread.  It must stay on Core 0
                    // with CYW43 and this maintenance service, never on the
                    // deterministic Core 1 domain.
                    vTaskCoreAffinitySet(tcpip_task, 1U << 0U);
                }
            }
            context.network_changed(false, initialized);
            wanted = context.wifi_requested() && context.wifi_permitted();
            if (!initialized) {
                std::printf("wifi: CYW43/lwIP initialization failed; retrying\n");
                vTaskDelay(pdMS_TO_TICKS(1000U));
                continue;
            }
        }
        if (wanted && initialized && !ap_active) {
            char suffix[24]{};
            char wifi_password[64]{};
            if (!context.string_parameter(8U, suffix, sizeof(suffix)) ||
                !context.string_parameter(9U, wifi_password, sizeof(wifi_password))) {
                context.network_changed(false, false);
                vTaskDelay(pdMS_TO_TICKS(1000U));
                continue;
            }
            char ssid[33]{};
            const int ssid_length = std::snprintf(ssid, sizeof(ssid), "GASB-ONE-%s", suffix);
            if (ssid_length <= 0 || static_cast<std::size_t>(ssid_length) >= sizeof(ssid)) {
                context.network_changed(false, false);
                vTaskDelay(pdMS_TO_TICKS(1000U));
                continue;
            }
            cyw43_wifi_ap_set_channel(&cyw43_state, context.unsigned_parameter(5U));
            cyw43_arch_enable_ap_mode(ssid, wifi_password, CYW43_AUTH_WPA2_AES_PSK);
            /* The SDK default PM (CYW43_PERFORMANCE_PM) leaves PM2 doze enabled,
             * which lets the radio sleep between beacons even in AP role and drop
             * client uplink frames: stations associate in-firmware, but their
             * DHCPDISCOVER never reaches the host. The maintenance AP runs on
             * bench/USB power, so radio power saving buys nothing here. */
            cyw43_wifi_pm(&cyw43_state, CYW43_NONE_PM);
            std::memset(wifi_password, 0, sizeof(wifi_password));
            ip_addr_t gateway{};
            ip_addr_t netmask{};
            IP4_ADDR(ip_2_ip4(&gateway), 192U, 168U, 4U, 1U);
            IP4_ADDR(ip_2_ip4(&netmask), 255U, 255U, 255U, 0U);
            cyw43_arch_lwip_begin();
            const bool dhcp_started =
                dhcp_server.Start(&cyw43_state.netif[CYW43_ITF_AP], gateway, netmask);
            cyw43_arch_lwip_end();
            listener = dhcp_started ? CreateListener() : -1;
            ap_active = dhcp_started && listener >= 0;
            context.network_changed(ap_active, ap_active);
            std::printf("wifi: AP %s at 192.168.4.1 channel=%" PRIu32
                        " auth=WPA2 http=ON web_auth=OFF wifi_password=REDACTED\n",
                        ap_active ? "ON" : "FAILED", context.unsigned_parameter(5U));
            if (!ap_active) {
                cyw43_arch_lwip_begin();
                dhcp_server.Stop();
                cyw43_arch_lwip_end();
                cyw43_arch_disable_ap_mode();
                vTaskDelay(pdMS_TO_TICKS(1000U));
            }
        } else if ((!wanted || !context.wifi_permitted()) && ap_active) {
            CloseAll(listener, clients);
            cyw43_arch_lwip_begin();
            dhcp_server.Stop();
            cyw43_arch_lwip_end();
            cyw43_arch_disable_ap_mode();
            ap_active = false;
            context.network_changed(false, true);
            std::printf("wifi: AP OFF\n");
        }

        if (ap_active) {
            const std::uint32_t now_ms = NowMs();
            AcceptClient(listener, clients, context.unsigned_parameter(7U));
            const std::uint32_t rate_hz = context.unsigned_parameter(6U);
            const std::uint32_t event_period_ms = 1000U / (rate_hz == 0U ? 1U : rate_hz);
            for (auto& client : clients) {
                // Sockets are non-blocking, so one slow browser cannot hold
                // the HTTP task inside recv().  Each pass makes bounded
                // progress for every active client slot.
                ServiceClient(client, context, now_ms, event_period_ms);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(kLoopDelayMs));
    }
}

}  // namespace gasb::web
