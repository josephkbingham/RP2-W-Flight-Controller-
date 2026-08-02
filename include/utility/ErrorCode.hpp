#ifndef GASB_UTILITY_ERROR_CODE_HPP
#define GASB_UTILITY_ERROR_CODE_HPP

#include <cstdint>

namespace gasb {

enum class ErrorCode : std::uint8_t {
    None = 0,
    Timeout,
    InvalidResponse,
    BusFailure,
    NotPresent,
    InvalidConfiguration,
    StaleData,
    RejectedState,
    CapacityExhausted,
    InternalFault,
};

}  // namespace gasb

#endif
