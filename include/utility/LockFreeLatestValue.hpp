#ifndef GASB_UTILITY_LOCK_FREE_LATEST_VALUE_HPP
#define GASB_UTILITY_LOCK_FREE_LATEST_VALUE_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace gasb {

// Single-writer/many-reader triple-buffer publication. The flight-domain
// writer never waits: it writes only to an unpublished buffer with no active
// readers, then publishes that index with release ordering. A reader pins its
// chosen buffer before copying and retries if publication changed meanwhile.
template <typename T>
class LockFreeLatestValue final {
    static_assert(std::is_trivially_copyable<T>::value,
                  "LockFreeLatestValue requires trivially copyable snapshots");
    static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
                  "Flight-domain publication counters must be lock-free");

public:
    [[nodiscard]] bool Store(const T& value) noexcept {
        const std::uint32_t current = published_.load(std::memory_order_acquire);
        for (std::size_t offset = 1U; offset < buffers_.size(); ++offset) {
            const std::uint32_t candidate =
                static_cast<std::uint32_t>((current + offset) % buffers_.size());
            if (readers_[candidate].load(std::memory_order_acquire) != 0U) continue;
            buffers_[candidate] = value;
            published_.store(candidate, std::memory_order_release);
            return true;
        }
        return false;
    }

    [[nodiscard]] T Load() const noexcept {
        while (true) {
            const std::uint32_t index = published_.load(std::memory_order_acquire);
            readers_[index].fetch_add(1U, std::memory_order_acq_rel);
            if (index != published_.load(std::memory_order_acquire)) {
                readers_[index].fetch_sub(1U, std::memory_order_release);
                continue;
            }
            const T value = buffers_[index];
            readers_[index].fetch_sub(1U, std::memory_order_release);
            return value;
        }
    }

private:
    std::array<T, 3U> buffers_{};
    mutable std::array<std::atomic<std::uint32_t>, 3U> readers_{};
    std::atomic<std::uint32_t> published_{0U};
};

}  // namespace gasb

#endif
