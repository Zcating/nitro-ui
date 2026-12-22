#pragma once

#include <arkui/native_interface.h>
#include <arkui/native_node.h>
#include <arkui/native_node_napi.h>
#include <arkui/ui_input_event.h>
#include <napi/native_api.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

struct NativeResourceManager;

namespace margelo::nitro::harmony_runtime {

struct ViewportSize {
  double width = 0;
  double height = 0;
};

struct PlatformConfig {
  napi_env env = nullptr;
  ArkUI_NodeContentHandle content = nullptr;
  ArkUI_ContextHandle uiContext = nullptr;
  NativeResourceManager* resourceManager = nullptr;
  double width = 0;
  double height = 0;
  double density = 1;
  double safeAreaTop = 0;
  double safeAreaRight = 0;
  double safeAreaBottom = 0;
  double safeAreaLeft = 0;
  std::string filesDirectory;
  napi_ref registerFontCallback = nullptr;
  napi_ref openURLCallback = nullptr;
  napi_ref dismissKeyboardCallback = nullptr;
  napi_ref splashCallback = nullptr;
  /** Initial system color mode reported by the ArkTS host. */
  bool systemDark = false;
};

void initializeHarmonyPlatform(const PlatformConfig& config);
void shutdownHarmonyPlatform();

ArkUI_NativeNodeAPI_1* nodeApi();
ArkUI_NodeContentHandle rootContent();
ArkUI_ContextHandle uiContext();
NativeResourceManager* resourceManager();
ViewportSize viewportSize();
double displayScale();
double safeAreaTop();
double safeAreaRight();
double safeAreaBottom();
double safeAreaLeft();
const std::string& filesDirectory();

// Reads a file relative to the rawfile root. Returns an empty optional if missing.
bool readRawFile(const std::string& path, std::string& out);
bool rawFileExists(const std::string& path);

// Main-thread work queue. All interactions with ArkUI and the Hermes VM happen
// on the UI thread. Calls from worker threads wake the UI thread through a
// Node-API threadsafe function.
void postToMainThread(std::function<void()> task);
bool isMainThread();
void scheduleFrameIfNeeded();

// Monotonic milliseconds since boot.
double monotonicTimeMilliseconds();
double latestFrameTimeMilliseconds();

// One-shot frame callbacks. Callbacks run on the UI thread.
uint64_t requestFrame(std::function<void(double timestampMs)> callback);
void cancelFrame(uint64_t id);

uint64_t scheduleTimer(double delayMs, double intervalMs, std::function<void()> callback);
void cancelTimer(uint64_t id);

// Delivers pending main-thread work, frame callbacks and due timers.
void drainMainThreadWork();

// Logging helper (hilog).
void logMessage(int level, const char* tag, const char* format, ...);

// Copies plain text to the system pasteboard through the ArkUI pasteboard NDK.
bool setClipboardText(const std::string& text);

// ---------------------------------------------------------------------------
// ArkTS host bridge
//
// ArkTS reports host state through the Node-API module functions in
// NitroUIHarmonyNapi.cpp (keyboard height, safe area, viewport, system color
// mode, back press). Native code reaches ArkTS through the optional callbacks
// in NitroUIOptions (registerFont, openURL, dismissKeyboard, splash), stored as
// napi_refs and released on re-init and shutdown. Host callbacks always run on
// the main (ArkTS/JS) thread.
// ---------------------------------------------------------------------------

bool systemIsDark();
double keyboardHeightPx();
/** Keyboard inset in vp (the height reported in px divided by the display scale). */
double keyboardInset();
void hostSetKeyboardHeightPx(double px);
void hostSetSafeArea(double top, double right, double bottom, double left);
void hostSetViewport(double width, double height);
void hostSetSystemDark(bool dark);

// Native observers invoked on the main thread when the host reports a change.
void addKeyboardInsetListener(std::function<void(double inset)> listener);
// Runs a callback inside a JS entry so microtasks queued by JS reactions drain.
// Installed with the Hermes dispatcher during NitroUI.start.
void setHostJSEntry(std::function<void(const std::function<void()>&)> runner);
void addColorSchemeListener(std::function<void(bool dark)> listener);
void addWindowMetricsListener(std::function<void()> listener);

// System back press routing. Navigation installs the handler; returns true when consumed.
void setBackPressHandler(std::function<bool()> handler);
bool dispatchBackPress();

bool hostHasOpenURLCallback();
bool hostHasDismissKeyboardCallback();
bool hostHasSplashCallback();
void hostOpenURL(const std::string& url, std::function<void(bool success, const std::string& error)> completion);
void hostDismissKeyboard(bool keepFocus, bool animated, std::function<void(bool success, const std::string& error)> completion);
void hostSetSplashVisible(bool visible);

// Notifies the ArkTS host (text.FontCollection.loadFontSync) that a font file was written.
void notifyFontRegistered(const std::string& familyName, const std::string& filePath);
// Reads plain text from the system pasteboard (needs the read permission to succeed).
std::optional<std::string> readClipboardText();

} // namespace margelo::nitro::harmony_runtime
