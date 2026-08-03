#ifndef GASB_SERVICES_SYSTEM_COMMAND_HPP
#define GASB_SERVICES_SYSTEM_COMMAND_HPP

#include <array>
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
    Reboot,
};

struct SystemCommand final {
    SystemCommandKind kind{SystemCommandKind::EnterMaintenance};
    std::uint8_t parameter_index{0U};
    std::uint32_t value{0U};
};

template <std::size_t Capacity>
class SystemCommandQueue final {
  public:
    static_assert(Capacity > 0U, "command queue requires capacity");

    Result<void> TryPush(const SystemCommand& command) noexcept {
        if (count_ == Capacity) {
            ++overflow_count_;
            return Result<void>::Failure(ErrorCode::CapacityExhausted);
        }
        entries_[write_index_] = command;
        write_index_ = (write_index_ + 1U) % Capacity;
        ++count_;
        return Result<void>::Success();
    }

    [[nodiscard]] Result<SystemCommand> TryPop() noexcept {
        if (count_ == 0U) {
            return Result<SystemCommand>::Failure(ErrorCode::Timeout);
        }
        const SystemCommand command = entries_[read_index_];
        read_index_ = (read_index_ + 1U) % Capacity;
        --count_;
        return Result<SystemCommand>::Success(command);
    }

    void RecordRejected() noexcept { ++rejected_count_; }
    [[nodiscard]] constexpr std::size_t Size() const noexcept { return count_; }
    [[nodiscard]] constexpr std::uint32_t OverflowCount() const noexcept { return overflow_count_; }
    [[nodiscard]] constexpr std::uint32_t RejectedCount() const noexcept { return rejected_count_; }

  private:
    std::array<SystemCommand, Capacity> entries_{};
    std::size_t read_index_{0U};
    std::size_t write_index_{0U};
    std::size_t count_{0U};
    std::uint32_t overflow_count_{0U};
    std::uint32_t rejected_count_{0U};
};

}  // namespace gasb

#endif
