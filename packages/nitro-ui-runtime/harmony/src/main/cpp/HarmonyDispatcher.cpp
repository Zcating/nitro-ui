#include "HarmonyDispatcher.hpp"
#include "HarmonyPlatform.hpp"

#include <NitroModules/GlobalErrorHandler.hpp>

#include <condition_variable>
#include <mutex>
#include <stdexcept>

namespace margelo::nitro::harmony_runtime {

HarmonyDispatcher::HarmonyDispatcher(facebook::jsi::Runtime& runtime) : _runtime(&runtime) {}

bool HarmonyDispatcher::isOnDispatcher() {
  return isMainThread();
}

void HarmonyDispatcher::runSync(std::function<void()>&& function) {
  if (isMainThread()) {
    if (!_active || _runtime == nullptr) throw std::runtime_error("The Harmony host is detached from its runtime.");
    withJSEntry(*_runtime, std::move(function));
    return;
  }
  std::mutex mutex;
  std::condition_variable cv;
  bool done = false;
  std::exception_ptr error;
  auto self = shared_from_this();
  postToMainThread([self, &mutex, &cv, &done, &error, task = std::move(function)]() mutable {
    try {
      if (!self->_active || self->_runtime == nullptr) throw std::runtime_error("The Harmony host is detached from its runtime.");
      self->withJSEntry(*self->_runtime, std::move(task));
    } catch (...) {
      error = std::current_exception();
    }
    {
      std::lock_guard<std::mutex> lock(mutex);
      done = true;
    }
    cv.notify_one();
  });
  std::unique_lock<std::mutex> lock(mutex);
  cv.wait(lock, [&done] { return done; });
  if (error) std::rethrow_exception(error);
}

void HarmonyDispatcher::runAsync(std::function<void()>&& function) {
  auto weak = weak_from_this();
  postToMainThread([weak, task = std::move(function)]() mutable {
    auto self = weak.lock();
    if (!self || self->_runtime == nullptr || !self->_active) return;
    try {
      self->withJSEntry(*self->_runtime, std::move(task));
    } catch (...) {
      GlobalErrorHandler::reportError(ErrorSource::JSCallback, std::current_exception());
    }
  });
}

void HarmonyDispatcher::enterJS(facebook::jsi::Runtime& runtime) {
  if (!_active || _runtime == nullptr) throw std::runtime_error("The Harmony host is detached from its runtime.");
  ++_entryDepth;
}

void HarmonyDispatcher::leaveJS(facebook::jsi::Runtime& runtime) noexcept {
  if (_entryDepth == 1) drainMicrotasks(runtime);
  if (_entryDepth > 0) --_entryDepth;
}

void HarmonyDispatcher::invalidate() noexcept {
  _active = false;
  _runtime = nullptr;
}

void HarmonyDispatcher::drainMicrotasks(facebook::jsi::Runtime& runtime) noexcept {
  for (int attempt = 0; attempt < 255; ++attempt) {
    try {
      if (runtime.drainMicrotasks()) return;
    } catch (...) {
      GlobalErrorHandler::reportError(ErrorSource::Microtask, std::current_exception());
    }
  }
  auto error = std::make_exception_ptr(std::runtime_error("Stopped draining microtasks after 255 attempts."));
  GlobalErrorHandler::reportError(ErrorSource::Microtask, error);
}

} // namespace margelo::nitro::harmony_runtime
