#pragma once

#include "WebSocketConnection.hpp"
#include <NitroModules/Dispatcher.hpp>
#include <NitroModules/GlobalErrorHandler.hpp>
#include "HybridWebSocketSpec.hpp"
#include <deque>
#include <map>

namespace margelo::nitro::networking::harmony {
using WebSocketMessage = std::variant<ArrayBuffer, std::string>;

template <typename Signature>
using WebSocketListeners = std::map<size_t, Callback<Signature>>;

// All state below belongs to the runtime dispatcher. Transport callbacks copy
// or move complete messages before crossing from the libwebsockets service
// thread.
class WebSocketState final
    : public std::enable_shared_from_this<WebSocketState> {
public:
  explicit WebSocketState(const std::shared_ptr<Dispatcher> &dispatcher);
  void connect(const std::string &url);
  Promise<void> send(const WebSocketMessage &message);
  void finish(const std::exception_ptr &error = nullptr, bool notify = true);
  void shutdown(bool notify);
  void receive(WebSocketMessage message);
  void didOpen();

  template <typename Signature>
  ListenerSubscription
  subscribe(WebSocketListeners<Signature> WebSocketState::*member,
            const Callback<Signature> &listener) {
    const auto id = nextListener++;
    if (!closed)
      (this->*member).emplace(id, listener);
    auto weak = weak_from_this();
    auto remove = Callback<void()>::make([weak, member, id] {
      if (auto self = weak.lock())
        (self.get()->*member).erase(id);
    });
    return ListenerSubscription(std::move(remove));
  }

  template <typename Signature, typename... Args>
  static void invoke(const Callback<Signature> &callback, const Args &...args) {
    try {
      callback.callSync(args...);
    } catch (...) {
      GlobalErrorHandler::reportError(ErrorSource::JSCallback,
                                      std::current_exception());
    }
  }

  template <typename Signature, typename... Args>
  void emit(const WebSocketListeners<Signature> &listeners,
            const Args &...args) {
    const auto snapshot = listeners;
    for (const auto &[id, callback] : snapshot)
      invoke(callback, args...);
  }

  std::weak_ptr<Dispatcher> dispatcher;
  std::shared_ptr<nitrofetchwebsockets::WebSocketConnection> connection;
  bool opened = false;
  bool closed = false;
  bool observedMessages = false;
  std::exception_ptr terminalError;
  std::deque<WebSocketMessage> buffered;
  size_t bufferedSize = 0;
  WebSocketListeners<void()> openedListeners;
  WebSocketListeners<void()> closedListeners;
  WebSocketListeners<void(const WebSocketMessage &)> messageListeners;
  WebSocketListeners<void(const std::exception_ptr &)> errorListeners;

private:
  void enqueue(const WebSocketMessage &message, const Promise<void> &promise);
  size_t nextListener = 0;
  std::vector<std::pair<WebSocketMessage, Promise<void>>> pending;
};
} // namespace margelo::nitro::networking::harmony
