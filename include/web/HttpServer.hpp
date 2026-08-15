#ifndef GASB_WEB_HTTP_SERVER_HPP
#define GASB_WEB_HTTP_SERVER_HPP

#include <cstddef>
#include <cstdint>

#include "web/JsonWriter.hpp"

namespace gasb::web {

struct HttpServerContext final {
    // Function pointers keep the server independent of application globals.
    // The HTTP task may call only these bounded, read-oriented adapters; it
    // cannot obtain a direct handle to the state machine or actuator drivers.
    bool (*wifi_requested)() noexcept;
    bool (*wifi_permitted)() noexcept;
    std::uint32_t (*unsigned_parameter)(std::size_t index) noexcept;
    bool (*string_parameter)(std::size_t index, char* output, std::size_t capacity) noexcept;
    bool (*write_status)(JsonWriter& json) noexcept;
    bool (*write_health)(JsonWriter& json) noexcept;
    bool (*write_tasks)(JsonWriter& json) noexcept;
    bool (*write_rc)(JsonWriter& json) noexcept;
    bool (*write_telemetry)(JsonWriter& json) noexcept;
    bool (*write_battery)(JsonWriter& json) noexcept;
    bool (*write_barometer)(JsonWriter& json) noexcept;
    bool (*write_gps)(JsonWriter& json) noexcept;
    bool (*write_imu)(JsonWriter& json) noexcept;
    bool (*write_events)(JsonWriter& json) noexcept;
    void (*network_changed)(bool active, bool healthy) noexcept;
    void (*request_timing)(std::uint32_t duration_us) noexcept;
};

class HttpServer final {
public:
    // Fixed capacities are an intentional resource boundary.  A slow or
    // malformed client cannot cause the maintenance server to grow its memory.
    static constexpr std::size_t kClientLimit = 2U;
    static constexpr std::size_t kRequestCapacity = 1024U;
    // Battery, barometer, and GPS diagnostics all share one SSE event. Keep
    // enough room for the complete bounded event instead of partial JSON.
    static constexpr std::size_t kResponseCapacity = 4096U;

    [[noreturn]] static void Run(const HttpServerContext& context) noexcept;
};

}  // namespace gasb::web

#endif
