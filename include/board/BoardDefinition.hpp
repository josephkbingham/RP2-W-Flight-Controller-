#ifndef GASB_BOARD_BOARD_DEFINITION_HPP
#define GASB_BOARD_BOARD_DEFINITION_HPP

#include <array>
#include <cstddef>
#include <cstdint>

namespace gasb::board {

// This airframe is 3.3 V logic only. RP2350 GPIO must never receive 5 V.
constexpr std::uint8_t kCrsfTxPin = 0U;
constexpr std::uint8_t kCrsfRxPin = 1U;
constexpr std::uint8_t kEscPwmPin = 2U;
constexpr std::uint8_t kUnusedEscMatePin = 3U;
constexpr std::uint8_t kLeftElevonPin = 4U;
constexpr std::uint8_t kRightElevonPin = 5U;
constexpr std::uint8_t kStatusLedPin = 6U;
constexpr std::uint8_t kSpareActuatorPin = 7U;
constexpr std::uint8_t kGpsTxPin = 8U;
constexpr std::uint8_t kGpsRxPin = 9U;
constexpr std::uint8_t kSdMisoPin = 12U;
constexpr std::uint8_t kSdCsPin = 13U;
constexpr std::uint8_t kSdSckPin = 14U;
constexpr std::uint8_t kSdMosiPin = 15U;
constexpr std::uint8_t kImuMisoPin = 16U;
constexpr std::uint8_t kImuCsPin = 17U;
constexpr std::uint8_t kImuSckPin = 18U;
constexpr std::uint8_t kImuMosiPin = 19U;
constexpr std::uint8_t kBarometerSdaPin = 20U;
constexpr std::uint8_t kBarometerSclPin = 21U;
constexpr std::uint8_t kImuDrdyPin = 22U;
constexpr std::uint8_t kBatteryAdcPin = 28U;

constexpr std::array<std::uint8_t, 4> kReservedWirelessPins{23U, 24U, 25U, 29U};
constexpr std::array<std::uint8_t, 20> kAssignedPins{
    kCrsfTxPin,       kCrsfRxPin,       kEscPwmPin,       kLeftElevonPin,
    kRightElevonPin,  kStatusLedPin,     kSpareActuatorPin, kGpsTxPin,
    kGpsRxPin,        kSdMisoPin,        kSdCsPin,          kSdSckPin,
    kSdMosiPin,       kImuMisoPin,       kImuCsPin,         kImuSckPin,
    kImuMosiPin,      kBarometerSdaPin,  kBarometerSclPin,  kImuDrdyPin,
};

constexpr bool IsReserved(std::uint8_t pin) {
    for (const auto reserved : kReservedWirelessPins) {
        if (pin == reserved) {
            return true;
        }
    }
    return false;
}

constexpr bool AreUnique() {
    for (std::size_t index = 0; index < kAssignedPins.size(); ++index) {
        if (IsReserved(kAssignedPins[index]) ||
            kAssignedPins[index] == kBatteryAdcPin) {
            return false;
        }
        for (std::size_t other = index + 1U; other < kAssignedPins.size(); ++other) {
            if (kAssignedPins[index] == kAssignedPins[other]) {
                return false;
            }
        }
    }
    return !IsReserved(kBatteryAdcPin);
}

// RP2 PWM slices are GPIO / 2. These replicated constexpr checks deliberately
// avoid relying on an SDK inline helper in a static_assert.
constexpr std::uint8_t PwmSliceForPin(std::uint8_t pin) { return pin / 2U; }
constexpr bool PwmChannelAForPin(std::uint8_t pin) { return (pin & 1U) == 0U; }

static_assert(AreUnique(), "GASB board definition must not duplicate or reserve a GPIO");
static_assert(PwmSliceForPin(kEscPwmPin) != PwmSliceForPin(kLeftElevonPin),
              "ESC and elevons require independent PWM slice frequencies");
static_assert(PwmSliceForPin(kLeftElevonPin) == PwmSliceForPin(kRightElevonPin),
              "Both elevons must share a 50 Hz PWM slice");
static_assert(PwmChannelAForPin(kLeftElevonPin) && !PwmChannelAForPin(kRightElevonPin),
              "Elevons must occupy PWM A/B channels");
static_assert(kUnusedEscMatePin == (kEscPwmPin + 1U), "GP3 remains the ESC slice mate");

}  // namespace gasb::board

#endif
