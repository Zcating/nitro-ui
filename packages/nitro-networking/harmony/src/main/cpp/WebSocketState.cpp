#include "WebSocketState.hpp"
#include <stdexcept>

namespace margelo::nitro::networking::harmony {

WebSocketState::WebSocketState(const std::shared_ptr<Dispatcher> &owner)
    : dispatcher(owner),
      connection(
          std::make_shared<nitrofetchwebsockets::WebSocketConnection>()) {}

void WebSocketState::connect(const std::string &url) {
  auto weak = weak_from_this();
  auto owner = dispatcher;
  connection->setOnOpen([weak, owner] {
    if (auto target = owner.lock())
      target->runAsync([weak] {
        if (auto self = weak.lock())
          self->didOpen();
      });
  });
  connection->setOnMessage([weak, owner](const uint8_t *data, size_t size,
                                         bool binary,
                                         std::vector<uint8_t> *owned) {
    auto target = owner.lock();
    if (target == nullptr || weak.expired())
      return;
    WebSocketMessage message = std::string();
    if (binary) {
      if (owned != nullptr)
        message = ArrayBuffer::move(std::move(*owned));
      else
        message = ArrayBuffer::copy(data, size);
    } else if (size > 0) {
      message = std::string(reinterpret_cast<const char *>(data), size);
    }
    target->runAsync([weak, message = std::move(message)]() mutable {
      if (auto self = weak.lock())
        self->receive(std::move(message));
    });
  });
  connection->setOnError([weak, owner](const std::string &message) {
    auto error = std::make_exception_ptr(std::runtime_error(message));
    if (auto target = owner.lock())
      target->runAsync([weak, error] {
        if (auto self = weak.lock())
          self->finish(error);
      });
  });
  connection->setOnClose([weak, owner](int, const std::string &, bool) {
    if (auto target = owner.lock())
      target->runAsync([weak] {
        if (auto self = weak.lock())
          self->finish();
      });
  });
  connection->connect(url, {}, {});
}

void WebSocketState::didOpen() {
  if (closed)
    return;
  opened = true;
  emit(openedListeners);
  auto waiting = std::move(pending);
  pending.clear();
  for (const auto &[message, promise] : waiting)
    enqueue(message, promise);
}

Promise<void> WebSocketState::send(const WebSocketMessage &message) {
  if (closed) {
    auto error =
        std::make_exception_ptr(std::runtime_error("The WebSocket is closed."));
    return Promise<void>::rejected(std::move(error));
  }
  auto promise = Promise<void>::pending();
  if (opened) {
    enqueue(message, promise);
  } else {
    if (const auto *bytes = std::get_if<ArrayBuffer>(&message)) {
      auto copy = ArrayBuffer::copy(*bytes);
      pending.emplace_back(std::move(copy), promise);
    } else {
      pending.emplace_back(message, promise);
    }
  }
  return promise;
}

void WebSocketState::enqueue(const WebSocketMessage &message,
                             const Promise<void> &promise) {
  try {
    const auto transport = connection->state();
    const bool unavailable =
        transport ==
            nitrofetchwebsockets::WebSocketConnectionBase::State::CLOSING ||
        transport ==
            nitrofetchwebsockets::WebSocketConnectionBase::State::CLOSED;
    if (closed || unavailable)
      throw std::runtime_error("The WebSocket is closed.");
    if (const auto *text = std::get_if<std::string>(&message)) {
      connection->send(*text);
    } else {
      const auto &bytes = std::get<ArrayBuffer>(message);
      connection->sendBinary(bytes.data(), bytes.size());
    }
    promise.resolve();
  } catch (...) {
    promise.reject(std::current_exception());
  }
}

void WebSocketState::receive(WebSocketMessage message) {
  if (closed)
    return;
  if (!observedMessages) {
    size_t size;
    if (const auto *bytes = std::get_if<ArrayBuffer>(&message))
      size = bytes->size();
    else
      size = std::get<std::string>(message).size();
    if (buffered.size() >= 64 || bufferedSize + size > 1024 * 1024) {
      auto error = std::make_exception_ptr(std::runtime_error(
          "WebSocket receive buffer exceeded 64 messages or 1 MiB."));
      connection->close(1009, "receive buffer exceeded");
      finish(error);
      return;
    }
    buffered.push_back(std::move(message));
    bufferedSize += size;
    return;
  }
  emit(messageListeners, message);
}

void WebSocketState::finish(const std::exception_ptr &error, bool notify) {
  if (closed)
    return;
  closed = true;
  terminalError = error;
  auto waiting = std::move(pending);
  pending.clear();
  buffered.clear();
  bufferedSize = 0;
  auto failure = error;
  if (failure == nullptr)
    failure =
        std::make_exception_ptr(std::runtime_error("The WebSocket is closed."));
  for (const auto &[message, promise] : waiting)
    promise.reject(std::exception_ptr(failure));
  if (notify) {
    if (error != nullptr)
      emit(errorListeners, error);
    emit(closedListeners);
  }
  openedListeners.clear();
  messageListeners.clear();
  errorListeners.clear();
  closedListeners.clear();
  connection->setOnOpen(nullptr);
  connection->setOnMessage(nullptr);
  connection->setOnClose(nullptr);
  connection->setOnError(nullptr);
}

void WebSocketState::shutdown(bool notify) {
  if (closed)
    return;
  connection->close(1000, "");
  finish(nullptr, notify);
}
} // namespace margelo::nitro::networking::harmony
