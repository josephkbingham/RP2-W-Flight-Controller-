#ifndef GASB_STORAGE_CONFIGURATION_POLICY_HPP
#define GASB_STORAGE_CONFIGURATION_POLICY_HPP

#include "services/SystemState.hpp"

namespace gasb::storage {

[[nodiscard]] constexpr bool ConfigurationSavePermitted(SystemState state) noexcept {
    return state == SystemState::DISARMED || state == SystemState::MAINTENANCE;
}

[[nodiscard]] constexpr bool ConfigurationArmingBlocked(bool no_valid_slot,
                                                        bool acknowledged) noexcept {
    return no_valid_slot && !acknowledged;
}

}  // namespace gasb::storage

#endif
