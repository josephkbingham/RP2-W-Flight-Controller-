#ifndef GASB_BATTERY_BATTERY_MONITOR_HPP
#define GASB_BATTERY_BATTERY_MONITOR_HPP

#include <cstdint>
#include <limits>

namespace gasb::battery {

constexpr std::uint32_t kSampleRateHz = 25U;
constexpr std::uint32_t kOversampleCount = 16U;
constexpr std::uint16_t kAdcMaximumCount = 4095U;
constexpr std::uint32_t kAdcReferenceMv = 3300U;
constexpr std::uint32_t kStuckSampleLimit = kSampleRateHz * 5U;
constexpr std::uint32_t kMaximumPlausibleCellMv = 4500U;
constexpr std::uint32_t kDisconnectedPackMv = 100U;
constexpr std::uint32_t kMinimumPlausibleCellMv = 2500U;

// Battery parameters use integer thousandths in RAM and flash.  This avoids
// compiler/ABI-dependent floating-point serialization while retaining 1 mV
// threshold resolution and 0.001 V/V scale resolution at the CLI/API boundary.
struct Configuration final {
    std::uint32_t scale_milli{5545U};
    std::uint8_t cell_count{3U};
    std::uint32_t warning_per_cell_mv{3500U};
    std::uint32_t critical_per_cell_mv{3300U};
    std::uint32_t hysteresis_per_cell_mv{100U};
    std::uint32_t filter_milli_hz{2000U};
};

enum class Fault : std::uint8_t {
    None = 0U,
    Disconnected,
    OverRange,
    Stuck,
};

enum class Alarm : std::uint8_t {
    Normal = 0U,
    Warning,
    Critical,
    Invalid,
};

struct Reading final {
    std::uint16_t raw_counts{0U};
    std::uint32_t adc_mv{0U};
    std::uint32_t pack_mv{0U};
    std::uint32_t per_cell_mv{0U};
    Fault fault{Fault::Disconnected};
    Alarm alarm{Alarm::Invalid};
    std::uint32_t sequence{0U};
};

[[nodiscard]] constexpr const char* ToString(Fault fault) noexcept {
    switch (fault) {
        case Fault::None: return "NONE";
        case Fault::Disconnected: return "DISCONNECTED";
        case Fault::OverRange: return "OVER_RANGE";
        case Fault::Stuck: return "STUCK";
    }
    return "UNKNOWN";
}

[[nodiscard]] constexpr const char* ToString(Alarm alarm) noexcept {
    switch (alarm) {
        case Alarm::Normal: return "NORMAL";
        case Alarm::Warning: return "WARNING";
        case Alarm::Critical: return "CRITICAL";
        case Alarm::Invalid: return "INVALID";
    }
    return "UNKNOWN";
}

[[nodiscard]] constexpr bool ConfigurationValid(const Configuration& configuration) noexcept {
    return configuration.scale_milli >= 4000U && configuration.scale_milli <= 7000U &&
           configuration.cell_count >= 2U && configuration.cell_count <= 6U &&
           configuration.warning_per_cell_mv >= 3000U &&
           configuration.warning_per_cell_mv <= 4100U &&
           configuration.critical_per_cell_mv >= 2800U &&
           configuration.critical_per_cell_mv < configuration.warning_per_cell_mv &&
           configuration.hysteresis_per_cell_mv >= 20U &&
           configuration.hysteresis_per_cell_mv <= 300U &&
           configuration.filter_milli_hz >= 200U &&
           configuration.filter_milli_hz <= 10'000U;
}

// Solve scale_milli = measured_pack_mv / adc_mv, rounded to the nearest 0.001.
// The caller still applies the registry's 4.000..7.000 policy bound.
[[nodiscard]] constexpr bool SolveScaleMilli(std::uint32_t adc_mv,
                                             std::uint32_t measured_pack_mv,
                                             std::uint32_t& scale_milli) noexcept {
    if (adc_mv == 0U || measured_pack_mv >
                            (std::numeric_limits<std::uint32_t>::max() - adc_mv / 2U) / 1000U) {
        return false;
    }
    scale_milli = (measured_pack_mv * 1000U + adc_mv / 2U) / adc_mv;
    return scale_milli >= 4000U && scale_milli <= 7000U;
}

class Estimator final {
  public:
    [[nodiscard]] Reading Update(std::uint16_t raw_counts,
                                 const Configuration& configuration) noexcept {
        Reading next{};
        next.raw_counts = raw_counts;
        next.sequence = ++sequence_;
        if (!ConfigurationValid(configuration) || raw_counts > kAdcMaximumCount) {
            next.fault = Fault::OverRange;
            next.alarm = Alarm::Invalid;
            last_ = next;
            return next;
        }

        UpdateStuckDetector(raw_counts);
        const float raw = static_cast<float>(raw_counts);
        if (!filter_initialized_) {
            filtered_counts_ = raw;
            filter_initialized_ = true;
        } else {
            // Discrete RC low-pass: alpha = 2*pi*fc / (Fs + 2*pi*fc).
            // Recomputing alpha permits a persisted cutoff change at runtime.
            constexpr float kTwoPi = 6.28318530718F;
            const float cutoff_hz = static_cast<float>(configuration.filter_milli_hz) / 1000.0F;
            const float alpha = (kTwoPi * cutoff_hz) /
                                (static_cast<float>(kSampleRateHz) + kTwoPi * cutoff_hz);
            filtered_counts_ += alpha * (raw - filtered_counts_);
        }

        next.adc_mv = RoundPositive(filtered_counts_ *
                                    static_cast<float>(kAdcReferenceMv) /
                                    static_cast<float>(kAdcMaximumCount));
        next.pack_mv = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(next.adc_mv) * configuration.scale_milli + 500U) /
            1000U);
        next.per_cell_mv = (next.pack_mv + configuration.cell_count / 2U) /
                           configuration.cell_count;

        // A completely unconnected ADC pin can float well above zero.  Treat
        // anything below a physically plausible rechargeable-cell voltage as
        // disconnected too; 2.5 V/cell is already below the supported alarm
        // range and must never be considered a usable flight pack.
        if (next.pack_mv < kDisconnectedPackMv ||
            next.per_cell_mv < kMinimumPlausibleCellMv) {
            next.fault = Fault::Disconnected;
        } else if (raw_counts >= kAdcMaximumCount - 5U ||
                   next.per_cell_mv > kMaximumPlausibleCellMv) {
            next.fault = Fault::OverRange;
        } else if (same_count_samples_ >= kStuckSampleLimit) {
            next.fault = Fault::Stuck;
        } else {
            next.fault = Fault::None;
        }

        if (next.fault != Fault::None) {
            alarm_state_ = Alarm::Invalid;
            next.alarm = Alarm::Invalid;
        } else {
            next.alarm = UpdateAlarm(next.per_cell_mv, configuration);
        }
        last_ = next;
        return next;
    }

    [[nodiscard]] const Reading& Last() const noexcept { return last_; }

  private:
    [[nodiscard]] static std::uint32_t RoundPositive(float value) noexcept {
        return value <= 0.0F ? 0U : static_cast<std::uint32_t>(value + 0.5F);
    }

    void UpdateStuckDetector(std::uint16_t raw_counts) noexcept {
        if (!have_previous_count_ || raw_counts != previous_count_) {
            previous_count_ = raw_counts;
            same_count_samples_ = 1U;
            have_previous_count_ = true;
        } else if (same_count_samples_ != std::numeric_limits<std::uint32_t>::max()) {
            ++same_count_samples_;
        }
    }

    [[nodiscard]] Alarm UpdateAlarm(std::uint32_t per_cell_mv,
                                    const Configuration& configuration) noexcept {
        if (alarm_state_ == Alarm::Invalid) alarm_state_ = Alarm::Normal;
        if (alarm_state_ == Alarm::Critical) {
            if (per_cell_mv <= configuration.critical_per_cell_mv +
                                   configuration.hysteresis_per_cell_mv) {
                return alarm_state_;
            }
            alarm_state_ = Alarm::Warning;
        }
        if (alarm_state_ == Alarm::Warning) {
            if (per_cell_mv <= configuration.critical_per_cell_mv) {
                alarm_state_ = Alarm::Critical;
            } else if (per_cell_mv > configuration.warning_per_cell_mv +
                                         configuration.hysteresis_per_cell_mv) {
                alarm_state_ = Alarm::Normal;
            }
            return alarm_state_;
        }
        if (per_cell_mv <= configuration.critical_per_cell_mv) {
            alarm_state_ = Alarm::Critical;
        } else if (per_cell_mv <= configuration.warning_per_cell_mv) {
            alarm_state_ = Alarm::Warning;
        }
        return alarm_state_;
    }

    Reading last_{};
    float filtered_counts_{0.0F};
    std::uint16_t previous_count_{0U};
    std::uint32_t same_count_samples_{0U};
    std::uint32_t sequence_{0U};
    Alarm alarm_state_{Alarm::Invalid};
    bool filter_initialized_{false};
    bool have_previous_count_{false};
};

// The application depends on this narrow sampling interface.  The RP2350 ADC
// implementation lives at the platform boundary; native tests exercise the
// estimator without needing Pico SDK headers or hardware.
class IBatteryMonitor {
  public:
    virtual ~IBatteryMonitor() = default;
    virtual void Initialize() noexcept = 0;
    [[nodiscard]] virtual Reading Sample(const Configuration& configuration) noexcept = 0;
};

}  // namespace gasb::battery

#endif
