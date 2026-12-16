#pragma once
#ifndef NITRO_HARMONY_TYPES_HPP
#define NITRO_HARMONY_TYPES_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace margelo::nitro::harmony {

class HybridObject {
public:
  virtual ~HybridObject() = default;
};

class HybridObjectHolder {
public:
  virtual ~HybridObjectHolder() = default;
  virtual std::shared_ptr<HybridObject> get() = 0;
};

template <typename T>
class HybridObjectHandle final : public HybridObjectHolder {
public:
  explicit HybridObjectHandle(std::shared_ptr<T> value) : _value(std::move(value)) {}

  std::shared_ptr<HybridObject> get() override {
    return _value;
  }

private:
  std::shared_ptr<T> _value;
};

struct AnyJSON {
  std::string stringRepresentation;

  friend bool operator==(const AnyJSON& lhs, const AnyJSON& rhs) {
    return lhs.stringRepresentation == rhs.stringRepresentation;
  }
  friend bool operator!=(const AnyJSON& lhs, const AnyJSON& rhs) {
    return lhs.stringRepresentation != rhs.stringRepresentation;
  }
};

enum class NullType : std::uint8_t { null };
inline constexpr NullType null = NullType::null;

constexpr bool operator==(NullType, NullType) noexcept {
  return true;
}
constexpr bool operator!=(NullType, NullType) noexcept {
  return false;
}

/**
 * A copyable, reference-counted byte buffer.
 */
class ArrayBuffer final {
public:
  ArrayBuffer() : _storage(std::make_shared<std::vector<uint8_t>>()) {}
  explicit ArrayBuffer(std::vector<uint8_t> bytes) : _storage(std::make_shared<std::vector<uint8_t>>(std::move(bytes))) {}

  static ArrayBuffer empty() {
    return ArrayBuffer();
  }

  static ArrayBuffer allocate(size_t size) {
    return ArrayBuffer(std::vector<uint8_t>(size, 0));
  }

  static ArrayBuffer copy(const uint8_t* data, size_t size) {
    std::vector<uint8_t> bytes;
    if (size > 0 && data != nullptr) {
      bytes.assign(data, data + size);
    }
    return ArrayBuffer(std::move(bytes));
  }

  static ArrayBuffer copy(const std::vector<uint8_t>& data) {
    return copy(data.data(), data.size());
  }

  static ArrayBuffer copy(const ArrayBuffer& buffer) {
    return copy(buffer.data(), buffer.size());
  }

  static ArrayBuffer move(std::vector<uint8_t>&& data) {
    return ArrayBuffer(std::move(data));
  }

  uint8_t* data() {
    if (_storage->empty()) {
      return nullptr;
    }
    return _storage->data();
  }

  const uint8_t* data() const {
    if (_storage->empty()) {
      return nullptr;
    }
    return _storage->data();
  }

  size_t size() const {
    return _storage->size();
  }

  bool isOwner() const {
    return true;
  }

  std::shared_ptr<std::vector<uint8_t>> backingStorage() const {
    return _storage;
  }

private:
  std::shared_ptr<std::vector<uint8_t>> _storage;
};

inline std::exception_ptr makeException(const std::string& message) {
  return std::make_exception_ptr(std::runtime_error(message));
}

template <typename TResult>
class Promise;

template <typename TResult>
class Promise final {
public:
  using T = TResult;
  using TError = std::exception_ptr;
  using OnResolvedFunc = std::function<void(const TResult&)>;
  using OnRejectedFunc = std::function<void(const TError&)>;

private:
  struct State {
    std::mutex mutex;
    std::variant<std::monostate, TResult, TError> result;
    std::vector<OnResolvedFunc> onResolvedListeners;
    std::vector<OnRejectedFunc> onRejectedListeners;

    State() : mutex(), result(std::monostate()), onResolvedListeners(), onRejectedListeners() {}
  };

  explicit Promise() : _state(std::make_shared<State>()) {}

public:
  static Promise pending() {
    return Promise();
  }

  static Promise resolved(TResult result) {
    Promise promise = pending();
    promise.resolve(std::move(result));
    return promise;
  }

  static Promise rejected(TError error) {
    Promise promise = pending();
    promise.reject(std::move(error));
    return promise;
  }

  static Promise async(std::function<TResult()> run) {
    Promise promise = pending();
    std::thread([promise, run = std::move(run)]() mutable {
      try {
        promise.resolve(run());
      } catch (...) {
        promise.reject(std::current_exception());
      }
    }).detach();
    return promise;
  }

  void resolve(TResult result) const {
    const auto state = _state;
    std::unique_lock<std::mutex> lock(state->mutex);
    if (!std::holds_alternative<std::monostate>(state->result)) {
      throw std::runtime_error("Promise<T> cannot be resolved or rejected twice!");
    }
    state->result = std::move(result);
    auto listeners = std::move(state->onResolvedListeners);
    state->onResolvedListeners.clear();
    state->onRejectedListeners.clear();
    const TResult& resolved = std::get<TResult>(state->result);
    lock.unlock();
    for (const auto& listener : listeners) {
      listener(resolved);
    }
  }

  void reject(TError error) const {
    if (error == nullptr) {
      throw std::runtime_error("Cannot reject Promise<T> with a null exception_ptr!");
    }
    const auto state = _state;
    std::unique_lock<std::mutex> lock(state->mutex);
    if (!std::holds_alternative<std::monostate>(state->result)) {
      throw std::runtime_error("Promise<T> cannot be resolved or rejected twice!");
    }
    state->result = error;
    auto listeners = std::move(state->onRejectedListeners);
    state->onResolvedListeners.clear();
    state->onRejectedListeners.clear();
    const TError& rejected = std::get<TError>(state->result);
    lock.unlock();
    for (const auto& listener : listeners) {
      listener(rejected);
    }
  }

  void addOnResolvedListener(OnResolvedFunc onResolved) const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    if (std::holds_alternative<std::monostate>(_state->result)) {
      _state->onResolvedListeners.push_back(std::move(onResolved));
      return;
    }
    if (std::holds_alternative<TResult>(_state->result)) {
      const auto state = _state;
      const TResult& result = std::get<TResult>(state->result);
      lock.unlock();
      onResolved(result);
    }
  }

  void addOnRejectedListener(OnRejectedFunc onRejected) const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    if (std::holds_alternative<std::monostate>(_state->result)) {
      _state->onRejectedListeners.push_back(std::move(onRejected));
      return;
    }
    if (std::holds_alternative<TError>(_state->result)) {
      const auto state = _state;
      const TError& error = std::get<TError>(state->result);
      lock.unlock();
      onRejected(error);
    }
  }

  bool isPending() const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    return std::holds_alternative<std::monostate>(_state->result);
  }

  const TResult* getResultOrNull() const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    return std::get_if<TResult>(&_state->result);
  }

  const TError* getErrorOrNull() const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    return std::get_if<TError>(&_state->result);
  }

  std::future<TResult> await() const {
    auto shared = std::make_shared<std::promise<TResult>>();
    std::future<TResult> future = shared->get_future();
    addOnResolvedListener([shared](const TResult& result) { shared->set_value(result); });
    addOnRejectedListener([shared](const TError& error) { shared->set_exception(error); });
    return future;
  }

private:
  std::shared_ptr<State> _state;
};

template <>
class Promise<void> final {
public:
  using T = void;
  using TError = std::exception_ptr;
  using OnResolvedFunc = std::function<void()>;
  using OnRejectedFunc = std::function<void(const TError&)>;

private:
  struct State {
    std::mutex mutex;
    bool resolved = false;
    TError error;
    std::vector<OnResolvedFunc> onResolvedListeners;
    std::vector<OnRejectedFunc> onRejectedListeners;

    State() : mutex(), resolved(false), error(), onResolvedListeners(), onRejectedListeners() {}
  };

  Promise() : _state(std::make_shared<State>()) {}

public:
  static Promise pending() {
    return Promise();
  }

  static Promise resolved() {
    Promise promise = pending();
    promise.resolve();
    return promise;
  }

  static Promise rejected(TError error) {
    Promise promise = pending();
    promise.reject(std::move(error));
    return promise;
  }

  static Promise async(std::function<void()> run) {
    Promise promise = pending();
    std::thread([promise, run = std::move(run)]() mutable {
      try {
        run();
        promise.resolve();
      } catch (...) {
        promise.reject(std::current_exception());
      }
    }).detach();
    return promise;
  }

  void resolve() const {
    const auto state = _state;
    std::unique_lock<std::mutex> lock(state->mutex);
    if (state->resolved || state->error != nullptr) {
      throw std::runtime_error("Promise<void> cannot be resolved or rejected twice!");
    }
    state->resolved = true;
    auto listeners = std::move(state->onResolvedListeners);
    state->onResolvedListeners.clear();
    state->onRejectedListeners.clear();
    lock.unlock();
    for (const auto& listener : listeners) {
      listener();
    }
  }

  void reject(TError error) const {
    if (error == nullptr) {
      throw std::runtime_error("Cannot reject Promise<void> with a null exception_ptr!");
    }
    const auto state = _state;
    std::unique_lock<std::mutex> lock(state->mutex);
    if (state->resolved || state->error != nullptr) {
      throw std::runtime_error("Promise<void> cannot be resolved or rejected twice!");
    }
    state->error = error;
    auto listeners = std::move(state->onRejectedListeners);
    state->onResolvedListeners.clear();
    state->onRejectedListeners.clear();
    const TError& rejected = state->error;
    lock.unlock();
    for (const auto& listener : listeners) {
      listener(rejected);
    }
  }

  void addOnResolvedListener(OnResolvedFunc onResolved) const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    if (_state->resolved) {
      lock.unlock();
      onResolved();
    } else if (_state->error == nullptr) {
      _state->onResolvedListeners.push_back(std::move(onResolved));
    }
  }

  void addOnRejectedListener(OnRejectedFunc onRejected) const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    if (_state->error != nullptr) {
      const auto state = _state;
      TError error = state->error;
      lock.unlock();
      onRejected(error);
    } else if (!_state->resolved) {
      _state->onRejectedListeners.push_back(std::move(onRejected));
    }
  }

  bool isPending() const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    return !_state->resolved && _state->error == nullptr;
  }

  bool isResolved() const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    return _state->resolved;
  }

  const TError* getErrorOrNull() const {
    std::unique_lock<std::mutex> lock(_state->mutex);
    if (_state->error != nullptr) {
      return &_state->error;
    }
    return nullptr;
  }

  std::future<void> await() const {
    auto shared = std::make_shared<std::promise<void>>();
    std::future<void> future = shared->get_future();
    addOnResolvedListener([shared]() { shared->set_value(); });
    addOnRejectedListener([shared](const TError& error) { shared->set_exception(error); });
    return future;
  }

private:
  std::shared_ptr<State> _state;
};

template <typename Signature>
class Callback;

template <typename R, typename... Args>
class Callback<R(Args...)> final {
public:
  using AsyncResult = std::conditional_t<std::is_void_v<R>, void, R>;
  using CallResult = std::conditional_t<std::is_void_v<R>, void, Promise<R>>;

  Callback() : _function() {}
  explicit Callback(std::function<R(Args...)> function) : _function(std::move(function)) {}

  static Callback make(std::function<R(Args...)> function) {
    return Callback(std::move(function));
  }

  bool isValid() const {
    return static_cast<bool>(_function);
  }

  R callSync(Args... args) const {
    if (!_function) {
      throw std::runtime_error("Cannot call an empty Callback.");
    }
    if constexpr (std::is_void_v<R>) {
      _function(std::forward<Args>(args)...);
    } else {
      return _function(std::forward<Args>(args)...);
    }
  }

  void callAndForget(Args... args) const {
    if (!_function) {
      return;
    }
    try {
      callSync(std::forward<Args>(args)...);
    } catch (...) {
    }
  }

  Promise<AsyncResult> callAsync(Args... args) const {
    if constexpr (std::is_void_v<R>) {
      try {
        callSync(std::forward<Args>(args)...);
        return Promise<void>::resolved();
      } catch (...) {
        return Promise<void>::rejected(std::current_exception());
      }
    } else {
      try {
        return Promise<AsyncResult>::resolved(callSync(std::forward<Args>(args)...));
      } catch (...) {
        return Promise<AsyncResult>::rejected(std::current_exception());
      }
    }
  }

  CallResult operator()(Args... args) const {
    if constexpr (std::is_void_v<R>) {
      callAndForget(std::forward<Args>(args)...);
    } else {
      return callAsync(std::forward<Args>(args)...);
    }
  }

private:
  std::function<R(Args...)> _function;
};

template <typename Signature>
using InlineCallback = Callback<Signature>;

} // namespace margelo::nitro::harmony
#endif // NITRO_HARMONY_TYPES_HPP
