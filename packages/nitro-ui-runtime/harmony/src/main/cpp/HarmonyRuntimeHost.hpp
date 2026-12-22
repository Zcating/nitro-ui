#pragma once

#include "HarmonyDispatcher.hpp"

#include <hermes/hermes.h>
#include <napi/native_api.h>

#include <functional>
#include <memory>
#include <string>

namespace margelo::nitro::renderer::harmony {
class HybridWindow;
}

namespace margelo::nitro::harmony_runtime {

// Owns the active Hermes runtime, dispatcher and renderer window. The Node-API
// host creates and tears them down; dev code evaluates scripts through it.
struct RuntimeHolder {
  std::unique_ptr<facebook::hermes::HermesRuntime> runtime;
  std::shared_ptr<HarmonyDispatcher> dispatcher;
  std::shared_ptr<renderer::harmony::HybridWindow> window;
  napi_env env = nullptr;
  bool started = false;

  RuntimeHolder();
  ~RuntimeHolder();
  RuntimeHolder(const RuntimeHolder&) = delete;
  RuntimeHolder& operator=(const RuntimeHolder&) = delete;
};

RuntimeHolder& runtimeHolder();

// True while a Hermes runtime and dispatcher are installed.
bool hasRuntime();

// Evaluates a script inside the active runtime's JS entry on the UI thread.
// Returns false when there is no runtime or evaluation threw, and fills `error`
// with the exception message when it is non-null.
bool evaluateJavaScriptSource(const std::string& source, const std::string& sourceURL, std::string* error = nullptr);

// Installed by the dev session so Application.reloadRuntime() can reload the
// dev bundle. `requestRuntimeReload` returns false when no handler is set.
void setRuntimeReloadHandler(std::function<bool()> handler);
bool requestRuntimeReload();

} // namespace margelo::nitro::harmony_runtime
