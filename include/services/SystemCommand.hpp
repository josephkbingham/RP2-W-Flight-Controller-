#ifndef GASB_SERVICES_SYSTEM_COMMAND_HPP
#define GASB_SERVICES_SYSTEM_COMMAND_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "utility/ErrorCode.hpp"
#include "utility/Result.hpp"

namespace gasb {

enum class SystemCommandKind : std::uint8_t {
    EnterMaintenance = 0,
    ExitMaintenance,
    SetParameter,
    WatchdogEnable,
    WatchdogDisable,
    WatchdogTest,
    LedTest,
    WifiEnable,
    WifiDisable,
    WifiArmTest,
    SetRcCalibration,
    SaveConfiguration,
    CorruptConfigurationA,
    CorruptConfigurationB,
    CorruptConfigurationBoth,
    TestArmedConfigurationSave,
    CalibrateBattery,
    Reboot,
};

struct SystemCommand final {
    SystemCommandKind kind{SystemCommandKind::EnterMaintenance};
    std::uint8_t parameter_index{0U};
    std::uint32_t value{0U};
    std::uint8_t sub_index{0U};
    std::array<char, 64U> text{};
};

template <std::size_t Capacity>
class SystemCommandQueue final {
  public:
    static_assert(Capacity > 0U, "command queue requires capacity");

    /*
     * This is a bounded single-producer/single-consumer ring buffer, not a
     * general replacement for a FreeRTOS queue.  The CLI task is currently
     * the only producer and ConfigurationTask the only consumer, so one writer
     * changes write_index_ and only one reader changes read_index_.  The atomic
     * count provides publication between them.
     *
     * Do not add a second producer (for example HTTP or an ISR) without
     * replacing this with a FreeRTOS queue or a proven multi-producer design.
     * Two producers could both observe free space and overwrite one entry.
     */
    Result<void> TryPush(const SystemCommand& command) noexcept {
        if (count_.load(std::memory_order_acquire) == Capacity) {
            overflow_count_.fetch_add(1U, std::memory_order_relaxed);
            return Result<void>::Failure(ErrorCode::CapacityExhausted);
        }
        entries_[write_index_] = command;
        write_index_ = (write_index_ + 1U) % Capacity;
        count_.fetch_add(1U, std::memory_order_release);
        return Result<void>::Success();
    }

    [[nodiscard]] Result<SystemCommand> TryPop() noexcept {
        if (count_.load(std::memory_order_acquire) == 0U) {
            return Result<SystemCommand>::Failure(ErrorCode::Timeout);
        }
        const SystemCommand command = entries_[read_index_];
        read_index_ = (read_index_ + 1U) % Capacity;
        count_.fetch_sub(1U, std::memory_order_release);
        return Result<SystemCommand>::Success(command);
    }

    // Rejections are diagnostic-only independent counts, so relaxed ordering
    // is sufficient: readers need the total, not a synchronized data snapshot.
    void RecordRejected() noexcept {
        rejected_count_.fetch_add(1U, std::memory_order_relaxed);
    }
    [[nodiscard]] std::size_t Size() const noexcept {
        return count_.load(std::memory_order_acquire);
    }
    [[nodiscard]] std::uint32_t OverflowCount() const noexcept {
        return overflow_count_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint32_t RejectedCount() const noexcept {
        return rejected_count_.load(std::memory_order_relaxed);
    }

  private:
    std::array<SystemCommand, Capacity> entries_{};
    std::size_t read_index_{0U};
    std::size_t write_index_{0U};
    std::atomic<std::size_t> count_{0U};
    std::atomic<std::uint32_t> overflow_count_{0U};
    std::atomic<std::uint32_t> rejected_count_{0U};
};

}  // namespace gasb

#endif
