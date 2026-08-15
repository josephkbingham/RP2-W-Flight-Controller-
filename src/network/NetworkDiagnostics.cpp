#include "network/NetworkDiagnostics.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "network/DhcpServer.hpp"

/* cyw43.h ships without C++ linkage guards; only its static-inline helpers
 * link without this. */
extern "C" {
#include "cyw43.h"
}
#include "lwip/memp.h"
#include "lwip/netif.h"
#include "lwip/stats.h"
#include "pico/cyw43_arch.h"

namespace gasb::network {
namespace {

constexpr int kStationCapacity = 4;
constexpr std::size_t kCapturedFrameCount = 24U;
constexpr std::size_t kCapturedByteCount = 64U;

struct CapturedFrame final {
    std::atomic<std::uint32_t> committed_sequence{0U};
    std::atomic<std::uint32_t> length{0U};
    std::atomic<std::uint8_t> interface{0U};
    std::atomic<std::uint8_t> copied{0U};
    std::array<std::atomic<std::uint8_t>, kCapturedByteCount> bytes{};
};

std::atomic<std::uint32_t> raw_frames{0U};
std::atomic<std::uint32_t> ap_frames{0U};
std::atomic<std::uint32_t> short_frames{0U};
std::atomic<std::uint32_t> arp_frames{0U};
std::atomic<std::uint32_t> ipv4_frames{0U};
std::atomic<std::uint32_t> other_frames{0U};
std::atomic<std::uint32_t> captured_frames{0U};
std::array<CapturedFrame, kCapturedFrameCount> frame_capture{};

[[nodiscard]] std::uint16_t ReadNetworkU16(const std::uint8_t* bytes) noexcept {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(bytes[0]) << 8U) |
                                      static_cast<std::uint16_t>(bytes[1]));
}

void CaptureEthernetFrame(int interface, std::size_t length, const std::uint8_t* bytes) noexcept {
    raw_frames.fetch_add(1U, std::memory_order_relaxed);
    if (interface != CYW43_ITF_AP || bytes == nullptr) return;

    ap_frames.fetch_add(1U, std::memory_order_relaxed);
    std::uint16_t ether_type = 0U;
    if (length < 14U) {
        short_frames.fetch_add(1U, std::memory_order_relaxed);
    } else {
        ether_type = ReadNetworkU16(bytes + 12U);
        if (ether_type == 0x0806U) {
            arp_frames.fetch_add(1U, std::memory_order_relaxed);
        } else if (ether_type == 0x0800U) {
            ipv4_frames.fetch_add(1U, std::memory_order_relaxed);
        } else {
            other_frames.fetch_add(1U, std::memory_order_relaxed);
            return;
        }
    }

    const std::uint32_t sequence =
        captured_frames.fetch_add(1U, std::memory_order_relaxed) + 1U;
    CapturedFrame& destination = frame_capture[(sequence - 1U) % kCapturedFrameCount];
    destination.committed_sequence.store(0U, std::memory_order_release);
    destination.length.store(static_cast<std::uint32_t>(length), std::memory_order_relaxed);
    destination.interface.store(static_cast<std::uint8_t>(interface), std::memory_order_relaxed);
    const std::size_t copy_length =
        length < kCapturedByteCount ? length : kCapturedByteCount;
    destination.copied.store(static_cast<std::uint8_t>(copy_length), std::memory_order_relaxed);
    for (std::size_t index = 0U; index < copy_length; ++index) {
        destination.bytes[index].store(bytes[index], std::memory_order_relaxed);
    }
    destination.committed_sequence.store(sequence, std::memory_order_release);
}

void PrintCapturedFrame(std::uint32_t expected_sequence) noexcept {
    const CapturedFrame& source =
        frame_capture[(expected_sequence - 1U) % kCapturedFrameCount];
    if (source.committed_sequence.load(std::memory_order_acquire) != expected_sequence) return;

    const std::uint32_t length = source.length.load(std::memory_order_relaxed);
    const std::uint8_t interface = source.interface.load(std::memory_order_relaxed);
    const std::uint8_t copied = source.copied.load(std::memory_order_relaxed);
    std::array<std::uint8_t, kCapturedByteCount> bytes{};
    for (std::size_t index = 0U; index < copied; ++index) {
        bytes[index] = source.bytes[index].load(std::memory_order_relaxed);
    }
    if (source.committed_sequence.load(std::memory_order_acquire) != expected_sequence) return;

    const std::uint16_t ether_type = copied >= 14U ? ReadNetworkU16(bytes.data() + 12U) : 0U;
    std::printf("diag: rxframe seq=%lu itf=%u len=%lu copied=%u ethertype=%04x bytes=",
                static_cast<unsigned long>(expected_sequence), static_cast<unsigned>(interface),
                static_cast<unsigned long>(length), static_cast<unsigned>(copied),
                static_cast<unsigned>(ether_type));
    for (std::size_t index = 0U; index < copied; ++index) {
        std::printf("%s%02x", index == 0U ? "" : ":", static_cast<unsigned>(bytes[index]));
    }
    std::printf("\n");

    if (ether_type == 0x0806U && copied >= 22U) {
        std::printf("diag: rxarp seq=%lu hwtype=%04x proto=%04x hwlen=%u protolen=%u opcode=%04x\n",
                    static_cast<unsigned long>(expected_sequence),
                    static_cast<unsigned>(ReadNetworkU16(bytes.data() + 14U)),
                    static_cast<unsigned>(ReadNetworkU16(bytes.data() + 16U)),
                    static_cast<unsigned>(bytes[18]), static_cast<unsigned>(bytes[19]),
                    static_cast<unsigned>(ReadNetworkU16(bytes.data() + 20U)));
    } else if (ether_type == 0x0800U && copied >= 34U) {
        const std::size_t header_length = static_cast<std::size_t>(bytes[14] & 0x0fU) * 4U;
        std::printf("diag: rxip seq=%lu version=%u ihl=%zu proto=%u src=%u.%u.%u.%u"
                    " dst=%u.%u.%u.%u",
                    static_cast<unsigned long>(expected_sequence),
                    static_cast<unsigned>(bytes[14] >> 4U), header_length,
                    static_cast<unsigned>(bytes[23]),
                    static_cast<unsigned>(bytes[26]), static_cast<unsigned>(bytes[27]),
                    static_cast<unsigned>(bytes[28]), static_cast<unsigned>(bytes[29]),
                    static_cast<unsigned>(bytes[30]), static_cast<unsigned>(bytes[31]),
                    static_cast<unsigned>(bytes[32]), static_cast<unsigned>(bytes[33]));
        const std::size_t udp_offset = 14U + header_length;
        if (bytes[23] == 17U && header_length >= 20U &&
            udp_offset + 8U <= static_cast<std::size_t>(copied)) {
            std::printf(" udp=%u->%u udplen=%u",
                        static_cast<unsigned>(ReadNetworkU16(bytes.data() + udp_offset)),
                        static_cast<unsigned>(ReadNetworkU16(bytes.data() + udp_offset + 2U)),
                        static_cast<unsigned>(ReadNetworkU16(bytes.data() + udp_offset + 4U)));
        }
        std::printf("\n");
    }
}

void PrintEthernetCapture() noexcept {
    const std::uint32_t captured = captured_frames.load(std::memory_order_acquire);
    std::printf("diag: cyw43_rx all=%lu ap=%lu short=%lu arp=%lu ipv4=%lu other=%lu"
                " captured=%lu capacity=%zu bytes_per_frame=%zu\n",
                static_cast<unsigned long>(raw_frames.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(ap_frames.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(short_frames.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(arp_frames.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(ipv4_frames.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(other_frames.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(captured), kCapturedFrameCount, kCapturedByteCount);
    const std::uint32_t first = captured > kCapturedFrameCount
        ? captured - static_cast<std::uint32_t>(kCapturedFrameCount) + 1U
        : 1U;
    for (std::uint32_t sequence = first; sequence <= captured; ++sequence) {
        PrintCapturedFrame(sequence);
    }
}

void PrintProtocolCounters(const char* layer, const stats_proto& counters) noexcept {
    std::printf("diag: %s recv=%u xmit=%u drop=%u chkerr=%u lenerr=%u memerr=%u"
                " proterr=%u err=%u\n",
                layer,
                static_cast<unsigned>(counters.recv), static_cast<unsigned>(counters.xmit),
                static_cast<unsigned>(counters.drop), static_cast<unsigned>(counters.chkerr),
                static_cast<unsigned>(counters.lenerr), static_cast<unsigned>(counters.memerr),
                static_cast<unsigned>(counters.proterr), static_cast<unsigned>(counters.err));
}

}  // namespace

void PrintDiagnostics(bool wifi_active) noexcept {
    if (!wifi_active) {
        std::printf("diag: Wi-Fi inactive; run 'wifi on' first\n");
        return;
    }

    /* Snapshot under the shared lwIP/CYW43 lock; print after release so the
     * lock is never held across USB CDC writes. */
    cyw43_arch_lwip_begin();
    const netif& access_point = cyw43_state.netif[CYW43_ITF_AP];
    const std::uint8_t netif_flags = access_point.flags;
    const std::uint8_t netif_number = access_point.num;
    const ip4_addr_t address = *netif_ip4_addr(&access_point);
    int netif_count = 0;
    for (const netif* iterator = netif_list; iterator != nullptr; iterator = iterator->next) {
        ++netif_count;
    }
#if LINK_STATS
    const stats_proto link_counters = lwip_stats.link;
#endif
#if ETHARP_STATS
    const stats_proto etharp_counters = lwip_stats.etharp;
#endif
#if IP_STATS
    const stats_proto ip_counters = lwip_stats.ip;
#endif
#if UDP_STATS
    const stats_proto udp_counters = lwip_stats.udp;
#endif
#if MEMP_STATS
    const stats_mem pbuf_pool = *lwip_stats.memp[MEMP_PBUF_POOL];
#endif
    cyw43_arch_lwip_end();

    std::printf("diag: ap netif=%c%c num=%u lwip_netifs=%d flags=0x%02x up=%s link_up=%s"
                " ip=%u.%u.%u.%u\n",
                access_point.name[0], access_point.name[1],
                static_cast<unsigned>(netif_number), netif_count,
                static_cast<unsigned>(netif_flags),
                (netif_flags & NETIF_FLAG_UP) != 0U ? "YES" : "NO",
                (netif_flags & NETIF_FLAG_LINK_UP) != 0U ? "YES" : "NO",
                static_cast<unsigned>(ip4_addr1(&address)),
                static_cast<unsigned>(ip4_addr2(&address)),
                static_cast<unsigned>(ip4_addr3(&address)),
                static_cast<unsigned>(ip4_addr4(&address)));

    int station_count = kStationCapacity;
    std::uint8_t station_macs[kStationCapacity * 6]{};
    cyw43_wifi_ap_get_stas(&cyw43_state, &station_count, station_macs);
    std::printf("diag: associated_stations=%d\n", station_count);
    for (int index = 0; index < station_count && index < kStationCapacity; ++index) {
        const std::uint8_t* mac = &station_macs[index * 6];
        std::printf("diag: station[%d]=%02x:%02x:%02x:%02x:%02x:%02x\n",
                    index, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }

#if LINK_STATS
    PrintProtocolCounters("link", link_counters);
#endif
#if ETHARP_STATS
    PrintProtocolCounters("etharp", etharp_counters);
#endif
#if IP_STATS
    PrintProtocolCounters("ip", ip_counters);
#endif
#if UDP_STATS
    PrintProtocolCounters("udp", udp_counters);
#endif
#if MEMP_STATS
    std::printf("diag: pbuf_pool used=%u max=%u fail=%u avail=%u\n",
                static_cast<unsigned>(pbuf_pool.used), static_cast<unsigned>(pbuf_pool.max),
                static_cast<unsigned>(pbuf_pool.err), static_cast<unsigned>(pbuf_pool.avail));
#endif
    DhcpServer::PrintCounters();
    PrintEthernetCapture();
}

extern "C" void __real_cyw43_cb_process_ethernet(void* callback_data, int interface,
                                                  std::size_t length,
                                                  const std::uint8_t* bytes) noexcept;

extern "C" void __wrap_cyw43_cb_process_ethernet(void* callback_data, int interface,
                                                  std::size_t length,
                                                  const std::uint8_t* bytes) noexcept {
    CaptureEthernetFrame(interface, length, bytes);
    __real_cyw43_cb_process_ethernet(callback_data, interface, length, bytes);
}

}  // namespace gasb::network
