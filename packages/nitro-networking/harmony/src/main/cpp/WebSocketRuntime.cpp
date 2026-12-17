#include "WebSocketState.hpp"
#include "WebSocketRuntime.hpp"
#include <algorithm>
#include <cassert>
#include <stdexcept>

namespace margelo::nitro::networking::harmony {
namespace {
std::weak_ptr<Dispatcher> currentDispatcher;
std::vector<std::weak_ptr<WebSocketState>> sockets;
} // namespace

void WebSocketRuntime::install(const std::shared_ptr<Dispatcher> &dispatcher) {
  currentDispatcher = dispatcher;
}

std::shared_ptr<Dispatcher> WebSocketRuntime::dispatcher() {
  auto dispatcher = currentDispatcher.lock();
  if (dispatcher == nullptr)
    throw std::runtime_error("The WebSocket runtime is closed.");
#ifdef NITRO_DEBUG
  assert(dispatcher->isOnDispatcher());
#endif
  return dispatcher;
}

void WebSocketRuntime::track(const std::shared_ptr<WebSocketState> &socket) {
  std::erase_if(sockets, [](const auto &weak) { return weak.expired(); });
  sockets.emplace_back(socket);
}

void WebSocketRuntime::close() {
  for (const auto &weak : sockets) {
    if (auto socket = weak.lock())
      socket->shutdown(false);
  }
  sockets.clear();
  currentDispatcher.reset();
}
} // namespace margelo::nitro::networking::harmony
