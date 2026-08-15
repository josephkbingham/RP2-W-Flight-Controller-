#ifndef GASB_WEB_ROUTE_TABLE_HPP
#define GASB_WEB_ROUTE_TABLE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "web/HttpRequest.hpp"

namespace gasb::web {

enum class RouteId : std::uint8_t {
    Dashboard = 0,
    Css,
    JavaScript,
    Status,
    Health,
    Tasks,
    Rc,
    Telemetry,
    Battery,
    Barometer,
    Gps,
    Imu,
    Events,
};

struct RouteDefinition final {
    HttpMethod method;
    const char* path;
    RouteId id;
    bool mutating;
    bool reject_when_armed;
};

class RouteTable final {
public:
    inline static constexpr std::array<RouteDefinition, 13U> kRoutes{{
        {HttpMethod::Get, "/", RouteId::Dashboard, false, false},
        {HttpMethod::Get, "/app.css", RouteId::Css, false, false},
        {HttpMethod::Get, "/app.js", RouteId::JavaScript, false, false},
        {HttpMethod::Get, "/api/v1/status", RouteId::Status, false, false},
        {HttpMethod::Get, "/api/v1/health", RouteId::Health, false, false},
        {HttpMethod::Get, "/api/v1/tasks", RouteId::Tasks, false, false},
        {HttpMethod::Get, "/api/v1/rc", RouteId::Rc, false, false},
        {HttpMethod::Get, "/api/v1/telemetry", RouteId::Telemetry, false, false},
        {HttpMethod::Get, "/api/v1/battery", RouteId::Battery, false, false},
        {HttpMethod::Get, "/api/v1/barometer", RouteId::Barometer, false, false},
        {HttpMethod::Get, "/api/v1/gps", RouteId::Gps, false, false},
        {HttpMethod::Get, "/api/v1/imu", RouteId::Imu, false, false},
        {HttpMethod::Get, "/api/v1/events", RouteId::Events, false, false},
    }};

    [[nodiscard]] static constexpr const auto& Definitions() noexcept {
        return kRoutes;
    }

    [[nodiscard]] static const RouteDefinition* Find(HttpMethod method, const char* path) noexcept {
        for (const auto& route : kRoutes) {
            if (route.method == method && std::strcmp(route.path, path) == 0)
                return &route;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr bool SafetyInvariantHolds() noexcept {
        for (const auto& route : kRoutes) {
            if (route.mutating && !route.reject_when_armed)
                return false;
        }
        return true;
    }
};

static_assert(RouteTable::SafetyInvariantHolds(),
              "Every mutating HTTP route must reject while armed");

}  // namespace gasb::web

#endif
