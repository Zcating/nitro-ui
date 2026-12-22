#pragma once

#include "HybridWebSocketSpec.hpp"
#include <memory>

namespace margelo::nitro::networking::harmony {
class WebSocketState;

class HybridWebSocket final : public HybridWebSocketSpec {
public:
  explicit HybridWebSocket(const std::string &url);
  ~HybridWebSocket() override;

  Promise<void>
  send(const std::variant<ArrayBuffer, std::string> &data) override;
  void close() override;
  void dispose() override;
  ListenerSubscription
  addOnOpenedListener(const Callback<void()> &listener) override;
  ListenerSubscription addOnMessageReceivedListener(
      const Callback<void(const std::variant<ArrayBuffer, std::string> &)>
          &listener) override;
  ListenerSubscription
  addOnClosedListener(const Callback<void()> &listener) override;
  ListenerSubscription addOnErrorListener(
      const Callback<void(const std::exception_ptr &)> &listener) override;

private:
  std::shared_ptr<WebSocketState> _state;
};
} // namespace margelo::nitro::networking::harmony
