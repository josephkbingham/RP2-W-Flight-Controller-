/*
 * Bounded C++ adaptation of Raspberry Pi pico-examples' DHCP server, which is
 * derived from MicroPython netutils.
 *
 * Copyright (c) 2018-2019 Damien P. George
 * SPDX-License-Identifier: MIT
 */

#include "network/DhcpServer.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "lwip/ip.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"

namespace gasb::network {
namespace {

constexpr std::uint8_t kBootReply = 2U;
constexpr std::uint8_t kDiscover = 1U;
constexpr std::uint8_t kOffer = 2U;
constexpr std::uint8_t kRequest = 3U;
constexpr std::uint8_t kAcknowledgement = 5U;
constexpr std::uint8_t kOptionSubnetMask = 1U;
constexpr std::uint8_t kOptionRouter = 3U;
constexpr std::uint8_t kOptionDns = 6U;
constexpr std::uint8_t kOptionRequestedIp = 50U;
constexpr std::uint8_t kOptionLeaseTime = 51U;
constexpr std::uint8_t kOptionMessageType = 53U;
constexpr std::uint8_t kOptionServerId = 54U;
constexpr std::uint8_t kOptionEnd = 255U;
constexpr std::uint16_t kServerPort = 67U;
constexpr std::uint16_t kClientPort = 68U;
constexpr std::uint32_t kLeaseSeconds = 24U * 60U * 60U;
constexpr std::uint8_t kLeaseBase = 16U;
constexpr std::size_t kMinimumMessageSize = 243U;
constexpr std::array<std::uint8_t, 4U> kMagicCookie{{99U, 130U, 83U, 99U}};

struct DhcpMessage final {
    std::uint8_t op;
    std::uint8_t hardware_type;
    std::uint8_t hardware_length;
    std::uint8_t hops;
    std::uint32_t transaction_id;
    std::uint16_t seconds;
    std::uint16_t flags;
    std::array<std::uint8_t, 4U> client_address;
    std::array<std::uint8_t, 4U> offered_address;
    std::array<std::uint8_t, 4U> server_address;
    std::array<std::uint8_t, 4U> relay_address;
    std::array<std::uint8_t, 16U> client_hardware_address;
    std::array<std::uint8_t, 64U> server_name;
    std::array<std::uint8_t, 128U> boot_file;
    std::array<std::uint8_t, 312U> options;
};

static_assert(offsetof(DhcpMessage, options) == 236U, "DHCP packet layout must match BOOTP");

[[nodiscard]] std::uint8_t* FindOption(std::uint8_t* options, std::size_t capacity,
                                       std::uint8_t command) noexcept {
    std::size_t index = 0U;
    while (index < capacity && options[index] != kOptionEnd) {
        if (options[index] == 0U) {
            ++index;
            continue;
        }
        if (index + 1U >= capacity) return nullptr;
        const std::size_t option_length = options[index + 1U];
        if (index + 2U + option_length > capacity) return nullptr;
        if (options[index] == command) return options + index;
        index += 2U + option_length;
    }
    return nullptr;
}

[[nodiscard]] bool WriteBytes(std::uint8_t*& output, const std::uint8_t* end,
                              std::uint8_t command, const void* data,
                              std::size_t length) noexcept {
    if (length > 255U || output + 2U + length > end) return false;
    *output++ = command;
    *output++ = static_cast<std::uint8_t>(length);
    std::memcpy(output, data, length);
    output += length;
    return true;
}

[[nodiscard]] bool WriteByte(std::uint8_t*& output, const std::uint8_t* end,
                             std::uint8_t command, std::uint8_t value) noexcept {
    return WriteBytes(output, end, command, &value, 1U);
}

[[nodiscard]] bool WriteU32(std::uint8_t*& output, const std::uint8_t* end,
                            std::uint8_t command, std::uint32_t value) noexcept {
    const std::array<std::uint8_t, 4U> bytes{{
        static_cast<std::uint8_t>(value >> 24U),
        static_cast<std::uint8_t>(value >> 16U),
        static_cast<std::uint8_t>(value >> 8U),
        static_cast<std::uint8_t>(value),
    }};
    return WriteBytes(output, end, command, bytes.data(), bytes.size());
}

[[nodiscard]] bool EmptyMac(const std::array<std::uint8_t, 6U>& mac) noexcept {
    for (const std::uint8_t value : mac) {
        if (value != 0U) return false;
    }
    return true;
}

[[nodiscard]] bool SameMac(const std::array<std::uint8_t, 6U>& lease_mac,
                           const std::uint8_t* client_mac) noexcept {
    return std::memcmp(lease_mac.data(), client_mac, lease_mac.size()) == 0;
}

[[nodiscard]] bool AddressInPool(const std::uint8_t* address,
                                 const ip_addr_t& server_address,
                                 std::size_t* lease_index) noexcept {
    const auto& server_value = ip4_addr_get_u32(ip_2_ip4(&server_address));
    if (std::memcmp(address, &server_value, 3U) != 0 || address[3] < kLeaseBase) return false;
    const std::size_t index = static_cast<std::size_t>(address[3] - kLeaseBase);
    if (index >= DhcpServer::kLeaseCount) return false;
    *lease_index = index;
    return true;
}

void PrintHex(const char* label, const std::uint8_t* bytes, std::size_t length) noexcept {
    std::printf("%s", label);
    for (std::size_t index = 0U; index < length; ++index) {
        std::printf("%s%02x", index == 0U ? "" : ":", static_cast<unsigned>(bytes[index]));
    }
    std::printf("\n");
}

}  // namespace

void DhcpServer::ResetCounters() noexcept {
    received_.store(0U, std::memory_order_relaxed);
    reject_short_.store(0U, std::memory_order_relaxed);
    reject_cookie_.store(0U, std::memory_order_relaxed);
    reject_no_type_.store(0U, std::memory_order_relaxed);
    reject_kind_.store(0U, std::memory_order_relaxed);
    reject_pool_full_.store(0U, std::memory_order_relaxed);
    reject_outside_pool_.store(0U, std::memory_order_relaxed);
    reject_occupied_.store(0U, std::memory_order_relaxed);
    offers_.store(0U, std::memory_order_relaxed);
    acks_.store(0U, std::memory_order_relaxed);
    reply_build_failures_.store(0U, std::memory_order_relaxed);
    response_buffer_failures_.store(0U, std::memory_order_relaxed);
    send_failures_.store(0U, std::memory_order_relaxed);
    last_length_.store(0U, std::memory_order_relaxed);
    last_source_address_.store(0U, std::memory_order_relaxed);
    last_destination_address_.store(0U, std::memory_order_relaxed);
    last_source_port_.store(0U, std::memory_order_relaxed);
    last_message_type_.store(0U, std::memory_order_relaxed);
    for (auto& value : last_head_) value.store(0U, std::memory_order_relaxed);
    for (auto& value : last_options_) value.store(0U, std::memory_order_relaxed);
}

void DhcpServer::PrintCounters() noexcept {
    std::array<std::uint8_t, 28U> head{};
    std::array<std::uint8_t, 16U> options{};
    for (std::size_t index = 0U; index < head.size(); ++index) {
        head[index] = last_head_[index].load(std::memory_order_relaxed);
    }
    for (std::size_t index = 0U; index < options.size(); ++index) {
        options[index] = last_options_[index].load(std::memory_order_relaxed);
    }
    ip4_addr_t source{};
    ip4_addr_t destination{};
    source.addr = last_source_address_.load(std::memory_order_relaxed);
    destination.addr = last_destination_address_.load(std::memory_order_relaxed);
    std::printf("diag: dhcp recv=%lu short=%lu cookie=%lu no_type=%lu kind=%lu"
                " pool_full=%lu outside_pool=%lu occupied=%lu offers=%lu acks=%lu"
                " reply_build_fail=%lu response_buf_fail=%lu send_fail=%lu\n",
                static_cast<unsigned long>(received_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(reject_short_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(reject_cookie_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(reject_no_type_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(reject_kind_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(reject_pool_full_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(reject_outside_pool_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(reject_occupied_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(offers_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(acks_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(reply_build_failures_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(response_buffer_failures_.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(send_failures_.load(std::memory_order_relaxed)));
    std::printf("diag: dhcp_last len=%lu src=%u.%u.%u.%u:%u dst=%u.%u.%u.%u type=%u\n",
                static_cast<unsigned long>(last_length_.load(std::memory_order_relaxed)),
                static_cast<unsigned>(ip4_addr1(&source)),
                static_cast<unsigned>(ip4_addr2(&source)),
                static_cast<unsigned>(ip4_addr3(&source)),
                static_cast<unsigned>(ip4_addr4(&source)),
                static_cast<unsigned>(last_source_port_.load(std::memory_order_relaxed)),
                static_cast<unsigned>(ip4_addr1(&destination)),
                static_cast<unsigned>(ip4_addr2(&destination)),
                static_cast<unsigned>(ip4_addr3(&destination)),
                static_cast<unsigned>(ip4_addr4(&destination)),
                static_cast<unsigned>(last_message_type_.load(std::memory_order_relaxed)));
    PrintHex("diag: dhcp_last_head=", head.data(), head.size());
    PrintHex("diag: dhcp_last_options@236=", options.data(), options.size());
}

bool DhcpServer::Start(netif* interface, const ip_addr_t& address,
                       const ip_addr_t& netmask) noexcept {
    Stop();
    ResetCounters();
    interface_ = interface;
    ip_addr_copy(address_, address);
    ip_addr_copy(netmask_, netmask);
    leases_ = {};
    pcb_ = udp_new_ip_type(IPADDR_TYPE_V4);
    if (pcb_ == nullptr || udp_bind(pcb_, IP_ANY_TYPE, kServerPort) != ERR_OK) {
        Stop();
        return false;
    }
    /* Pico SDK 2.2.0 can report the AP ingress with a different lwIP netif
     * index during the first association. Binding the PCB to that index then
     * drops DHCPDISCOVER before this callback runs. Phase 3 is AP-only, and
     * replies are explicitly sent through ip_current_input_netif(), so a
     * port-only bind is both bounded and unambiguous here. */
    ip_set_option(pcb_, SOF_BROADCAST);
    udp_recv(pcb_, Receive, this);
    const ip4_addr_t* const interface_address = netif_ip4_addr(interface_);
    std::printf("dhcp: listening on %u.%u.%u.%u:%u leases=%zu\n",
                static_cast<unsigned>(ip4_addr1(interface_address)),
                static_cast<unsigned>(ip4_addr2(interface_address)),
                static_cast<unsigned>(ip4_addr3(interface_address)),
                static_cast<unsigned>(ip4_addr4(interface_address)),
                static_cast<unsigned>(kServerPort), kLeaseCount);
    return true;
}

void DhcpServer::Stop() noexcept {
    if (pcb_ != nullptr) {
        udp_remove(pcb_);
        pcb_ = nullptr;
    }
    interface_ = nullptr;
}

void DhcpServer::Receive(void* argument, udp_pcb*, pbuf* packet,
                         const ip_addr_t* source, u16_t source_port) noexcept {
    auto* server = static_cast<DhcpServer*>(argument);
    const std::uint32_t reception = received_.fetch_add(1U, std::memory_order_relaxed) + 1U;
    const std::uint32_t packet_length = packet == nullptr ? 0U : packet->tot_len;
    last_length_.store(packet_length, std::memory_order_relaxed);
    last_source_port_.store(source_port, std::memory_order_relaxed);
    last_source_address_.store(source == nullptr ? 0U : ip_addr_get_ip4_u32(source),
                               std::memory_order_relaxed);
    const ip_addr_t* const current_destination = ip_current_dest_addr();
    last_destination_address_.store(
        current_destination == nullptr ? 0U : ip_addr_get_ip4_u32(current_destination),
        std::memory_order_relaxed);
    last_message_type_.store(0U, std::memory_order_relaxed);

    std::array<std::uint8_t, 28U> captured_head{};
    std::array<std::uint8_t, 16U> captured_options{};
    if (packet != nullptr) {
        (void)pbuf_copy_partial(packet, captured_head.data(), captured_head.size(), 0U);
        if (packet->tot_len > offsetof(DhcpMessage, options)) {
            (void)pbuf_copy_partial(packet, captured_options.data(), captured_options.size(),
                                    offsetof(DhcpMessage, options));
        }
    }
    for (std::size_t index = 0U; index < captured_head.size(); ++index) {
        last_head_[index].store(captured_head[index], std::memory_order_relaxed);
    }
    for (std::size_t index = 0U; index < captured_options.size(); ++index) {
        last_options_[index].store(captured_options[index], std::memory_order_relaxed);
    }

    ip4_addr_t source_address{};
    ip4_addr_t destination_address{};
    source_address.addr = last_source_address_.load(std::memory_order_relaxed);
    destination_address.addr = last_destination_address_.load(std::memory_order_relaxed);
    std::printf("dhcp: rx #%lu len=%lu src=%u.%u.%u.%u:%u dst=%u.%u.%u.%u\n",
                static_cast<unsigned long>(reception), static_cast<unsigned long>(packet_length),
                static_cast<unsigned>(ip4_addr1(&source_address)),
                static_cast<unsigned>(ip4_addr2(&source_address)),
                static_cast<unsigned>(ip4_addr3(&source_address)),
                static_cast<unsigned>(ip4_addr4(&source_address)),
                static_cast<unsigned>(source_port),
                static_cast<unsigned>(ip4_addr1(&destination_address)),
                static_cast<unsigned>(ip4_addr2(&destination_address)),
                static_cast<unsigned>(ip4_addr3(&destination_address)),
                static_cast<unsigned>(ip4_addr4(&destination_address)));
    PrintHex("dhcp: rx head=", captured_head.data(), captured_head.size());
    PrintHex("dhcp: rx options@236=", captured_options.data(), captured_options.size());

    if (server == nullptr || packet == nullptr || packet->tot_len < kMinimumMessageSize) {
        reject_short_.fetch_add(1U, std::memory_order_relaxed);
        std::printf("dhcp: rx rejected reason=short-or-invalid-context minimum=%zu\n",
                    kMinimumMessageSize);
        if (packet != nullptr) pbuf_free(packet);
        return;
    }

    DhcpMessage message{};
    const std::size_t copied = pbuf_copy_partial(packet, &message, sizeof(message), 0U);
    pbuf_free(packet);
    if (copied < kMinimumMessageSize ||
        std::memcmp(message.options.data(), kMagicCookie.data(), kMagicCookie.size()) != 0) {
        reject_cookie_.fetch_add(1U, std::memory_order_relaxed);
        std::printf("dhcp: rx rejected reason=bad-cookie copied=%zu cookie=%02x:%02x:%02x:%02x\n",
                    copied, static_cast<unsigned>(message.options[0]),
                    static_cast<unsigned>(message.options[1]),
                    static_cast<unsigned>(message.options[2]),
                    static_cast<unsigned>(message.options[3]));
        return;
    }

    std::uint8_t* const input_options = message.options.data() + kMagicCookie.size();
    const std::size_t input_capacity = copied - offsetof(DhcpMessage, options) - kMagicCookie.size();
    std::uint8_t* const message_type = FindOption(input_options, input_capacity, kOptionMessageType);
    if (message_type == nullptr || message_type[1] != 1U) {
        reject_no_type_.fetch_add(1U, std::memory_order_relaxed);
        std::printf("dhcp: rx rejected reason=missing-or-malformed-message-type option_bytes=%zu\n",
                    input_capacity);
        return;
    }
    last_message_type_.store(message_type[2], std::memory_order_relaxed);
    std::printf("dhcp: rx parsed op=%u htype=%u hlen=%u type=%u xid=%02x%02x%02x%02x"
                " client=%02x:%02x:%02x:%02x:%02x:%02x\n",
                static_cast<unsigned>(message.op),
                static_cast<unsigned>(message.hardware_type),
                static_cast<unsigned>(message.hardware_length),
                static_cast<unsigned>(message_type[2]),
                static_cast<unsigned>(captured_head[4]),
                static_cast<unsigned>(captured_head[5]),
                static_cast<unsigned>(captured_head[6]),
                static_cast<unsigned>(captured_head[7]),
                static_cast<unsigned>(message.client_hardware_address[0]),
                static_cast<unsigned>(message.client_hardware_address[1]),
                static_cast<unsigned>(message.client_hardware_address[2]),
                static_cast<unsigned>(message.client_hardware_address[3]),
                static_cast<unsigned>(message.client_hardware_address[4]),
                static_cast<unsigned>(message.client_hardware_address[5]));

    const auto* client_mac = message.client_hardware_address.data();
    std::size_t lease_index = kLeaseCount;
    std::uint8_t reply_type = 0U;
    if (message_type[2] == kDiscover) {
        for (std::size_t index = 0U; index < kLeaseCount; ++index) {
            if (SameMac(server->leases_[index].mac, client_mac)) {
                lease_index = index;
                break;
            }
            if (lease_index == kLeaseCount && EmptyMac(server->leases_[index].mac)) {
                lease_index = index;
            }
        }
        if (lease_index == kLeaseCount) {
            reject_pool_full_.fetch_add(1U, std::memory_order_relaxed);
            std::printf("dhcp: DISCOVER rejected; lease pool full\n");
            return;
        }
        reply_type = kOffer;
    } else if (message_type[2] == kRequest) {
        std::uint8_t* const requested = FindOption(input_options, input_capacity, kOptionRequestedIp);
        const std::uint8_t* requested_address = nullptr;
        if (requested != nullptr && requested[1] == 4U) {
            requested_address = requested + 2U;
        } else if (message.client_address[0] != 0U || message.client_address[1] != 0U ||
                   message.client_address[2] != 0U || message.client_address[3] != 0U) {
            requested_address = message.client_address.data();
        }
        if (requested_address == nullptr ||
            !AddressInPool(requested_address, server->address_, &lease_index)) {
            reject_outside_pool_.fetch_add(1U, std::memory_order_relaxed);
            std::printf("dhcp: REQUEST rejected; requested address is outside pool\n");
            return;
        }
        if (!EmptyMac(server->leases_[lease_index].mac) &&
            !SameMac(server->leases_[lease_index].mac, client_mac)) {
            reject_occupied_.fetch_add(1U, std::memory_order_relaxed);
            std::printf("dhcp: REQUEST rejected; requested lease is occupied\n");
            return;
        }
        std::memcpy(server->leases_[lease_index].mac.data(), client_mac,
                    server->leases_[lease_index].mac.size());
        reply_type = kAcknowledgement;
    } else {
        reject_kind_.fetch_add(1U, std::memory_order_relaxed);
        std::printf("dhcp: rx rejected reason=unsupported-message-type type=%u\n",
                    static_cast<unsigned>(message_type[2]));
        return;
    }

    message.op = kBootReply;
    std::memcpy(message.offered_address.data(), &ip4_addr_get_u32(ip_2_ip4(&server->address_)), 4U);
    message.offered_address[3] = static_cast<std::uint8_t>(kLeaseBase + lease_index);

    std::uint8_t* output = message.options.data() + kMagicCookie.size();
    const std::uint8_t* const end = message.options.data() + message.options.size();
    const auto& address_value = ip4_addr_get_u32(ip_2_ip4(&server->address_));
    const auto& netmask_value = ip4_addr_get_u32(ip_2_ip4(&server->netmask_));
    if (!WriteByte(output, end, kOptionMessageType, reply_type) ||
        !WriteBytes(output, end, kOptionServerId, &address_value, 4U) ||
        !WriteBytes(output, end, kOptionSubnetMask, &netmask_value, 4U) ||
        !WriteBytes(output, end, kOptionRouter, &address_value, 4U) ||
        !WriteBytes(output, end, kOptionDns, &address_value, 4U) ||
        !WriteU32(output, end, kOptionLeaseTime, kLeaseSeconds) || output >= end) {
        reply_build_failures_.fetch_add(1U, std::memory_order_relaxed);
        std::printf("dhcp: reply build failed\n");
        return;
    }
    *output++ = kOptionEnd;

    const std::size_t response_length = static_cast<std::size_t>(
        output - reinterpret_cast<std::uint8_t*>(&message));
    pbuf* const response = pbuf_alloc(PBUF_TRANSPORT, static_cast<u16_t>(response_length), PBUF_RAM);
    if (response == nullptr ||
        pbuf_take(response, &message, static_cast<u16_t>(response_length)) != ERR_OK) {
        response_buffer_failures_.fetch_add(1U, std::memory_order_relaxed);
        std::printf("dhcp: reply buffer allocation/copy failed length=%zu\n", response_length);
        if (response != nullptr) pbuf_free(response);
        return;
    }
    ip_addr_t destination{};
    IP4_ADDR(ip_2_ip4(&destination), 255U, 255U, 255U, 255U);
    netif* const input_interface = ip_current_input_netif();
    netif* const output_interface = input_interface != nullptr ? input_interface : server->interface_;
    const err_t send_result = udp_sendto_if(server->pcb_, response, &destination,
                                            kClientPort, output_interface);
    pbuf_free(response);
    if (send_result == ERR_OK) {
        if (reply_type == kOffer) {
            offers_.fetch_add(1U, std::memory_order_relaxed);
        } else {
            acks_.fetch_add(1U, std::memory_order_relaxed);
        }
        std::printf("dhcp: %s 192.168.4.%u\n",
                    reply_type == kOffer ? "OFFER" : "ACK",
                    static_cast<unsigned>(kLeaseBase + lease_index));
    } else {
        send_failures_.fetch_add(1U, std::memory_order_relaxed);
        std::printf("dhcp: reply send failed error=%d\n", static_cast<int>(send_result));
    }
}

}  // namespace gasb::network
