#include "HarmonyDevServer.hpp"

#include "HarmonyDevBundle.hpp"
#include "HarmonyDevSupport.hpp"
#include "HarmonyHttp.hpp"
#include "HarmonyPlatform.hpp"
#include "HarmonyRendererClasses.hpp"
#include "HarmonyRuntimeHost.hpp"

#include <hilog/log.h>

#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace margelo::nitro::dev::harmony {

namespace {

namespace renderer = ::margelo::nitro::renderer::harmony;
namespace runtime = ::margelo::nitro::harmony_runtime;
namespace http = ::margelo::nitro::networking::harmony::http;

constexpr int kClientTimeoutMs = 8000;
constexpr int kAppTimeoutMs = 60000;

struct Session {
  std::mutex mutex;
  bool active = false;
  uint64_t generation = 0;
};

Session& session() {
  static Session instance;
  return instance;
}

void logInfo(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  char buffer[2048];
  vsnprintf(buffer, sizeof(buffer), format, arguments);
  va_end(arguments);
  runtime::logMessage(LOG_INFO, "NitroUI/Harmony", "%s", buffer);
}

void logError(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  char buffer[2048];
  vsnprintf(buffer, sizeof(buffer), format, arguments);
  va_end(arguments);
  runtime::logMessage(LOG_ERROR, "NitroUI/Harmony", "%s", buffer);
}

bool isCurrentGeneration(uint64_t generation) {
  Session& state = session();
  std::lock_guard<std::mutex> lock(state.mutex);
  return state.active && state.generation == generation;
}

void postToMain(std::function<void()> task) {
  runtime::postToMainThread(std::move(task));
}

using OpenCallback = Callback<void(const std::string&, bool)>;

void beginLoad(const std::string& serverURL, bool useSavedBundle);

OpenCallback makeOpenCallback() {
  return OpenCallback::make(std::function<void(const std::string&, bool)>(
      [](const std::string& url, bool saved) { beginLoad(url, saved); }));
}

void showLauncherForSelection() {
  devShowLauncher(makeOpenCallback(), std::nullopt);
}

void applyReady(uint64_t generation, const std::string& serverURL, bool fromCache, std::string clientSource,
                std::string appSource, std::optional<StagedBundle> staged);

void postReady(uint64_t generation, const std::string& serverURL, bool fromCache, std::string clientSource,
               std::string appSource, std::optional<StagedBundle> staged) {
  postToMain([generation, serverURL, fromCache, clientSource = std::move(clientSource),
              appSource = std::move(appSource), staged = std::move(staged)]() mutable {
    applyReady(generation, serverURL, fromCache, std::move(clientSource), std::move(appSource), std::move(staged));
  });
}

void applyBuildError(uint64_t generation, const std::string& serverURL, std::string clientSource, std::string title,
                     std::string message);

void postBuildError(uint64_t generation, const std::string& serverURL, std::string clientSource, std::string title,
                    std::string message) {
  postToMain([generation, serverURL, clientSource = std::move(clientSource), title = std::move(title),
              message = std::move(message)]() mutable {
    applyBuildError(generation, serverURL, std::move(clientSource), std::move(title), std::move(message));
  });
}

void applyError(uint64_t generation, std::string title, std::string message);

void postError(uint64_t generation, std::string title, std::string message) {
  postToMain([generation, title = std::move(title), message = std::move(message)]() mutable {
    applyError(generation, std::move(title), std::move(message));
  });
}

void runLoad(uint64_t generation, const std::string& serverURL, bool useSavedBundle) {
  const std::string filesDirectory = runtime::filesDirectory();
  if (useSavedBundle) {
    if (auto saved = readSavedBundle(filesDirectory, serverURL)) {
      postReady(generation, serverURL, true, std::move(saved->client), std::move(saved->app), std::nullopt);
      return;
    }
  }

  std::string clientSource;
  std::string appSource;
  try {
    DevDownload client = download(devClientURL(serverURL), kClientTimeoutMs);
    if (client.status != 200) {
      postError(generation, "Dev Server Error",
                devClientURL(serverURL) + " returned HTTP " + std::to_string(client.status) + ".");
      return;
    }
    DevDownload app = download(devAppURL(serverURL), kAppTimeoutMs);
    if (app.status == 500) {
      std::optional<DevBuildError> buildError = parseDevBuildError(app.body);
      std::string title = buildError.has_value() ? buildError->title : std::string("Build Error");
      std::string message;
      if (buildError.has_value()) message = buildError->message;
      else if (!app.body.empty()) message = app.body;
      else message = "The dev server could not build the app bundle.";
      postBuildError(generation, serverURL, std::move(client.body), std::move(title), std::move(message));
      return;
    }
    if (app.status != 200) {
      postError(generation, "Dev Server Error",
                devAppURL(serverURL) + " returned HTTP " + std::to_string(app.status) + ".");
      return;
    }
    clientSource = std::move(client.body);
    appSource = std::move(app.body);
  } catch (const std::exception& error) {
    if (!isCurrentGeneration(generation)) return;
    logInfo("dev: %s is unreachable (%s)", serverURL.c_str(), error.what());
    if (auto saved = readSavedBundle(filesDirectory, serverURL)) {
      logInfo("dev: using the saved bundle for %s", serverURL.c_str());
      postReady(generation, serverURL, true, std::move(saved->client), std::move(saved->app), std::nullopt);
      return;
    }
    postError(generation, "Dev Server Error", error.what());
    return;
  }

  if (!isCurrentGeneration(generation)) return;
  std::optional<StagedBundle> staged = stageSavedBundle(filesDirectory, serverURL, clientSource, appSource);
  if (!staged.has_value()) logInfo("dev: could not stage the saved bundle for %s", serverURL.c_str());
  postReady(generation, serverURL, false, std::move(clientSource), std::move(appSource), std::move(staged));
}

void beginLoad(const std::string& serverURL, bool useSavedBundle) {
  Session& state = session();
  uint64_t generation = 0;
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    if (!state.active) return;
    generation = ++state.generation;
  }
  const std::string normalized = normalizeDevServerURL(serverURL);
  devHideLauncher();
  devShowLoading(false);
  logInfo("dev: loading %s%s", normalized.c_str(), useSavedBundle ? " (saved bundle)" : "");
  try {
    std::thread([generation, normalized, useSavedBundle]() { runLoad(generation, normalized, useSavedBundle); })
        .detach();
  } catch (const std::exception& error) {
    postError(generation, "Dev Server Error",
              std::string("Could not start the dev server request: ") + error.what());
  }
}

void applyReady(uint64_t generation, const std::string& serverURL, bool fromCache, std::string clientSource,
                std::string appSource, std::optional<StagedBundle> staged) {
  auto discardStaged = [&] {
    if (staged.has_value()) discardSavedBundle(*staged);
  };
  if (!isCurrentGeneration(generation)) {
    discardStaged();
    return;
  }
  if (!runtime::hasRuntime()) {
    discardStaged();
    logInfo("dev: ignoring bundle load because the runtime is stopped");
    return;
  }

  const std::string base = normalizeDevServerURL(serverURL);
  devPrepareSession(serverURL, fromCache);
  logInfo("dev: evaluating client.js for %s (%zu bytes, cached=%d)", base.c_str(), clientSource.size(), fromCache ? 1 : 0);
  std::string error;
  if (!runtime::evaluateJavaScriptSource(clientSource, base + "/client.js", &error)) {
    discardStaged();
    if (!isCurrentGeneration(generation)) return;
    logError("dev: client.js evaluation failed: %s", error.c_str());
    devShowLoadError(error.empty() ? std::string("Failed to evaluate client.js.") : error, "Dev Client Error");
    showLauncherForSelection();
    return;
  }
  if (!isCurrentGeneration(generation)) {
    discardStaged();
    return;
  }
  logInfo("dev: evaluating app.js for %s (%zu bytes)", base.c_str(), appSource.size());
  if (!runtime::evaluateJavaScriptSource(appSource, base + "/app.js", &error)) {
    discardStaged();
    logError("dev: app.js evaluation failed: %s", error.c_str());
    devShowLoadError(error.empty() ? std::string("Failed to evaluate app.js.") : error, "Bundle Error");
    return;
  }
  if (!isCurrentGeneration(generation)) {
    discardStaged();
    return;
  }

  try {
    runtime::RuntimeHolder& holder = runtime::runtimeHolder();
    // HybridWindow::~HybridWindow also unmounts its root, but the previous window
    // can outlive holder.window through JavaScript hybrid wrappers or pending
    // callbacks. Detach the old root explicitly so the replacement window is the
    // only root in the NodeContent as soon as it is shown.
    if (holder.window) holder.window->unmountRoot();
    holder.window.reset();
    auto window = renderer::HybridApplication::createWindow();
    if (!window) throw std::runtime_error("Application.registerRoot returned no window.");
    holder.window = window;
    holder.window->makeKeyAndVisible();
  } catch (const std::exception& exception) {
    discardStaged();
    logError("dev: window creation failed: %s", exception.what());
    devShowLoadError(std::string("Window creation failed: ") + exception.what(), "Bundle Error");
    return;
  }

  markDevAppLoaded();
  devHideBuildError();
  devHideLoading();
  if (staged.has_value() && !fromCache) {
    if (!publishSavedBundle(runtime::filesDirectory(), serverURL, *staged)) {
      logInfo("dev: could not publish the saved bundle for %s", serverURL.c_str());
      discardSavedBundle(*staged);
    }
  }
  logInfo("dev: app bundle loaded from %s (cached=%d)", base.c_str(), fromCache ? 1 : 0);
}

void applyBuildError(uint64_t generation, const std::string& serverURL, std::string clientSource, std::string title,
                     std::string message) {
  if (!isCurrentGeneration(generation) || !runtime::hasRuntime()) return;
  const std::string base = normalizeDevServerURL(serverURL);
  devPrepareSession(serverURL, false);
  logInfo("dev: app.js build error for %s: %s", base.c_str(), title.c_str());
  std::string error;
  if (!runtime::evaluateJavaScriptSource(clientSource, base + "/client.js", &error)) {
    logError("dev: client.js evaluation failed: %s", error.c_str());
    devShowLoadError(error.empty() ? std::string("Failed to evaluate client.js.") : error, "Dev Client Error");
    showLauncherForSelection();
    return;
  }
  devShowBuildError(title, message);
}

void applyError(uint64_t generation, std::string title, std::string message) {
  if (!isCurrentGeneration(generation)) return;
  logError("dev: %s: %s", title.c_str(), message.c_str());
  devShowLoadError(message, title);
  showLauncherForSelection();
}

} // namespace

DevDownload download(const std::string& url, int timeoutMs) {
  try {
    http::HttpResponse response = http::get(url, nullptr, std::chrono::milliseconds(timeoutMs));
    return DevDownload{response.status, std::move(response.body)};
  } catch (const std::exception& error) {
    throw std::runtime_error(std::string("GET ") + url + " failed: " + error.what());
  }
}

void startDevMode(const std::string& initialServerURL) {
  const std::string normalized = normalizeDevServerURL(initialServerURL);
  if (normalized.empty()) throw std::runtime_error("NitroUI.start received an empty devServerURL.");
  for (const char character : normalized) {
    if (static_cast<unsigned char>(character) <= 0x20 || character == 0x7f) {
      throw std::runtime_error("NitroUI.start received an invalid devServerURL.");
    }
  }
  try {
    http::parseUrl(normalized);
  } catch (const std::exception& error) {
    throw std::runtime_error(std::string("NitroUI.start received an invalid devServerURL: ") + error.what());
  }

  Session& state = session();
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    state.active = true;
    ++state.generation;
  }
  runtime::setRuntimeReloadHandler(reloadDevSession);
  devSeedServerURL(normalized);
  logInfo("dev: entering dev mode for %s", normalized.c_str());
  showLauncherForSelection();
}

void shutdownDevServer() {
  Session& state = session();
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    state.active = false;
    ++state.generation;
  }
  runtime::setRuntimeReloadHandler(nullptr);
}

bool reloadDevSession() {
  Session& state = session();
  uint64_t generation = 0;
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    if (!state.active) return false;
    generation = state.generation;
  }
  if (!runtime::hasRuntime()) return false;
  postToMain([generation] {
    if (!isCurrentGeneration(generation)) return;
    logInfo("dev: reloading the app bundle");
    showLauncherForSelection();
  });
  return true;
}

} // namespace margelo::nitro::dev::harmony
