#ifndef GASB_UTILITY_HEALTH_STATE_HPP
#define GASB_UTILITY_HEALTH_STATE_HPP

#include <cstdint>

namespace gasb {

enum class HealthState : std::uint8_t {
    Initializing = 0,
    Ok,
    Degraded,
    Failed,
    Stale,
    NotPresent,
};

}  // namespace gasb

#endif
