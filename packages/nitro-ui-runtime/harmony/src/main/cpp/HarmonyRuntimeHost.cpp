#include "HarmonyRuntimeHost.hpp"

#include "HarmonyPlatform.hpp"
#include "HarmonyRendererClasses.hpp"

#include <hilog/log.h>
#include <jsi/jsi.h>

#include <mutex>
#include <stdexcept>
#include <utility>

namespace margelo::nitro::harmony_runtime {

namespace {

class StringBuffer final : public facebook::jsi::Buffer {
public:
  explicit StringBuffer(std::string data) : _data(std::move(data)) {}
  size_t size() const override { return _data.size(); }
  const uint8_t* data() const override { return reinterpret_cast<const uint8_t*>(_data.data()); }

private:
  std::string _data;
};

std::mutex& reloadMutex() {
  static std::mutex mutex;
  return mutex;
}

std::function<bool()>& reloadHandler() {
  static std::function<bool()> handler;
  return handler;
}

} // namespace

RuntimeHolder::RuntimeHolder() = default;
RuntimeHolder::~RuntimeHolder() = default;

RuntimeHolder& runtimeHolder() {
  static RuntimeHolder holder;
  return holder;
}

bool hasRuntime() {
  RuntimeHolder& holder = runtimeHolder();
  return holder.runtime != nullptr && holder.dispatcher != nullptr;
}

bool evaluateJavaScriptSource(const std::string& source, const std::string& sourceURL, std::string* error) {
  RuntimeHolder& holder = runtimeHolder();
  if (!holder.runtime || !holder.dispatcher) {
    if (error != nullptr) *error = "The NitroUI runtime is not started.";
    return false;
  }
  try {
    holder.dispatcher->withJSEntry(*holder.runtime, [&] {
      auto buffer = std::make_shared<StringBuffer>(source);
      holder.runtime->evaluateJavaScript(buffer, sourceURL);
    });
    return true;
  } catch (const std::exception& exception) {
    logMessage(LOG_ERROR, "NitroUI/Harmony", "JavaScript evaluation failed (%s): %s", sourceURL.c_str(), exception.what());
    if (error != nullptr) *error = exception.what();
    return false;
  } catch (...) {
    logMessage(LOG_ERROR, "NitroUI/Harmony", "JavaScript evaluation failed (%s): unknown error", sourceURL.c_str());
    if (error != nullptr) *error = "Unknown JavaScript error.";
    return false;
  }
}

void setRuntimeReloadHandler(std::function<bool()> handler) {
  std::lock_guard<std::mutex> lock(reloadMutex());
  reloadHandler() = std::move(handler);
}

bool requestRuntimeReload() {
  std::function<bool()> handler;
  {
    std::lock_guard<std::mutex> lock(reloadMutex());
    handler = reloadHandler();
  }
  if (!handler) return false;
  return handler();
}

} // namespace margelo::nitro::harmony_runtime
