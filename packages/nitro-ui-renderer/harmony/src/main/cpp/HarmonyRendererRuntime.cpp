#include "HarmonyRendererClasses.hpp"

#include "HarmonyPlatform.hpp"
#include "HarmonyRuntimeHost.hpp"

#include <arkui/native_interface.h>
#include <arkui/native_interface_focus.h>
#include <arkui/native_node.h>
#include <arkui/native_type.h>
#include <hilog/log.h>

#include <NitroModules/GlobalErrorHandler.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace margelo::nitro::renderer::harmony {

namespace {

ArkUI_NativeNodeAPI_1* nativeApi() {
  return ::margelo::nitro::harmony_runtime::nodeApi();
}

// ---------------------------------------------------------------------------
// Animation capture
// ---------------------------------------------------------------------------

struct AnimSnapshot {
  double opacity = 1.0;
  Point3D translation{0, 0, 0};
  Point3D scale{1, 1, 1};
  double rotation = 0.0;
  Frame frame{0, 0, 0, 0};
  std::optional<double> backgroundColor;
  std::optional<double> borderColor;
  std::optional<double> borderWidth;
  double cornerRadius = 0.0;
};

AnimSnapshot snapshotView(ViewState& state) {
  AnimSnapshot snapshot;
  snapshot.opacity = state.opacity;
  snapshot.translation = state.translation;
  snapshot.scale = state.scale;
  snapshot.rotation = state.rotation;
  snapshot.frame = state.layoutFrame;
  snapshot.backgroundColor = state.backgroundColor;
  snapshot.borderColor = state.borderColor;
  snapshot.borderWidth = state.borderWidth;
  snapshot.cornerRadius = state.cornerRadius;
  return snapshot;
}

double lerp(double from, double to, double t) {
  return from + (to - from) * t;
}

std::optional<double> lerpColor(const std::optional<double>& from, const std::optional<double>& to, double t) {
  if (!from.has_value() && !to.has_value()) return std::nullopt;
  if (!from.has_value()) return to;
  if (!to.has_value()) return from;
  auto channels = [](double color) {
    uint64_t value = static_cast<uint64_t>(std::max(0.0, std::min(4294967295.0, color)));
    return std::array<double, 4>{
        static_cast<double>((value >> 24) & 0xff),
        static_cast<double>((value >> 16) & 0xff),
        static_cast<double>((value >> 8) & 0xff),
        static_cast<double>(value & 0xff)};
  };
  auto a = channels(*from);
  auto b = channels(*to);
  uint64_t result = 0;
  for (int i = 0; i < 4; ++i) {
    result = (result << 8) | static_cast<uint64_t>(std::clamp(std::lround(lerp(a[i], b[i], t)), 0L, 255L));
  }
  return static_cast<double>(result);
}

std::optional<double> lerpOptional(const std::optional<double>& from, const std::optional<double>& to, double t) {
  if (!from.has_value() && !to.has_value()) return std::nullopt;
  if (!from.has_value()) return to;
  if (!to.has_value()) return from;
  return lerp(*from, *to, t);
}

void applySnapshot(ViewState& state, const AnimSnapshot& from, const AnimSnapshot& to, double t) {
  state.opacity = lerp(from.opacity, to.opacity, t);
  state.translation = Point3D{lerp(from.translation.x, to.translation.x, t),
                              lerp(from.translation.y, to.translation.y, t),
                              lerp(from.translation.z, to.translation.z, t)};
  state.scale = Point3D{lerp(from.scale.x, to.scale.x, t),
                        lerp(from.scale.y, to.scale.y, t),
                        lerp(from.scale.z, to.scale.z, t)};
  state.rotation = lerp(from.rotation, to.rotation, t);
  state.backgroundColor = lerpColor(from.backgroundColor, to.backgroundColor, t);
  state.borderColor = lerpColor(from.borderColor, to.borderColor, t);
  state.borderWidth = lerpOptional(from.borderWidth, to.borderWidth, t);
  state.cornerRadius = lerp(from.cornerRadius, to.cornerRadius, t);
  const Frame& a = from.frame;
  const Frame& b = to.frame;
  if (a.x != b.x || a.y != b.y || a.width != b.width || a.height != b.height) {
    state.applyFrame(Frame{lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.width, b.width, t), lerp(a.height, b.height, t)});
  }
  state.applyStyle();
  state.applyTransform();
}

struct CaptureEntry {
  ViewState* state = nullptr;
  std::weak_ptr<ViewState> weakState;
  AnimSnapshot start;
};

struct CaptureState {
  bool active = false;
  std::vector<CaptureEntry> entries;
};

CaptureState& captureState() {
  static CaptureState state;
  return state;
}

double easeCurve(AnimationCurve curve, double t) {
  t = std::clamp(t, 0.0, 1.0);
  switch (curve) {
    case AnimationCurve::EASEIN:
      return t * t * t;
    case AnimationCurve::EASEOUT: {
      double inv = 1.0 - t;
      return 1.0 - inv * inv * inv;
    }
    case AnimationCurve::EASEINOUT: {
      if (t < 0.5) return 4.0 * t * t * t;
      double inv = -2.0 * t + 2.0;
      return 1.0 - inv * inv * inv / 2.0;
    }
    case AnimationCurve::LINEAR:
    default:
      return t;
  }
}

// Second-order underdamped step response. The duration covers the settle
// window, so omega is fixed and dampingRatio controls the overshoot.
double springCurve(double t, double dampingRatio) {
  t = std::clamp(t, 0.0, 1.0);
  if (t >= 1.0) return 1.0;
  if (t <= 0.0) return 0.0;
  double zeta = std::clamp(dampingRatio, 0.0, 20.0);
  if (zeta <= 0.0) zeta = 0.0001;
  const double omega = 10.0;
  if (zeta < 0.999) {
    double wd = omega * std::sqrt(1.0 - zeta * zeta);
    return 1.0 - std::exp(-zeta * omega * t) *
                     (std::cos(wd * t) + (zeta * omega / wd) * std::sin(wd * t));
  }
  if (zeta > 1.001) {
    double wd = omega * std::sqrt(zeta * zeta - 1.0);
    return 1.0 - std::exp(-zeta * omega * t) *
                     (std::cosh(wd * t) + (zeta * omega / wd) * std::sinh(wd * t));
  }
  return 1.0 - std::exp(-omega * t) * (1.0 + omega * t);
}

} // namespace

void animateViewRecord(ViewState& state) {
  auto& capture = captureState();
  if (!capture.active) return;
  for (const auto& entry : capture.entries) {
    if (entry.state == &state) return;
  }
  std::weak_ptr<ViewState> weak = state.owner != nullptr ? state.owner->viewState() : std::weak_ptr<ViewState>{};
  capture.entries.push_back(CaptureEntry{&state, std::move(weak), snapshotView(state)});
}

void finishAnimationCapture() {
  auto& capture = captureState();
  capture.active = false;
  capture.entries.clear();
}

// ---------------------------------------------------------------------------
// Animator
// ---------------------------------------------------------------------------

struct HybridAnimator::Run {
  struct Pair {
    std::weak_ptr<ViewState> state;
    AnimSnapshot start;
    AnimSnapshot end;
    uint64_t generation = 0;
  };
  std::vector<Pair> pairs;
  double duration = 0.3;
  AnimationCurve curve = AnimationCurve::LINEAR;
  std::optional<double> damping;
  Callback<void()> changes;
  double startTime = 0;
  double progress = 0;
  bool active = false;
  bool paused = false;
  bool stopped = false;
  uint64_t frameId = 0;
  uint64_t timerId = 0;
};

namespace {

void scheduleRunFrame(const std::shared_ptr<HybridAnimator::Run>& run);

void tickRun(const std::shared_ptr<HybridAnimator::Run>& run) {
  if (!run || !run->active || run->paused || run->stopped) return;
  double now = ::margelo::nitro::harmony_runtime::monotonicTimeMilliseconds();
  double t = run->duration <= 0 ? 1.0 : (now - run->startTime) / (run->duration * 1000.0);
  if (t >= 1.0) {
    for (auto& pair : run->pairs) {
      if (auto state = pair.state.lock(); state && state->animationGeneration == pair.generation) {
        applySnapshot(*state, pair.start, pair.end, 1.0);
      }
    }
    run->progress = 1.0;
    run->active = false;
    run->changes = Callback<void()>{};
    return;
  }
  run->progress = t;
  double eased = run->damping.has_value() ? springCurve(t, *run->damping) : easeCurve(run->curve, t);
  bool applied = false;
  for (auto& pair : run->pairs) {
    if (auto state = pair.state.lock(); state && state->animationGeneration == pair.generation) {
      applySnapshot(*state, pair.start, pair.end, eased);
      applied = true;
    }
  }
  if (!applied) {
    run->active = false;
    run->changes = Callback<void()>{};
    return;
  }
  scheduleRunFrame(run);
}

void scheduleRunFrame(const std::shared_ptr<HybridAnimator::Run>& run) {
  if (!run || !run->active || run->paused || run->stopped) return;
  run->frameId = ::margelo::nitro::harmony_runtime::requestFrame([run](double) {
    run->frameId = 0;
    tickRun(run);
  });
}

void startRun(const std::shared_ptr<HybridAnimator::Run>& run) {
  if (!run || run->stopped) return;
  run->startTime = ::margelo::nitro::harmony_runtime::monotonicTimeMilliseconds();
  run->active = true;
  run->paused = false;
  if (run->duration <= 0) {
    tickRun(run);
  } else {
    bool active = false;
    for (auto& pair : run->pairs) {
      if (auto state = pair.state.lock(); state && state->animationGeneration == pair.generation) {
        applySnapshot(*state, pair.start, pair.end, 0.0);
        active = true;
      }
    }
    if (active) scheduleRunFrame(run);
    else {
      run->active = false;
      run->changes = Callback<void()>{};
    }
  }
}

} // namespace

HybridAnimator::HybridAnimator(double duration, AnimationCurve curve, std::optional<double> dampingRatio, const Callback<void()>& animations)
    : _duration(duration), _curve(curve), _damping(dampingRatio), _changes(animations) {}

HybridAnimator::~HybridAnimator() {
  // Frame callbacks and delay timers retain the run until it completes, so an
  // animation keeps running when JavaScript drops the Animator reference.
  _run.reset();
}

std::shared_ptr<HybridAnimatorSpec> HybridAnimator::capture(double duration, AnimationCurve curve, std::optional<double> damping, const Callback<void()>& animations) {
  return std::make_shared<HybridAnimator>(duration, curve, damping, animations);
}

void HybridAnimator::startAnimation(const std::optional<double>& afterDelay) {
  if (_run && _run->paused && !_run->stopped) {
    auto run = _run;
    run->paused = false;
    run->startTime = ::margelo::nitro::harmony_runtime::monotonicTimeMilliseconds() - run->progress * run->duration * 1000.0;
    scheduleRunFrame(run);
    return;
  }
  if (_run) {
    if (_run->frameId != 0) {
      ::margelo::nitro::harmony_runtime::cancelFrame(_run->frameId);
      _run->frameId = 0;
    }
    if (_run->timerId != 0) {
      ::margelo::nitro::harmony_runtime::cancelTimer(_run->timerId);
      _run->timerId = 0;
    }
    _run->active = false;
    _run->stopped = true;
    _run.reset();
  }
  auto& capture = captureState();
  capture.active = true;
  capture.entries.clear();
  try {
    if (_changes.isValid()) _changes.callSync();
  } catch (...) {
    finishAnimationCapture();
    throw;
  }
  capture.active = false;
  std::vector<CaptureEntry> entries = std::move(capture.entries);
  capture.entries.clear();

  auto run = std::make_shared<Run>();
  run->duration = std::max(0.0, _duration);
  run->curve = _curve;
  run->damping = _damping;
  run->changes = _changes;
  for (auto& entry : entries) {
    auto state = entry.weakState.lock();
    if (!state || entry.state == nullptr) continue;
    uint64_t generation = ++state->animationGeneration;
    run->pairs.push_back(Run::Pair{entry.weakState, entry.start, snapshotView(*entry.state), generation});
  }
  if (run->pairs.empty()) {
    run->changes = Callback<void()>{};
    return;
  }
  _run = run;
  double delay = afterDelay.value_or(0.0);
  if (delay > 0 && std::isfinite(delay)) {
    run->timerId = ::margelo::nitro::harmony_runtime::scheduleTimer(delay * 1000.0, 0.0, [run]() {
      run->timerId = 0;
      startRun(run);
    });
  } else {
    startRun(run);
  }
}

void HybridAnimator::pauseAnimation() {
  if (!_run || !_run->active) return;
  _run->paused = true;
  if (_run->frameId != 0) {
    ::margelo::nitro::harmony_runtime::cancelFrame(_run->frameId);
    _run->frameId = 0;
  }
}

void HybridAnimator::stopAnimation(const std::optional<bool>& withoutFinishing) {
  if (!_run) return;
  auto run = _run;
  if (run->frameId != 0) {
    ::margelo::nitro::harmony_runtime::cancelFrame(run->frameId);
    run->frameId = 0;
  }
  if (run->timerId != 0) {
    ::margelo::nitro::harmony_runtime::cancelTimer(run->timerId);
    run->timerId = 0;
  }
  run->active = false;
  run->stopped = true;
  if (withoutFinishing.value_or(false) == false) {
    for (auto& pair : run->pairs) {
      if (auto state = pair.state.lock(); state && state->animationGeneration == pair.generation) {
        applySnapshot(*state, pair.start, pair.end, 1.0);
      }
    }
  }
  run->changes = Callback<void()>{};
}

void HybridAnimator::prepare() {}
void HybridAnimator::apply(double) {}
void HybridAnimator::tick(double) {}

// ---------------------------------------------------------------------------
// Appearance
// ---------------------------------------------------------------------------

std::shared_ptr<HybridAppearance> HybridAppearance::constructor() {
  return std::make_shared<HybridAppearance>();
}

std::shared_ptr<HybridAppearance> HybridAppearance::sharedInstance() {
  static auto instance = std::make_shared<HybridAppearance>();
  return instance;
}

ColorSchemeName HybridAppearance::getColorScheme() {
  return _scheme;
}

ListenerSubscription HybridAppearance::addOnColorSchemeChangedListener(const Callback<void(ColorSchemeName colorScheme)>& listener) {
  auto entry = std::make_shared<Callback<void(ColorSchemeName)>>(listener);
  _listeners.push_back(entry);
  auto* list = &_listeners;
  return ListenerSubscription{Callback<void()>::make([list, entry]() {
    auto it = std::find(list->begin(), list->end(), entry);
    if (it != list->end()) list->erase(it);
  })};
}

void HybridAppearance::setColorScheme(ColorSchemeOverride colorScheme) {
  ColorSchemeName next = ColorSchemeName::LIGHT;
  switch (colorScheme) {
    case ColorSchemeOverride::DARK: next = ColorSchemeName::DARK; break;
    case ColorSchemeOverride::AUTO:
    case ColorSchemeOverride::LIGHT:
    default: next = ColorSchemeName::LIGHT; break;
  }
  if (next == _scheme) return;
  _scheme = next;
  auto listeners = _listeners;
  for (auto& entry : listeners) {
    if (entry && entry->isValid()) entry->callAndForget(_scheme);
  }
}

// ---------------------------------------------------------------------------
// Application / Fonts / Keyboard / Screen / Window
// ---------------------------------------------------------------------------

namespace {

Callback<std::shared_ptr<HybridWindowSpec>(const std::shared_ptr<HybridWindowSceneSpec>&)>& rootCallback() {
  static Callback<std::shared_ptr<HybridWindowSpec>(const std::shared_ptr<HybridWindowSceneSpec>&)> callback;
  return callback;
}

bool& rootRegistered() {
  static bool registered = false;
  return registered;
}

} // namespace

std::shared_ptr<HybridContainerViewSpec> HybridApplication::createView() {
  return std::make_shared<HybridContainerView>();
}

std::shared_ptr<HybridTextInputSpec> HybridApplication::createTextInput(bool multiline) {
  return HybridTextInput::create(multiline);
}

void HybridApplication::registerRoot(const Callback<std::shared_ptr<HybridWindowSpec>(const std::shared_ptr<HybridWindowSceneSpec>& scene)>& onSceneCreated) {
  rootCallback() = onSceneCreated;
  rootRegistered() = onSceneCreated.isValid();
}

void HybridApplication::reloadRuntime() {
  if (::margelo::nitro::harmony_runtime::requestRuntimeReload()) return;
  ::margelo::nitro::harmony_runtime::logMessage(LOG_WARN, "NitroUI/Harmony",
                                                "reloadRuntime is not supported outside dev mode by the standalone host");
}

std::shared_ptr<HybridWindow> HybridApplication::createWindow() {
  if (!rootRegistered() || !rootCallback().isValid()) {
    throw std::runtime_error("Call Application.registerRoot before creating the HarmonyOS window.");
  }
  auto scene = std::make_shared<HybridWindowScene>();
  std::shared_ptr<HybridWindowSpec> result = rootCallback().callSync(scene);
  auto window = std::dynamic_pointer_cast<HybridWindow>(result);
  if (!window) throw std::runtime_error("Application.registerRoot did not return a HarmonyOS Window.");
  return window;
}

void HybridApplication::clearRoot() {
  rootCallback() = Callback<std::shared_ptr<HybridWindowSpec>(const std::shared_ptr<HybridWindowSceneSpec>&)>{};
  rootRegistered() = false;
}

bool HybridApplication::getSupportsShadows() {
  return true;
}

namespace {

std::set<std::string>& registeredFontFamilies() {
  static std::set<std::string> families;
  return families;
}

} // namespace

void registerFontFamilyFile(const std::string& name, const std::string& path) {
  if (name.empty() || path.empty()) return;
  if (registeredFontFamilies().count(name) != 0) return;
  registeredFontFamilies().insert(name);
  ::margelo::nitro::harmony_runtime::notifyFontRegistered(name, path);
}

void ensureFontFamily(const std::string& name) {
  if (name.empty() || registeredFontFamilies().count(name) != 0) return;
  std::string directory = ::margelo::nitro::harmony_runtime::filesDirectory();
  if (directory.empty()) return;
  std::string path = directory + "/" + name + ".ttf";
  {
    std::ifstream probe(path, std::ios::binary);
    if (probe.good()) {
      probe.close();
      registerFontFamilyFile(name, path);
      return;
    }
  }
  std::string data;
  bool loaded = false;
  for (const char* extension : {".ttf", ".otf"}) {
    if (::margelo::nitro::harmony_runtime::readRawFile(std::string("nitro-assets/") + name + extension, data)) {
      loaded = true;
      break;
    }
  }
  if (!loaded || data.empty()) {
    ::margelo::nitro::harmony_runtime::logMessage(LOG_WARN, "NitroUI/Harmony", "font asset %s was not found in resources",
                                                  name.c_str());
    return;
  }
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    ::margelo::nitro::harmony_runtime::logMessage(LOG_ERROR, "NitroUI/Harmony", "could not write font asset %s", name.c_str());
    return;
  }
  out.write(data.data(), static_cast<std::streamsize>(data.size()));
  out.close();
  ::margelo::nitro::harmony_runtime::logMessage(LOG_INFO, "NitroUI/Harmony", "copied font asset %s (%zu bytes)", name.c_str(), data.size());
  registerFontFamilyFile(name, path);
}

void HybridFonts::registerFont(const std::string& name, const ArrayBuffer& data) {
  try {
    if (name.empty() || data.size() == 0) return;
    std::string directory = ::margelo::nitro::harmony_runtime::filesDirectory();
    if (directory.empty()) return;
    std::string path = directory + "/" + name + ".ttf";
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
      ::margelo::nitro::harmony_runtime::logMessage(LOG_ERROR, "NitroUI/Harmony", "could not write font asset %s", name.c_str());
      return;
    }
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
    ::margelo::nitro::harmony_runtime::logMessage(LOG_INFO, "NitroUI/Harmony", "registered font asset %s (%zu bytes)",
                                                  name.c_str(), data.size());
    registerFontFamilyFile(name, path);
  } catch (...) {
  }
}

Promise<void> HybridKeyboard::dismiss(const std::optional<KeyboardDismissOptions>&) {
  try {
    OH_ArkUI_FocusClear(::margelo::nitro::harmony_runtime::uiContext());
    return Promise<void>::resolved();
  } catch (...) {
    return Promise<void>::rejected(std::current_exception());
  }
}

Size HybridScreen::getSize() {
  auto size = ::margelo::nitro::harmony_runtime::viewportSize();
  return Size{size.width, size.height};
}

double HybridScreen::getDisplayScale() {
  return ::margelo::nitro::harmony_runtime::displayScale();
}

double HybridScreen::getBrightness() {
  return 0.5;
}

std::vector<std::shared_ptr<HybridWindowSpec>> HybridWindowScene::getWindows() {
  std::vector<std::shared_ptr<HybridWindowSpec>> result;
  result.reserve(windows.size());
  for (auto& weakWindow : windows) {
    if (auto window = weakWindow.lock()) result.push_back(std::move(window));
  }
  return result;
}

HybridWindow::HybridWindow(const std::shared_ptr<HybridWindowSceneSpec>& scene, const std::shared_ptr<HybridViewControllerSpec>& controller) {
  _scene = std::dynamic_pointer_cast<HybridWindowScene>(scene);
  _controller = std::dynamic_pointer_cast<HybridViewController>(controller);
  if (!_scene) throw std::runtime_error("Expected a HarmonyOS WindowScene.");
  if (!_controller) throw std::runtime_error("Expected a HarmonyOS ViewController.");
  _screen = std::make_shared<HybridScreen>();
}

// Nitro's HybridObject is only usable through shared pointers after construction.
// Register the real instance with the scene inside constructor().
std::shared_ptr<HybridWindow> HybridWindow::constructor(const std::shared_ptr<HybridWindowSceneSpec>& scene, const std::shared_ptr<HybridViewControllerSpec>& controller) {
  auto concreteScene = std::dynamic_pointer_cast<HybridWindowScene>(scene);
  auto concreteController = std::dynamic_pointer_cast<HybridViewController>(controller);
  if (!concreteScene) throw std::runtime_error("Expected a HarmonyOS WindowScene.");
  if (!concreteController) throw std::runtime_error("Expected a HarmonyOS ViewController.");
  auto window = std::make_shared<HybridWindow>(scene, controller);
  concreteScene->windows.push_back(window);
  return window;
}

std::shared_ptr<HybridScreenSpec> HybridWindow::getScreen() {
  return _screen;
}

void HybridWindow::makeKeyAndVisible() {
  if (_controller) _controller->makeRootVisible();
}

HybridWindow::~HybridWindow() {
  unmountRoot();
}

void HybridWindow::unmountRoot() {
  if (_controller) {
    auto controller = std::move(_controller);
    controller->unmountRoot();
  }
}

void HybridWindow::showSplashScreen(const std::string&) {}
void HybridWindow::hideSplashScreen() {}

// ---------------------------------------------------------------------------
// ViewController
// ---------------------------------------------------------------------------

HybridViewController::HybridViewController() {
  _rootView = std::make_shared<HybridView>(ARKUI_NODE_STACK);
  auto viewport = ::margelo::nitro::harmony_runtime::viewportSize();
  _rootView->viewState()->applyFrame(Frame{0, 0, viewport.width, viewport.height});
}

HybridViewController::~HybridViewController() = default;

std::shared_ptr<HybridViewController> HybridViewController::constructor() {
  return std::make_shared<HybridViewController>();
}

std::shared_ptr<HybridViewSpec> HybridViewController::getView() {
  return _rootView;
}

double HybridViewController::getKeyboardInset() {
  return _keyboardInset;
}

void HybridViewController::adoptRootView(const std::shared_ptr<HybridView>& view) {
  if (!view) throw std::runtime_error("Cannot adopt a null root view.");
  _rootView = view;
}

std::shared_ptr<ViewState> HybridViewController::rootState() const {
  return _rootView ? _rootView->viewState() : nullptr;
}

EdgeInsets HybridViewController::rootInsets() const {
  if (_rootView) return _rootView->getSafeAreaInsets();
  return EdgeInsets{::margelo::nitro::harmony_runtime::safeAreaTop(),
                    ::margelo::nitro::harmony_runtime::safeAreaRight(),
                    ::margelo::nitro::harmony_runtime::safeAreaBottom(),
                    ::margelo::nitro::harmony_runtime::safeAreaLeft()};
}

ListenerSubscription HybridViewController::addOnKeyboardInsetChangedListener(const Callback<void(double inset)>& listener) {
  auto entry = std::make_shared<Callback<void(double)>>(listener);
  _keyboardListeners.push_back(entry);
  auto* list = &_keyboardListeners;
  return ListenerSubscription{Callback<void()>::make([list, entry]() {
    auto it = std::find(list->begin(), list->end(), entry);
    if (it != list->end()) list->erase(it);
  })};
}

ListenerSubscription HybridViewController::addOnSafeAreaInsetsChangedListener(const Callback<void(const EdgeInsets& insets)>& listener) {
  auto entry = std::make_shared<Callback<void(const EdgeInsets&)>>(listener);
  _insetListeners.push_back(entry);
  auto* list = &_insetListeners;
  return ListenerSubscription{Callback<void()>::make([list, entry]() {
    auto it = std::find(list->begin(), list->end(), entry);
    if (it != list->end()) list->erase(it);
  })};
}

ListenerSubscription HybridViewController::addOnSizeChangedListener(const Callback<void(const Size& size)>& listener) {
  auto entry = std::make_shared<Callback<void(const Size&)>>(listener);
  _sizeListeners.push_back(entry);
  auto* list = &_sizeListeners;
  return ListenerSubscription{Callback<void()>::make([list, entry]() {
    auto it = std::find(list->begin(), list->end(), entry);
    if (it != list->end()) list->erase(it);
  })};
}

void HybridViewController::present(const std::shared_ptr<HybridViewControllerSpec>& other, bool, const Callback<void()>& completion) {
  auto otherController = std::dynamic_pointer_cast<HybridViewController>(other);
  if (!otherController) throw std::runtime_error("Expected a HarmonyOS ViewController.");
  if (presentedController || otherController->presenterController.lock()) {
    throw std::runtime_error("The controller already has a presentation.");
  }
  presentedController = otherController;
  otherController->presenterController = std::dynamic_pointer_cast<HybridViewController>(shared());
  auto parentState = rootState();
  auto childState = otherController->rootState();
  if (parentState && childState && parentState->node && childState->node) {
    auto* api = nativeApi();
    if (api->getParent(childState->node) != parentState->node) {
      api->addChild(parentState->node, childState->node);
    }
    auto viewport = ::margelo::nitro::harmony_runtime::viewportSize();
    otherController->_rootView->setFrame(Frame{0, 0, viewport.width, viewport.height});
    otherController->emitSizeChanged(Size{viewport.width, viewport.height});
  }
  if (completion.isValid()) completion.callAndForget();
}

void HybridViewController::dismiss(bool, const Callback<void()>& completion) {
  auto presenter = presenterController.lock();
  if (!presenter) {
    if (auto presented = presentedController) {
      presented->dismiss(false, completion);
    } else if (completion.isValid()) {
      completion.callAndForget();
    }
    return;
  }
  auto childState = rootState();
  auto parentState = presenter->rootState();
  if (childState && parentState && childState->node && parentState->node) {
    auto* api = nativeApi();
    if (api->getParent(childState->node) == parentState->node) {
      api->removeChild(parentState->node, childState->node);
    }
  }
  presenter->presentedController.reset();
  presenterController.reset();
  if (completion.isValid()) completion.callAndForget();
}

ListenerSubscription HybridViewController::addOnKeyPressedListener(const std::string&, const std::vector<ModifierKey>&, const Callback<void()>& onPress) {
  auto entry = std::make_shared<Callback<void()>>(onPress);
  _keyListeners.push_back(entry);
  auto* list = &_keyListeners;
  return ListenerSubscription{Callback<void()>::make([list, entry]() {
    auto it = std::find(list->begin(), list->end(), entry);
    if (it != list->end()) list->erase(it);
  })};
}

void HybridViewController::makeRootVisible() {
  if (!_rootView) return;
  _visible = true;
  auto state = _rootView->viewState();
  auto* content = ::margelo::nitro::harmony_runtime::rootContent();
  if (content != nullptr && state && state->node != nullptr && !state->attachedToContent) {
    // Keep the app root as the base layer of the NodeContent. Dev mode adds its
    // overlay root before the window exists; appending the window afterwards would
    // draw it over the launcher, loading cover, toast, errors and menu.
    if (OH_ArkUI_NodeContent_InsertNode(content, state->node, 0) == 0 ||
        OH_ArkUI_NodeContent_AddNode(content, state->node) == 0) {
      state->attachedToContent = true;
    }
  }
  auto viewport = ::margelo::nitro::harmony_runtime::viewportSize();
  auto frame = _rootView->getFrame();
  if (frame.width <= 0 || frame.height <= 0) {
    _rootView->setFrame(Frame{0, 0, viewport.width, viewport.height});
  }
  emitSizeChanged(Size{viewport.width, viewport.height});
  emitSafeAreaInsets(rootInsets());
}

void HybridViewController::unmountRoot() {
  _visible = false;
  presentedController.reset();
  if (!_rootView) return;
  auto state = _rootView->viewState();
  if (state && state->node != nullptr && state->attachedToContent) {
    if (auto* content = ::margelo::nitro::harmony_runtime::rootContent()) {
      OH_ArkUI_NodeContent_RemoveNode(content, state->node);
    }
    state->attachedToContent = false;
  }
  _rootView.reset();
}

void HybridViewController::emitSizeChanged(const Size& size) {
  auto listeners = _sizeListeners;
  for (auto& listener : listeners) {
    if (listener && listener->isValid()) {
      try {
        listener->callAndForget(size);
      } catch (const std::exception& e) {
        ::margelo::nitro::harmony_runtime::logMessage(LOG_ERROR, "NitroUI/Harmony", "size listener threw: %s", e.what());
      }
    }
  }
}

void HybridViewController::emitSafeAreaInsets(const EdgeInsets& insets) {
  auto listeners = _insetListeners;
  for (auto& listener : listeners) {
    if (listener && listener->isValid()) listener->callAndForget(insets);
  }
}

void HybridViewController::emitKeyboardInset(double inset) {
  _keyboardInset = inset;
  auto listeners = _keyboardListeners;
  for (auto& listener : listeners) {
    if (listener && listener->isValid()) listener->callAndForget(inset);
  }
}

// ---------------------------------------------------------------------------
// Event loop / runtime helpers
// ---------------------------------------------------------------------------

void initializeRendererEventLoop() {
  installRendererEventReceiver();
  ::margelo::nitro::harmony_runtime::postToMainThread([] {});
}

} // namespace margelo::nitro::renderer::harmony
