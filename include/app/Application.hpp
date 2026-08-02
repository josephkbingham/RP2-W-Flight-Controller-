#ifndef GASB_APP_APPLICATION_HPP
#define GASB_APP_APPLICATION_HPP

namespace gasb::app {

class Application final {
  public:
    [[nodiscard]] static bool CreateTasks();
};

}  // namespace gasb::app

#endif
