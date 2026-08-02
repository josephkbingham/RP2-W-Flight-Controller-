#ifndef GASB_UTILITY_SNAPSHOT_HPP
#define GASB_UTILITY_SNAPSHOT_HPP

#include <cstdint>

namespace gasb {

enum class Validity : std::uint8_t {
    Invalid = 0,
    Initializing,
    Valid,
    Stale,
};

template <typename T>
struct Snapshot final {
    T value{};
    std::uint64_t timestamp_us{0};
    std::uint32_t sequence{0};
    Validity validity{Validity::Invalid};
};

}  // namespace gasb

#endif
