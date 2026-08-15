#ifndef GASB_RC_SPSC_BYTE_RING_HPP
#define GASB_RC_SPSC_BYTE_RING_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace gasb::rc {

template <std::size_t Capacity>
class SpscByteRing final {
  public:
    static_assert(Capacity > 0U, "SPSC ring capacity must be nonzero");
    static_assert(Capacity < (std::numeric_limits<std::uint32_t>::max() / 2U),
                  "SPSC ring capacity must permit wrapping-index subtraction");
    static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
                  "ISR ring indices must be lock-free");

    [[nodiscard]] bool TryPush(std::uint8_t value) noexcept {
        const std::uint32_t head = head_.load(std::memory_order_relaxed);
        const std::uint32_t tail = tail_.load(std::memory_order_acquire);
        if ((head - tail) >= Capacity) {
            IncrementSaturated(overflow_count_);
            return false;
        }
        bytes_[head % Capacity] = value;
        head_.store(head + 1U, std::memory_order_release);
        return true;
    }

    // Publish an entire frame atomically from the producer's point of view.
    // The consumer cannot observe any of these bytes until the final release
    // store advances head_, so a full TX queue drops one whole CRSF frame
    // instead of emitting a corrupt prefix.
    [[nodiscard]] bool TryPush(const std::uint8_t* values, std::size_t length) noexcept {
        if (values == nullptr || length == 0U || length > Capacity) {
            IncrementSaturated(overflow_count_);
            return false;
        }
        const std::uint32_t head = head_.load(std::memory_order_relaxed);
        const std::uint32_t tail = tail_.load(std::memory_order_acquire);
        if ((head - tail) + length > Capacity) {
            IncrementSaturated(overflow_count_);
            return false;
        }
        for (std::size_t index = 0U; index < length; ++index) {
            bytes_[(head + static_cast<std::uint32_t>(index)) % Capacity] = values[index];
        }
        head_.store(head + static_cast<std::uint32_t>(length), std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool TryPop(std::uint8_t& value) noexcept {
        const std::uint32_t tail = tail_.load(std::memory_order_relaxed);
        const std::uint32_t head = head_.load(std::memory_order_acquire);
        if (tail == head) return false;
        value = bytes_[tail % Capacity];
        tail_.store(tail + 1U, std::memory_order_release);
        return true;
    }

    [[nodiscard]] std::size_t Size() const noexcept {
        const std::uint32_t head = head_.load(std::memory_order_acquire);
        const std::uint32_t tail = tail_.load(std::memory_order_acquire);
        return static_cast<std::size_t>(head - tail);
    }

    [[nodiscard]] std::uint32_t OverflowCount() const noexcept {
        return overflow_count_.load(std::memory_order_relaxed);
    }

  private:
    static void IncrementSaturated(std::atomic<std::uint32_t>& counter) noexcept {
        std::uint32_t value = counter.load(std::memory_order_relaxed);
        while (value != std::numeric_limits<std::uint32_t>::max() &&
               !counter.compare_exchange_weak(value, value + 1U, std::memory_order_relaxed)) {
        }
    }

    std::array<std::uint8_t, Capacity> bytes_{};
    std::atomic<std::uint32_t> head_{0U};
    std::atomic<std::uint32_t> tail_{0U};
    std::atomic<std::uint32_t> overflow_count_{0U};
};

}  // namespace gasb::rc

#endif
