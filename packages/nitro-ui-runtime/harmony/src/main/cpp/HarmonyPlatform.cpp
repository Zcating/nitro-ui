#include "HarmonyPlatform.hpp"
#include <database/pasteboard/oh_pasteboard.h>
#include <database/udmf/udmf.h>
#include <database/udmf/uds.h>
#include <rawfile/raw_file.h>
#include <rawfile/raw_file_manager.h>

#include <hilog/log.h>
#include <rawfile/raw_file.h>
#include <rawfile/raw_file_manager.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <optional>

namespace margelo::nitro::harmony_runtime {

namespace {

struct FrameCallbackEntry {
  uint64_t id;
  std::function<void(double)> callback;
};

struct TimerEntry {
  uint64_t id;
  double deadline;
  double interval;
  std::function<void()> callback;
};

struct PlatformState {
  PlatformConfig config;
  std::thread::id mainThread;
  std::mutex mutex;
  std::deque<std::function<void()>> tasks;
  std::vector<FrameCallbackEntry> frames;
  std::vector<TimerEntry> timers;
  std::map<uint64_t, std::function<void(uint64_t, double)>> animators;
  uint64_t nextId = 1;
  bool framePosted = false;
  double lastFrameTime = 0;
  bool initialized = false;
  napi_threadsafe_function wake = nullptr;
  std::mutex wakeMutex;

  // ArkTS host state (all values in vp except the raw keyboard height).
  double keyboardHeightPx = 0;
  bool systemDark = false;
  std::function<bool()> backPressHandler;
  std::vector<std::function<void(double)>> keyboardInsetListeners;
  std::vector<std::function<void(bool)>> colorSchemeListeners;
  std::vector<std::function<void()>> windowMetricsListeners;
  std::function<void(const std::function<void()>&)> runJSEntry;
};

PlatformState& state() {
  static PlatformState instance;
  return instance;
}

void invokeWithJSEntry(const std::function<void()>& function) {
  std::function<void(const std::function<void()>&)> runner;
  {
    PlatformState& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    runner = s.runJSEntry;
  }
  if (runner) {
    runner(function);
    return;
  }
  function();
}

void postFrameCallback();

void drainLocked(std::unique_lock<std::mutex>& lock) {
  PlatformState& s = state();
  auto tasks = std::move(s.tasks);
  s.tasks.clear();
  lock.unlock();
  for (auto& task : tasks) {
    try {
      task();
    } catch (const std::exception& e) {
      logMessage(LOG_ERROR, "NitroUI/Harmony", "main-thread task threw: %s", e.what());
    } catch (...) {
      logMessage(LOG_ERROR, "NitroUI/Harmony", "main-thread task threw an unknown exception");
    }
  }
  lock.lock();
}

void onFrame(uint64_t, uint32_t, void*) {
  PlatformState& s = state();
  // The idle-frame callback reports time left in the frame, not a timestamp.
  double now = monotonicTimeMilliseconds();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.framePosted = false;
    s.lastFrameTime = now;
  }
  drainMainThreadWork();
  PlatformState& s2 = state();
  std::unique_lock<std::mutex> lock(s2.mutex);
  if (!s2.tasks.empty() || !s2.frames.empty() || !s2.timers.empty() || !s2.animators.empty()) {
    lock.unlock();
    postFrameCallback();
  }
}

void postFrameCallback() {
  PlatformState& s = state();
  if (s.config.uiContext == nullptr) return;
  if (!isMainThread()) return;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.framePosted) return;
    s.framePosted = true;
  }
  // OH_ArkUI_PostFrameCallback only runs when ArkUI renders a frame, so timers and
  // frame callbacks would stall while the UI is idle. The idle-frame callback asks
  // ArkUI to render a frame when none is scheduled, which keeps the loop alive.
  int32_t result = OH_ArkUI_PostIdleCallback(s.config.uiContext, nullptr, onFrame);
  if (result != 0) {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.framePosted = false;
  }
}

// Registered work is drained on the UI thread by onFrame. Worker threads cannot
// call OH_ArkUI_PostFrameCallback, so posting from one wakes the UI (JS) thread
// through a Node-API threadsafe function, which drains queued work on that thread.
void onMainThreadWakeup(napi_env, napi_value, void*, void*) {
  drainMainThreadWork();
  PlatformState& s = state();
  bool pending = false;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    pending = !s.tasks.empty() || !s.frames.empty() || !s.timers.empty() || !s.animators.empty();
  }
  if (pending) postFrameCallback();
}

void wakeMainThread() {
  PlatformState& s = state();
  if (isMainThread()) {
    postFrameCallback();
    return;
  }
  std::lock_guard<std::mutex> lock(s.wakeMutex);
  if (s.wake != nullptr) {
    napi_call_threadsafe_function(s.wake, nullptr, napi_tsfn_nonblocking);
  }
}

} // namespace

void logMessage(int level, const char* tag, const char* format, ...) {
  va_list args;
  va_start(args, format);
  char buffer[2048];
  vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  OH_LOG_Print(LOG_APP, static_cast<LogLevel>(level), 0xD00, tag, "%{public}s", buffer);
}

void releaseHostConfigRefs(PlatformState& s) {
  PlatformConfig& config = s.config;
  if (config.env == nullptr) return;
  napi_ref* refs[] = {
      &config.registerFontCallback,
      &config.openURLCallback,
      &config.dismissKeyboardCallback,
      &config.splashCallback,
  };
  for (napi_ref* ref : refs) {
    if (*ref != nullptr) {
      napi_delete_reference(config.env, *ref);
      *ref = nullptr;
    }
  }
}

void initializeHarmonyPlatform(const PlatformConfig& config) {
  PlatformState& s = state();
  napi_threadsafe_function previousWake = nullptr;
  {
    std::lock_guard<std::mutex> wakeLock(s.wakeMutex);
    previousWake = s.wake;
    s.wake = nullptr;
  }
  if (previousWake != nullptr) napi_release_threadsafe_function(previousWake, napi_tsfn_abort);
  std::lock_guard<std::mutex> lock(s.mutex);
  releaseHostConfigRefs(s);
  s.config = config;
  s.keyboardHeightPx = 0;
  s.systemDark = config.systemDark;
  s.mainThread = std::this_thread::get_id();
  s.initialized = true;
  s.lastFrameTime = 0;
  if (config.env != nullptr) {
    napi_value resourceName = nullptr;
    napi_threadsafe_function wake = nullptr;
    if (napi_create_string_utf8(config.env, "NitroUIMainThread", NAPI_AUTO_LENGTH, &resourceName) == napi_ok &&
        napi_create_threadsafe_function(config.env, nullptr, nullptr, resourceName, 0, 1, nullptr, nullptr, nullptr,
                                        onMainThreadWakeup, &wake) == napi_ok) {
      std::lock_guard<std::mutex> wakeLock(s.wakeMutex);
      s.wake = wake;
    } else {
      logMessage(LOG_ERROR, "NitroUI/Harmony", "could not create the main-thread wakeup function");
    }
  }
  logMessage(LOG_INFO, "NitroUI/Harmony", "platform initialized %.1fx%.1f scale=%.2f", config.width, config.height, config.density);
}

void shutdownHarmonyPlatform() {
  PlatformState& s = state();
  napi_threadsafe_function wake = nullptr;
  {
    std::lock_guard<std::mutex> wakeLock(s.wakeMutex);
    wake = s.wake;
    s.wake = nullptr;
  }
  if (wake != nullptr) napi_release_threadsafe_function(wake, napi_tsfn_abort);
  std::lock_guard<std::mutex> lock(s.mutex);
  s.tasks.clear();
  s.frames.clear();
  s.timers.clear();
  s.animators.clear();
  if (s.config.resourceManager != nullptr) {
    OH_ResourceManager_ReleaseNativeResourceManager(s.config.resourceManager);
    s.config.resourceManager = nullptr;
  }
  releaseHostConfigRefs(s);
  s.keyboardHeightPx = 0;
  s.runJSEntry = nullptr;
  s.backPressHandler = nullptr;
  s.config.content = nullptr;
  s.config.uiContext = nullptr;
  s.initialized = false;
}

ArkUI_NativeNodeAPI_1* nodeApi() {
  static ArkUI_NativeNodeAPI_1* api = nullptr;
  if (api == nullptr) {
    OH_ArkUI_GetModuleInterface(ARKUI_NATIVE_NODE, ArkUI_NativeNodeAPI_1, api);
  }
  return api;
}

ArkUI_NodeContentHandle rootContent() {
  return state().config.content;
}

ViewportSize viewportSize() {
  PlatformState& s = state();
  return {s.config.width, s.config.height};
}

ArkUI_ContextHandle uiContext() {
  return state().config.uiContext;
}

NativeResourceManager* resourceManager() {
  return state().config.resourceManager;
}

double displayScale() {
  return state().config.density;
}

double safeAreaTop() {
  return state().config.safeAreaTop;
}

double safeAreaRight() {
  return state().config.safeAreaRight;
}

double safeAreaBottom() {
  return state().config.safeAreaBottom;
}

double safeAreaLeft() {
  return state().config.safeAreaLeft;
}

const std::string& filesDirectory() {
  return state().config.filesDirectory;
}

bool readRawFile(const std::string& path, std::string& out) {
  PlatformState& s = state();
  if (s.config.resourceManager == nullptr) return false;
  RawFile* file = OH_ResourceManager_OpenRawFile(s.config.resourceManager, path.c_str());
  if (file == nullptr) return false;
  long size = OH_ResourceManager_GetRawFileSize(file);
  if (size < 0) {
    OH_ResourceManager_CloseRawFile(file);
    return false;
  }
  out.resize(static_cast<size_t>(size));
  size_t offset = 0;
  while (offset < out.size()) {
    int read = OH_ResourceManager_ReadRawFile(file, out.data() + offset, out.size() - offset);
    if (read <= 0) break;
    offset += static_cast<size_t>(read);
  }
  OH_ResourceManager_CloseRawFile(file);
  out.resize(offset);
  return offset == static_cast<size_t>(size);
}

bool rawFileExists(const std::string& path) {
  PlatformState& s = state();
  if (s.config.resourceManager == nullptr) return false;
  RawFile* file = OH_ResourceManager_OpenRawFile(s.config.resourceManager, path.c_str());
  if (file == nullptr) return false;
  OH_ResourceManager_CloseRawFile(file);
  return true;
}

bool isMainThread() {
  PlatformState& s = state();
  return std::this_thread::get_id() == s.mainThread;
}

void postToMainThread(std::function<void()> task) {
  PlatformState& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.tasks.push_back(std::move(task));
  }
  scheduleFrameIfNeeded();
}

void scheduleFrameIfNeeded() {
  wakeMainThread();
}

double monotonicTimeMilliseconds() {
  using namespace std::chrono;
  return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

double latestFrameTimeMilliseconds() {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (s.lastFrameTime > 0) return s.lastFrameTime;
  return monotonicTimeMilliseconds();
}

uint64_t requestFrame(std::function<void(double)> callback) {
  PlatformState& s = state();
  uint64_t id;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    id = s.nextId++;
    s.frames.push_back({id, std::move(callback)});
  }
  wakeMainThread();
  return id;
}

void cancelFrame(uint64_t id) {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.frames.erase(std::remove_if(s.frames.begin(), s.frames.end(), [id](const FrameCallbackEntry& e) { return e.id == id; }), s.frames.end());
}

// Timer helpers used by core Timers implementation.
uint64_t scheduleTimer(double delayMs, double intervalMs, std::function<void()> callback);
void cancelTimer(uint64_t id);

uint64_t scheduleTimer(double delayMs, double intervalMs, std::function<void()> callback) {
  PlatformState& s = state();
  uint64_t id;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    id = s.nextId++;
    double now = monotonicTimeMilliseconds();
    double delay = delayMs < 0 || delayMs != delayMs ? 0 : delayMs;
    s.timers.push_back({id, now + delay, intervalMs, std::move(callback)});
  }
  wakeMainThread();
  return id;
}

void cancelTimer(uint64_t id) {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.timers.erase(std::remove_if(s.timers.begin(), s.timers.end(), [id](const TimerEntry& e) { return e.id == id; }), s.timers.end());
}

bool setClipboardText(const std::string& text) {
  OH_Pasteboard* pasteboard = OH_Pasteboard_Create();
  if (pasteboard == nullptr) {
    logMessage(LOG_ERROR, "NitroUI/Harmony", "clipboard: OH_Pasteboard_Create returned null");
    return false;
  }
  OH_UdmfData* data = OH_UdmfData_Create();
  OH_UdmfRecord* record = OH_UdmfRecord_Create();
  OH_UdsPlainText* plainText = OH_UdsPlainText_Create();
  bool copied = false;
  if (data != nullptr && record != nullptr && plainText != nullptr &&
      OH_UdsPlainText_SetContent(plainText, text.c_str()) == 0 &&
      OH_UdmfRecord_AddPlainText(record, plainText) == 0 && OH_UdmfData_AddRecord(data, record) == 0) {
    const int status = OH_Pasteboard_SetData(pasteboard, data);
    const bool hasText = status == 0 && OH_Pasteboard_HasType(pasteboard, "text/plain");
    copied = status == 0;
    logMessage(copied ? LOG_INFO : LOG_ERROR, "NitroUI/Harmony",
               "clipboard: wrote %zu bytes (status=%d, hasPlainText=%d)", text.size(), status, hasText ? 1 : 0);
  } else {
    logMessage(LOG_ERROR, "NitroUI/Harmony", "clipboard: could not build plain-text clipboard data");
  }
  if (plainText != nullptr) OH_UdsPlainText_Destroy(plainText);
  if (record != nullptr) OH_UdmfRecord_Destroy(record);
  if (data != nullptr) OH_UdmfData_Destroy(data);
  OH_Pasteboard_Destroy(pasteboard);
  return copied;
}

std::optional<std::string> readClipboardText() {
  OH_Pasteboard* pasteboard = OH_Pasteboard_Create();
  if (pasteboard == nullptr) {
    logMessage(LOG_ERROR, "NitroUI/Harmony", "clipboard: OH_Pasteboard_Create returned null while reading");
    return std::nullopt;
  }
  int status = 0;
  OH_UdmfData* data = OH_Pasteboard_GetData(pasteboard, &status);
  std::optional<std::string> result;
  if (data != nullptr && status == 0) {
    OH_UdsPlainText* plainText = OH_UdsPlainText_Create();
    if (plainText != nullptr && OH_UdmfData_GetPrimaryPlainText(data, plainText) == 0) {
      const char* content = OH_UdsPlainText_GetContent(plainText);
      if (content != nullptr) result = std::string(content);
    }
    if (plainText != nullptr) OH_UdsPlainText_Destroy(plainText);
  }
  if (data != nullptr) OH_UdmfData_Destroy(data);
  OH_Pasteboard_Destroy(pasteboard);
  logMessage(result.has_value() ? LOG_INFO : LOG_WARN, "NitroUI/Harmony",
             "clipboard: read status=%d bytes=%zu", status, result.has_value() ? result->size() : 0);
  return result;
}

// ---------------------------------------------------------------------------
// ArkTS host bridge
// ---------------------------------------------------------------------------

namespace {

void runOnMainThread(std::function<void()> task) {
  if (isMainThread()) {
    task();
  } else {
    postToMainThread(std::move(task));
  }
}

bool callHostFunction(napi_ref ref, size_t argc, napi_value* argv, const char* name) {
  PlatformState& s = state();
  napi_env env = s.config.env;
  if (env == nullptr || ref == nullptr) return false;
  napi_value fn = nullptr;
  if (napi_get_reference_value(env, ref, &fn) != napi_ok || fn == nullptr) return false;
  napi_value global = nullptr;
  napi_get_global(env, &global);
  napi_value result = nullptr;
  napi_status status = napi_call_function(env, global, fn, argc, argv, &result);
  bool pending = false;
  napi_is_exception_pending(env, &pending);
  if (pending) {
    napi_value error = nullptr;
    napi_get_and_clear_last_exception(env, &error);
  }
  const bool ok = status == napi_ok && !pending;
  if (!ok) {
    logMessage(LOG_ERROR, "NitroUI/Harmony", "host callback %s failed (pending=%d)", name, pending ? 1 : 0);
  }
  return ok;
}

struct HostCompletion {
  std::function<void(bool, const std::string&)> callback;
  bool done = false;
};

struct HostCompletionBox {
  std::shared_ptr<HostCompletion> completion;
};

napi_value hostCompletionTrampoline(napi_env env, napi_callback_info info) {
  size_t argc = 2;
  napi_value args[2] = {nullptr, nullptr};
  void* data = nullptr;
  napi_get_cb_info(env, info, &argc, args, nullptr, &data);
  auto* box = static_cast<HostCompletionBox*>(data);
  if (box && box->completion && !box->completion->done) {
    bool success = false;
    if (argc > 0) {
      napi_valuetype type = napi_undefined;
      if (napi_typeof(env, args[0], &type) == napi_ok && type == napi_boolean) {
        napi_get_value_bool(env, args[0], &success);
      }
    }
    std::string message;
    if (argc > 1) {
      napi_valuetype type = napi_undefined;
      if (napi_typeof(env, args[1], &type) == napi_ok && type == napi_string) {
        size_t length = 0;
        if (napi_get_value_string_utf8(env, args[1], nullptr, 0, &length) == napi_ok && length > 0) {
          message.resize(length + 1);
          napi_get_value_string_utf8(env, args[1], message.data(), length + 1, &length);
          message.resize(length);
        }
      }
    }
    box->completion->done = true;
    auto callback = std::move(box->completion->callback);
    if (callback) {
      invokeWithJSEntry([&callback, success, &message]() {
        try {
          callback(success, message);
        } catch (...) {
        }
      });
    }
  }
  napi_value undefined = nullptr;
  napi_get_undefined(env, &undefined);
  return undefined;
}

napi_value makeHostCompletion(napi_env env, const std::shared_ptr<HostCompletion>& completion) {
  auto* box = new HostCompletionBox{completion};
  napi_value fn = nullptr;
  if (napi_create_function(env, "complete", NAPI_AUTO_LENGTH, hostCompletionTrampoline, box, &fn) != napi_ok) {
    delete box;
    return nullptr;
  }
  if (napi_add_finalizer(env, fn, box,
                         [](napi_env, void* data, void*) { delete static_cast<HostCompletionBox*>(data); },
                         nullptr, nullptr) != napi_ok) {
    delete box;
    return nullptr;
  }
  return fn;
}

void finishHostCompletion(const std::shared_ptr<HostCompletion>& completion, bool success, const std::string& error) {
  if (!completion || completion->done) return;
  completion->done = true;
  auto callback = std::move(completion->callback);
  if (callback) {
    invokeWithJSEntry([&callback, success, &error]() {
      try {
        callback(success, error);
      } catch (...) {
      }
    });
  }
}

void invokeHostCompletionCallback(napi_ref ref, const char* name, const std::string& url, bool withKeyboardOptions,
                                  bool keepFocus, bool animated,
                                  std::function<void(bool, const std::string&)> completion) {
  runOnMainThread([ref, name, url, withKeyboardOptions, keepFocus, animated,
                   completion = std::move(completion)]() mutable {
    PlatformState& s = state();
    napi_env env = s.config.env;
    if (env == nullptr || ref == nullptr) {
      if (completion) completion(false, std::string("The host does not provide ") + name + ".");
      return;
    }
    napi_value fn = nullptr;
    if (napi_get_reference_value(env, ref, &fn) != napi_ok || fn == nullptr) {
      if (completion) completion(false, std::string("The host ") + name + " callback is no longer available.");
      return;
    }
    auto shared = std::make_shared<HostCompletion>();
    shared->callback = completion;
    napi_value completeFn = makeHostCompletion(env, shared);
    if (completeFn == nullptr) {
      finishHostCompletion(shared, false, "Could not create the host completion callback.");
      return;
    }
    napi_value argv[3] = {nullptr, nullptr, completeFn};
    size_t argc = 2;
    if (withKeyboardOptions) {
      napi_get_boolean(env, keepFocus, &argv[0]);
      napi_get_boolean(env, animated, &argv[1]);
      argc = 3;
    } else {
      napi_create_string_utf8(env, url.c_str(), url.size(), &argv[0]);
      argv[1] = completeFn;
      argc = 2;
    }
    napi_value global = nullptr;
    napi_get_global(env, &global);
    napi_value result = nullptr;
    napi_status status = napi_call_function(env, global, fn, argc, argv, &result);
    bool pending = false;
    napi_is_exception_pending(env, &pending);
    if (pending) {
      napi_value error = nullptr;
      napi_get_and_clear_last_exception(env, &error);
    }
    if ((status != napi_ok || pending) && !shared->done) {
      finishHostCompletion(shared, false, std::string("The host ") + name + " callback failed.");
    }
  });
}

} // namespace

bool systemIsDark() {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  return s.systemDark;
}

double keyboardHeightPx() {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  return s.keyboardHeightPx;
}

double keyboardInset() {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  const double scale = s.config.density > 0 ? s.config.density : 1.0;
  return std::max(0.0, s.keyboardHeightPx / scale);
}

void hostSetKeyboardHeightPx(double px) {
  runOnMainThread([px]() {
    PlatformState& s = state();
    const double next = std::isfinite(px) && px > 0 ? px : 0.0;
    {
      std::lock_guard<std::mutex> lock(s.mutex);
      if (s.keyboardHeightPx == next) return;
      s.keyboardHeightPx = next;
    }
    const double scale = s.config.density > 0 ? s.config.density : 1.0;
    const double inset = next / scale;
    logMessage(LOG_INFO, "NitroUI/Harmony", "host keyboard height px=%g inset=%gvp", next, inset);
    auto listeners = s.keyboardInsetListeners;
    for (auto& listener : listeners) {
      if (!listener) continue;
      try {
        listener(inset);
      } catch (const std::exception& e) {
        logMessage(LOG_ERROR, "NitroUI/Harmony", "keyboard inset listener threw: %s", e.what());
      } catch (...) {
      }
    }
    drainMainThreadWork();
  });
}

void hostSetSafeArea(double top, double right, double bottom, double left) {
  runOnMainThread([top, right, bottom, left]() {
    PlatformState& s = state();
    const double scale = s.config.density > 0 ? s.config.density : 1.0;
    const double nextTop = std::max(0.0, std::isfinite(top) ? top / scale : 0.0);
    const double nextRight = std::max(0.0, std::isfinite(right) ? right / scale : 0.0);
    const double nextBottom = std::max(0.0, std::isfinite(bottom) ? bottom / scale : 0.0);
    const double nextLeft = std::max(0.0, std::isfinite(left) ? left / scale : 0.0);
    bool changed = false;
    {
      std::lock_guard<std::mutex> lock(s.mutex);
      auto differs = [](double a, double b) { return std::abs(a - b) > 1e-4; };
      changed = differs(s.config.safeAreaTop, nextTop) || differs(s.config.safeAreaRight, nextRight) ||
                differs(s.config.safeAreaBottom, nextBottom) || differs(s.config.safeAreaLeft, nextLeft);
      s.config.safeAreaTop = nextTop;
      s.config.safeAreaRight = nextRight;
      s.config.safeAreaBottom = nextBottom;
      s.config.safeAreaLeft = nextLeft;
    }
    if (!changed) return;
    logMessage(LOG_INFO, "NitroUI/Harmony", "host safe area px=%g,%g,%g,%g", top, right, bottom, left);
    auto listeners = s.windowMetricsListeners;
    for (auto& listener : listeners) {
      if (!listener) continue;
      try {
        listener();
      } catch (const std::exception& e) {
        logMessage(LOG_ERROR, "NitroUI/Harmony", "window metrics listener threw: %s", e.what());
      } catch (...) {
      }
    }
    drainMainThreadWork();
  });
}

void hostSetViewport(double width, double height) {
  runOnMainThread([width, height]() {
    PlatformState& s = state();
    const double scale = s.config.density > 0 ? s.config.density : 1.0;
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0) return;
    const double nextWidth = width / scale;
    const double nextHeight = height / scale;
    bool changed = false;
    {
      std::lock_guard<std::mutex> lock(s.mutex);
      changed = std::abs(s.config.width - nextWidth) > 1e-4 || std::abs(s.config.height - nextHeight) > 1e-4;
      s.config.width = nextWidth;
      s.config.height = nextHeight;
    }
    if (!changed) return;
    logMessage(LOG_INFO, "NitroUI/Harmony", "host viewport px=%gx%g", width, height);
    auto listeners = s.windowMetricsListeners;
    for (auto& listener : listeners) {
      if (!listener) continue;
      try {
        listener();
      } catch (const std::exception& e) {
        logMessage(LOG_ERROR, "NitroUI/Harmony", "window metrics listener threw: %s", e.what());
      } catch (...) {
      }
    }
    drainMainThreadWork();
  });
}

void hostSetSystemDark(bool dark) {
  runOnMainThread([dark]() {
    PlatformState& s = state();
    {
      std::lock_guard<std::mutex> lock(s.mutex);
      if (s.systemDark == dark) return;
      s.systemDark = dark;
    }
    logMessage(LOG_INFO, "NitroUI/Harmony", "host system color scheme %s", dark ? "dark" : "light");
    auto listeners = s.colorSchemeListeners;
    for (auto& listener : listeners) {
      if (!listener) continue;
      try {
        listener(dark);
      } catch (const std::exception& e) {
        logMessage(LOG_ERROR, "NitroUI/Harmony", "color scheme listener threw: %s", e.what());
      } catch (...) {
      }
    }
    drainMainThreadWork();
  });
}

void addKeyboardInsetListener(std::function<void(double)> listener) {
  if (!listener) return;
  state().keyboardInsetListeners.push_back(std::move(listener));
}

void setHostJSEntry(std::function<void(const std::function<void()>&)> runner) {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.runJSEntry = std::move(runner);
}

void addColorSchemeListener(std::function<void(bool)> listener) {
  if (!listener) return;
  state().colorSchemeListeners.push_back(std::move(listener));
}

void addWindowMetricsListener(std::function<void()> listener) {
  if (!listener) return;
  state().windowMetricsListeners.push_back(std::move(listener));
}

void setBackPressHandler(std::function<bool()> handler) {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.backPressHandler = std::move(handler);
}

bool dispatchBackPress() {
  PlatformState& s = state();
  std::function<bool()> handler;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    handler = s.backPressHandler;
  }
  if (!handler) return false;
  try {
    return handler();
  } catch (const std::exception& e) {
    logMessage(LOG_ERROR, "NitroUI/Harmony", "back press handler threw: %s", e.what());
    return false;
  } catch (...) {
    return false;
  }
}

bool hostHasOpenURLCallback() {
  PlatformState& s = state();
  return s.config.env != nullptr && s.config.openURLCallback != nullptr;
}

bool hostHasDismissKeyboardCallback() {
  PlatformState& s = state();
  return s.config.env != nullptr && s.config.dismissKeyboardCallback != nullptr;
}

bool hostHasSplashCallback() {
  PlatformState& s = state();
  return s.config.env != nullptr && s.config.splashCallback != nullptr;
}

void hostOpenURL(const std::string& url, std::function<void(bool, const std::string&)> completion) {
  PlatformState& s = state();
  invokeHostCompletionCallback(s.config.openURLCallback, "openURL", url, false, false, true,
                               std::move(completion));
}

void hostDismissKeyboard(bool keepFocus, bool animated, std::function<void(bool, const std::string&)> completion) {
  PlatformState& s = state();
  invokeHostCompletionCallback(s.config.dismissKeyboardCallback, "dismissKeyboard", std::string(), true, keepFocus,
                               animated, std::move(completion));
}

void hostSetSplashVisible(bool visible) {
  runOnMainThread([visible]() {
    PlatformState& s = state();
    napi_env env = s.config.env;
    napi_ref ref = s.config.splashCallback;
    if (env == nullptr || ref == nullptr) return;
    napi_value fn = nullptr;
    if (napi_get_reference_value(env, ref, &fn) != napi_ok || fn == nullptr) return;
    napi_value value = nullptr;
    napi_get_boolean(env, visible, &value);
    napi_value argv[1] = {value};
    callHostFunction(ref, 1, argv, "onSplashScreenChange");
  });
}

void notifyFontRegistered(const std::string& familyName, const std::string& filePath) {
  PlatformState& s = state();
  napi_env env = nullptr;
  napi_ref ref = nullptr;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    env = s.config.env;
    ref = s.config.registerFontCallback;
  }
  if (env == nullptr || ref == nullptr) return;
  napi_value fn = nullptr;
  if (napi_get_reference_value(env, ref, &fn) != napi_ok || fn == nullptr) return;
  napi_value global = nullptr;
  napi_value nameValue = nullptr;
  napi_value pathValue = nullptr;
  napi_value result = nullptr;
  napi_get_global(env, &global);
  napi_create_string_utf8(env, familyName.c_str(), familyName.size(), &nameValue);
  napi_create_string_utf8(env, filePath.c_str(), filePath.size(), &pathValue);
  napi_value args[2] = {nameValue, pathValue};
  napi_status status = napi_call_function(env, global, fn, 2, args, &result);
  bool pending = false;
  napi_is_exception_pending(env, &pending);
  if (pending) {
    napi_value error = nullptr;
    napi_get_and_clear_last_exception(env, &error);
  }
  bool ok = status == napi_ok && !pending;
  logMessage(ok ? LOG_INFO : LOG_ERROR, "NitroUI/Harmony", "font registration callback for %s: %s", familyName.c_str(),
             ok ? "ok" : "failed");
}

void drainMainThreadWork() {
  PlatformState& s = state();
  std::unique_lock<std::mutex> lock(s.mutex);
  drainLocked(lock);

  // Run frame callbacks that were queued before this frame.
  auto frames = std::move(s.frames);
  s.frames.clear();
  double timestamp = s.lastFrameTime > 0 ? s.lastFrameTime : monotonicTimeMilliseconds();
  lock.unlock();
  for (auto& entry : frames) {
    try {
      entry.callback(timestamp);
    } catch (const std::exception& e) {
      logMessage(LOG_ERROR, "NitroUI/Harmony", "frame callback threw: %s", e.what());
    } catch (...) {
      logMessage(LOG_ERROR, "NitroUI/Harmony", "frame callback threw an unknown exception");
    }
  }
  lock.lock();
  drainLocked(lock);

  // Run due timers.
  double now = monotonicTimeMilliseconds();
  std::vector<std::function<void()>> due;
  for (auto it = s.timers.begin(); it != s.timers.end();) {
    if (it->deadline <= now) {
      auto callback = it->callback;
      if (it->interval > 0) {
        it->deadline = now + std::max(1.0, it->interval);
        ++it;
      } else {
        it = s.timers.erase(it);
      }
      due.push_back(std::move(callback));
    } else {
      ++it;
    }
  }
  lock.unlock();
  for (auto& callback : due) {
    try {
      callback();
    } catch (const std::exception& e) {
      logMessage(LOG_ERROR, "NitroUI/Harmony", "timer callback threw: %s", e.what());
    } catch (...) {
      logMessage(LOG_ERROR, "NitroUI/Harmony", "timer callback threw an unknown exception");
    }
  }
}

} // namespace margelo::nitro::harmony_runtime
