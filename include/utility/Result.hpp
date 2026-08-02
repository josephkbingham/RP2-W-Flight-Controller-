#ifndef GASB_UTILITY_RESULT_HPP
#define GASB_UTILITY_RESULT_HPP

#include <cassert>
#include <utility>

#include "utility/ErrorCode.hpp"

namespace gasb {

template <typename T>
class [[nodiscard]] Result final {
  public:
    static Result Success(T value) { return Result(true, ErrorCode::None, std::move(value)); }

    static Result Failure(ErrorCode error) {
        assert(error != ErrorCode::None);
        return Result(false, error, T{});
    }

    [[nodiscard]] constexpr bool Ok() const noexcept { return ok_; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return Ok(); }
    [[nodiscard]] constexpr ErrorCode Error() const noexcept { return error_; }

    [[nodiscard]] const T& Value() const& {
        assert(ok_);
        return value_;
    }

    [[nodiscard]] T&& Value() && {
        assert(ok_);
        return std::move(value_);
    }

  private:
    constexpr Result(bool ok, ErrorCode error, T value) noexcept
        : ok_(ok), error_(error), value_(std::move(value)) {}

    bool ok_{false};
    ErrorCode error_{ErrorCode::InternalFault};
    T value_{};
};

template <>
class [[nodiscard]] Result<void> final {
  public:
    static constexpr Result Success() noexcept { return Result(true, ErrorCode::None); }

    static Result Failure(ErrorCode error) {
        assert(error != ErrorCode::None);
        return Result(false, error);
    }

    [[nodiscard]] constexpr bool Ok() const noexcept { return ok_; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return Ok(); }
    [[nodiscard]] constexpr ErrorCode Error() const noexcept { return error_; }

  private:
    constexpr Result(bool ok, ErrorCode error) noexcept : ok_(ok), error_(error) {}

    bool ok_{false};
    ErrorCode error_{ErrorCode::InternalFault};
};

}  // namespace gasb

#endif
