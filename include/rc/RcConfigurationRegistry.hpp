#ifndef GASB_RC_RC_CONFIGURATION_REGISTRY_HPP
#define GASB_RC_RC_CONFIGURATION_REGISTRY_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "rc/Crsf.hpp"
#include "utility/ErrorCode.hpp"
#include "utility/Result.hpp"

namespace gasb::rc {

enum class CalibrationField : std::uint8_t {
    MinimumUs = 0,
    CenterUs,
    MaximumUs,
    Reversed,
    DeadbandUs,
    ExpoMilli,
};

class RcConfigurationRegistry final {
  public:
    using Image = std::array<ChannelCalibration, kChannelCount>;

    RcConfigurationRegistry() noexcept {
        for (auto& channel : channels_) {
            channel.minimum_us.store(1000, std::memory_order_relaxed);
            channel.center_us.store(1500, std::memory_order_relaxed);
            channel.maximum_us.store(2000, std::memory_order_relaxed);
            channel.reversed.store(0U, std::memory_order_relaxed);
            channel.deadband_us.store(0U, std::memory_order_relaxed);
            channel.expo_milli.store(0U, std::memory_order_relaxed);
        }
    }

    [[nodiscard]] ChannelCalibration Get(std::size_t channel) const noexcept {
        if (channel >= channels_.size()) return {};
        const auto& stored = channels_[channel];
        ChannelCalibration result{};
        result.minimum_us = stored.minimum_us.load(std::memory_order_acquire);
        result.center_us = stored.center_us.load(std::memory_order_acquire);
        result.maximum_us = stored.maximum_us.load(std::memory_order_acquire);
        result.reversed = stored.reversed.load(std::memory_order_acquire) != 0U;
        result.deadband_us = stored.deadband_us.load(std::memory_order_acquire);
        result.expo = static_cast<float>(stored.expo_milli.load(std::memory_order_acquire)) /
                      1000.0F;
        return result;
    }

    void Capture(Image& image) const noexcept {
        for (std::size_t channel = 0U; channel < image.size(); ++channel) {
            image[channel] = Get(channel);
        }
    }

    [[nodiscard]] Image Capture() const noexcept {
        Image image{};
        Capture(image);
        return image;
    }

    [[nodiscard]] static bool ValidateImage(const Image& image) noexcept {
        for (const auto& calibration : image) {
            if (!ValidCalibration(calibration)) return false;
        }
        return true;
    }

    [[nodiscard]] bool Apply(const Image& image) noexcept {
        if (!ValidateImage(image)) return false;
        for (std::size_t channel = 0U; channel < image.size(); ++channel) {
            auto& stored = channels_[channel];
            const auto& calibration = image[channel];
            stored.minimum_us.store(calibration.minimum_us, std::memory_order_release);
            stored.center_us.store(calibration.center_us, std::memory_order_release);
            stored.maximum_us.store(calibration.maximum_us, std::memory_order_release);
            stored.reversed.store(calibration.reversed ? 1U : 0U,
                                  std::memory_order_release);
            stored.deadband_us.store(calibration.deadband_us, std::memory_order_release);
            const auto expo_milli = static_cast<std::uint16_t>(
                calibration.expo * 1000.0F + 0.5F);
            stored.expo_milli.store(expo_milli, std::memory_order_release);
        }
        return true;
    }

    Result<void> Set(std::size_t channel, CalibrationField field,
                     std::uint32_t value, bool in_maintenance) noexcept {
        if (!in_maintenance) return Result<void>::Failure(ErrorCode::RejectedState);
        if (channel >= channels_.size()) {
            return Result<void>::Failure(ErrorCode::InvalidConfiguration);
        }
        ChannelCalibration proposed = Get(channel);
        switch (field) {
            case CalibrationField::MinimumUs:
                if (value > 1500U) return Invalid();
                proposed.minimum_us = static_cast<std::int16_t>(value);
                break;
            case CalibrationField::CenterUs:
                if (value < 1000U || value > 2000U) return Invalid();
                proposed.center_us = static_cast<std::int16_t>(value);
                break;
            case CalibrationField::MaximumUs:
                if (value < 1500U || value > 2200U) return Invalid();
                proposed.maximum_us = static_cast<std::int16_t>(value);
                break;
            case CalibrationField::Reversed:
                if (value > 1U) return Invalid();
                proposed.reversed = value != 0U;
                break;
            case CalibrationField::DeadbandUs:
                if (value > 100U) return Invalid();
                proposed.deadband_us = static_cast<std::uint8_t>(value);
                break;
            case CalibrationField::ExpoMilli:
                if (value > 800U) return Invalid();
                proposed.expo = static_cast<float>(value) / 1000.0F;
                break;
        }
        if (!ValidCalibration(proposed)) return Invalid();

        auto& stored = channels_[channel];
        switch (field) {
            case CalibrationField::MinimumUs:
                stored.minimum_us.store(proposed.minimum_us, std::memory_order_release);
                break;
            case CalibrationField::CenterUs:
                stored.center_us.store(proposed.center_us, std::memory_order_release);
                break;
            case CalibrationField::MaximumUs:
                stored.maximum_us.store(proposed.maximum_us, std::memory_order_release);
                break;
            case CalibrationField::Reversed:
                stored.reversed.store(proposed.reversed ? 1U : 0U, std::memory_order_release);
                break;
            case CalibrationField::DeadbandUs:
                stored.deadband_us.store(proposed.deadband_us, std::memory_order_release);
                break;
            case CalibrationField::ExpoMilli:
                stored.expo_milli.store(static_cast<std::uint16_t>(value),
                                        std::memory_order_release);
                break;
        }
        return Result<void>::Success();
    }

  private:
    struct AtomicCalibration final {
        std::atomic<std::int16_t> minimum_us{1000};
        std::atomic<std::int16_t> center_us{1500};
        std::atomic<std::int16_t> maximum_us{2000};
        std::atomic<std::uint8_t> reversed{0U};
        std::atomic<std::uint8_t> deadband_us{0U};
        std::atomic<std::uint16_t> expo_milli{0U};
    };

    [[nodiscard]] static Result<void> Invalid() noexcept {
        return Result<void>::Failure(ErrorCode::InvalidConfiguration);
    }

    std::array<AtomicCalibration, kChannelCount> channels_{};
};

}  // namespace gasb::rc

#endif
