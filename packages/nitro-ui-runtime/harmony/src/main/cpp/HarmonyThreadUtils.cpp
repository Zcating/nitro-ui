#include "HarmonyDispatcher.hpp"
#include "HarmonyPlatform.hpp"

#include <NitroModules/Dispatcher.hpp>
#include <NitroModules/ThreadUtils.hpp>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <string>

namespace margelo::nitro {

namespace {

class HarmonyUIThreadDispatcher final : public Dispatcher {
public:
  void runSync(std::function<void()>&& function) override {
    if (harmony_runtime::isMainThread()) {
      function();
      return;
    }
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    std::exception_ptr error;
    harmony_runtime::postToMainThread([&]() {
      try {
        function();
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

  void runAsync(std::function<void()>&& function) override {
    harmony_runtime::postToMainThread(std::move(function));
  }

  bool isOnDispatcher() override {
    return harmony_runtime::isMainThread();
  }
};

} // namespace

std::string ThreadUtils::getThreadName() {
  return harmony_runtime::isMainThread() ? "harmony-ui" : "harmony-worker";
}

void ThreadUtils::setThreadName(const std::string& name) {
  (void)name;
}

bool ThreadUtils::isUIThread() {
  return harmony_runtime::isMainThread();
}

std::shared_ptr<Dispatcher> ThreadUtils::createUIThreadDispatcher() {
  return std::make_shared<HarmonyUIThreadDispatcher>();
}

} // namespace margelo::nitro
