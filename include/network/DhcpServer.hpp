#ifndef GASB_NETWORK_DHCP_SERVER_HPP
#define GASB_NETWORK_DHCP_SERVER_HPP

#include <array>
#include <atomic>
#include <cstdint>

#include "lwip/ip_addr.h"
#include "lwip/udp.h"

struct netif;

namespace gasb::network {

class DhcpServer final {
  public:
    static constexpr std::size_t kLeaseCount = 2U;

    [[nodiscard]] bool Start(netif* interface, const ip_addr_t& address,
                             const ip_addr_t& netmask) noexcept;
    void Stop() noexcept;

    /* Bench evidence that does not depend on tcpip-thread printf reaching the
     * console: every datagram delivered to the port-67 PCB is counted by its
     * outcome, and the head/options bytes of the most recent one are kept for
     * hex dump. Printed by `wifi diag`. */
    static void PrintCounters() noexcept;

  private:
    inline static std::atomic<std::uint32_t> received_{0U};
    inline static std::atomic<std::uint32_t> reject_short_{0U};
    inline static std::atomic<std::uint32_t> reject_cookie_{0U};
    inline static std::atomic<std::uint32_t> reject_no_type_{0U};
    inline static std::atomic<std::uint32_t> reject_kind_{0U};
    inline static std::atomic<std::uint32_t> reject_pool_full_{0U};
    inline static std::atomic<std::uint32_t> reject_outside_pool_{0U};
    inline static std::atomic<std::uint32_t> reject_occupied_{0U};
    inline static std::atomic<std::uint32_t> offers_{0U};
    inline static std::atomic<std::uint32_t> acks_{0U};
    inline static std::atomic<std::uint32_t> reply_build_failures_{0U};
    inline static std::atomic<std::uint32_t> response_buffer_failures_{0U};
    inline static std::atomic<std::uint32_t> send_failures_{0U};
    inline static std::atomic<std::uint32_t> last_length_{0U};
    inline static std::atomic<std::uint32_t> last_source_address_{0U};
    inline static std::atomic<std::uint32_t> last_destination_address_{0U};
    inline static std::atomic<std::uint16_t> last_source_port_{0U};
    inline static std::atomic<std::uint8_t> last_message_type_{0U};
    inline static std::array<std::atomic<std::uint8_t>, 28U> last_head_{};
    inline static std::array<std::atomic<std::uint8_t>, 16U> last_options_{};
    struct Lease final { std::array<std::uint8_t, 6U> mac{}; };
    static void ResetCounters() noexcept;
    static void Receive(void* argument, udp_pcb* pcb, pbuf* packet,
                        const ip_addr_t* source, u16_t source_port) noexcept;

    ip_addr_t address_{};
    ip_addr_t netmask_{};
    std::array<Lease, kLeaseCount> leases_{};
    udp_pcb* pcb_{nullptr};
    netif* interface_{nullptr};
};

}  // namespace gasb::network

#endif
