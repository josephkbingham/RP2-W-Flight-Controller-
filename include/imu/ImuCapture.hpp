#ifndef GASB_IMU_IMU_CAPTURE_HPP
#define GASB_IMU_IMU_CAPTURE_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "imu/Mpu9250.hpp"

namespace gasb::imu {

static_assert(std::atomic<std::uint8_t>::is_always_lock_free,
              "IMU capture state must not add a hidden lock to FlightLoop");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "IMU capture count must not add a hidden lock to FlightLoop");

enum class CaptureState : std::uint8_t { Idle = 0U, Requested, Capturing, Complete };

[[nodiscard]] constexpr const char* ToString(CaptureState state) noexcept {
    switch (state) {
        case CaptureState::Idle: return "IDLE";
        case CaptureState::Requested: return "REQUESTED";
        case CaptureState::Capturing: return "CAPTURING";
        case CaptureState::Complete: return "COMPLETE";
    }
    return "UNKNOWN";
}

struct CaptureSample final {
    std::uint64_t timestamp_us{0U};
    Reading reading{};
};

// Ten seconds at 100 Hz, downsampled deterministically from the 1 kHz flight
// loop. This produces a bounded, calibration-free SI replay fixture without
// printing, allocating, or blocking in the flight task.
class ImuCapture final {
public:
    static constexpr std::size_t kCapacity = 1'000U;
    static constexpr std::uint32_t kDecimation = 10U;

    [[nodiscard]] bool Request() noexcept {
        std::uint8_t observed = state_.load(std::memory_order_acquire);
        while (observed == static_cast<std::uint8_t>(CaptureState::Idle) ||
               observed == static_cast<std::uint8_t>(CaptureState::Complete)) {
            if (state_.compare_exchange_weak(
                    observed, static_cast<std::uint8_t>(CaptureState::Requested),
                    std::memory_order_acq_rel)) {
                return true;
            }
        }
        return false;
    }

    void Add(const Snapshot<Reading>& sample) noexcept {
        CaptureState state = State();
        if (state == CaptureState::Requested) {
            count_.store(0U, std::memory_order_relaxed);
            decimation_ = 0U;
            state_.store(static_cast<std::uint8_t>(CaptureState::Capturing),
                         std::memory_order_release);
            state = CaptureState::Capturing;
        }
        if (state != CaptureState::Capturing || sample.validity != Validity::Valid) return;
        if (++decimation_ < kDecimation) return;
        decimation_ = 0U;
        const std::size_t index = count_.load(std::memory_order_relaxed);
        if (index >= samples_.size()) return;
        samples_[index] = {sample.timestamp_us, sample.value};
        const std::size_t next = index + 1U;
        count_.store(static_cast<std::uint32_t>(next), std::memory_order_release);
        if (next == samples_.size()) {
            state_.store(static_cast<std::uint8_t>(CaptureState::Complete),
                         std::memory_order_release);
        }
    }

    [[nodiscard]] CaptureState State() const noexcept {
        return static_cast<CaptureState>(state_.load(std::memory_order_acquire));
    }
    [[nodiscard]] std::size_t Count() const noexcept {
        return count_.load(std::memory_order_acquire);
    }
    [[nodiscard]] bool Get(std::size_t index, CaptureSample& output) const noexcept {
        if (State() != CaptureState::Complete || index >= Count()) return false;
        output = samples_[index];
        return true;
    }

private:
    std::array<CaptureSample, kCapacity> samples_{};
    std::atomic<std::uint32_t> count_{0U};
    std::atomic<std::uint8_t> state_{static_cast<std::uint8_t>(CaptureState::Idle)};
    std::uint32_t decimation_{0U};
};

}  // namespace gasb::imu

#endif
