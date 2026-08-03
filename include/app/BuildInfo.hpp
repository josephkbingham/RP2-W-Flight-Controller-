#ifndef GASB_APP_BUILD_INFO_HPP
#define GASB_APP_BUILD_INFO_HPP

namespace gasb::app {

class BuildInfo final {
  public:
    static void Print();
    [[nodiscard]] static const char* GitCommit();
};

}  // namespace gasb::app

#endif
