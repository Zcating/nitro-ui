#include "HarmonyPlatform.hpp"
#include <rawfile/raw_file.h>
#include <rawfile/raw_file_manager.h>

#include <hilog/log.h>
#include <rawfile/raw_file.h>
#include <rawfile/raw_file_manager.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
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
};

PlatformState& state() {
  static PlatformState instance;
  return instance;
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

void onFrame(uint64_t nanoTimestamp, uint32_t, void*) {
  PlatformState& s = state();
  double now = static_cast<double>(nanoTimestamp) / 1'000'000.0;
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
  int32_t result = OH_ArkUI_PostFrameCallback(s.config.uiContext, nullptr, onFrame);
  if (result != 0) {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.framePosted = false;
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

void initializeHarmonyPlatform(const PlatformConfig& config) {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.config = config;
  s.mainThread = std::this_thread::get_id();
  s.initialized = true;
  s.lastFrameTime = 0;
  logMessage(LOG_INFO, "NitroUI/Harmony", "platform initialized %.1fx%.1f scale=%.2f", config.width, config.height, config.density);
}

void shutdownHarmonyPlatform() {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.tasks.clear();
  s.frames.clear();
  s.timers.clear();
  s.animators.clear();
  if (s.config.resourceManager != nullptr) {
    OH_ResourceManager_ReleaseNativeResourceManager(s.config.resourceManager);
    s.config.resourceManager = nullptr;
  }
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
  postFrameCallback();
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
  postFrameCallback();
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
  postFrameCallback();
  return id;
}

void cancelTimer(uint64_t id) {
  PlatformState& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.timers.erase(std::remove_if(s.timers.begin(), s.timers.end(), [id](const TimerEntry& e) { return e.id == id; }), s.timers.end());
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
