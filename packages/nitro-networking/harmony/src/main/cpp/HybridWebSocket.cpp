#include "WebSocketState.hpp"
#include "HybridWebSocket.hpp"
#include "WebSocketRuntime.hpp"

namespace margelo::nitro::networking::harmony {
HybridWebSocket::HybridWebSocket(const std::string &url) {
  nitrofetchwebsockets::WebSocketConnection::validateUrl(url);
  auto dispatcher = WebSocketRuntime::dispatcher();
  _state = std::make_shared<WebSocketState>(dispatcher);
  WebSocketRuntime::track(_state);
  _state->connect(url);
}

HybridWebSocket::~HybridWebSocket() {
  // Hermes may collect on a GC thread. Release JS callbacks on their owner,
  // without blocking that thread against an in-progress collection.
  auto state = std::move(_state);
  auto owner = state->dispatcher.lock();
  if (owner != nullptr) {
    if (owner->isOnDispatcher())
      state->shutdown(false);
    else
      owner->runAsync([state] { state->shutdown(false); });
  } else {
    state->connection->close(1000, "");
  }
}

Promise<void> HybridWebSocket::send(const WebSocketMessage &message) {
  return _state->send(message);
}

void HybridWebSocket::dispose() { close(); }

void HybridWebSocket::close() { _state->shutdown(true); }

ListenerSubscription
HybridWebSocket::addOnOpenedListener(const Callback<void()> &listener) {
  auto state = _state;
  if (state->opened && !state->closed)
    WebSocketState::invoke(listener);
  return state->subscribe(&WebSocketState::openedListeners, listener);
}

ListenerSubscription
HybridWebSocket::addOnClosedListener(const Callback<void()> &listener) {
  auto state = _state;
  if (state->closed)
    WebSocketState::invoke(listener);
  return state->subscribe(&WebSocketState::closedListeners, listener);
}

ListenerSubscription HybridWebSocket::addOnErrorListener(
    const Callback<void(const std::exception_ptr &)> &listener) {
  auto state = _state;
  if (state->terminalError != nullptr)
    WebSocketState::invoke(listener, state->terminalError);
  return state->subscribe(&WebSocketState::errorListeners, listener);
}

ListenerSubscription HybridWebSocket::addOnMessageReceivedListener(
    const Callback<void(const WebSocketMessage &)> &listener) {
  auto state = _state;
  auto subscription =
      state->subscribe(&WebSocketState::messageListeners, listener);
  state->observedMessages = true;
  auto messages = std::move(state->buffered);
  state->buffered.clear();
  state->bufferedSize = 0;
  for (const auto &message : messages) {
    if (state->closed)
      break;
    WebSocketState::invoke(listener, message);
  }
  return subscription;
}
} // namespace margelo::nitro::networking::harmony
