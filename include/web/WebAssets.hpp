#ifndef GASB_WEB_WEB_ASSETS_HPP
#define GASB_WEB_WEB_ASSETS_HPP

#include <cstddef>

namespace gasb::web {

struct WebAsset final {
    const char* content_type;
    const char* data;
    std::size_t size;
};

[[nodiscard]] const WebAsset& DashboardAsset() noexcept;
[[nodiscard]] const WebAsset& CssAsset() noexcept;
[[nodiscard]] const WebAsset& JavaScriptAsset() noexcept;

}  // namespace gasb::web

#endif
