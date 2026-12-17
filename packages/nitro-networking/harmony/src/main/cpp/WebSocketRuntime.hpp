#pragma once

#include <NitroModules/Dispatcher.hpp>
#include <memory>

namespace margelo::nitro::networking::harmony {
class WebSocketState;

// The standalone host permits one runtime, owned by Android's main Looper.
class WebSocketRuntime final {
public:
  static void install(const std::shared_ptr<Dispatcher> &dispatcher);
  static std::shared_ptr<Dispatcher> dispatcher();
  static void track(const std::shared_ptr<WebSocketState> &socket);
  static void close();
};
} // namespace margelo::nitro::networking
