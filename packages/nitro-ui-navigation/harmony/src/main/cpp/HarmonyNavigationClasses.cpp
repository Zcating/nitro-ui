#include "HarmonyNavigationClasses.hpp"

#include "HarmonyPlatform.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include <hilog/log.h>

namespace margelo::nitro::navigation::harmony {

namespace renderer = ::margelo::nitro::renderer::harmony;

namespace {

std::shared_ptr<HybridNavigationScreen> requireScreen(const std::shared_ptr<renderer::HybridViewSpec>& child,
                                                      const char* ownerName) {
  auto screen = std::dynamic_pointer_cast<HybridNavigationScreen>(child);
  if (!screen) {
    throw std::runtime_error(std::string(ownerName) + " only accepts NavigationScreen children.");
  }
  return screen;
}

std::shared_ptr<renderer::HybridViewController> requireController(
    const std::shared_ptr<renderer::HybridViewControllerSpec>& parent,
    const std::weak_ptr<renderer::HybridViewController>& current) {
  auto controller = std::dynamic_pointer_cast<renderer::HybridViewController>(parent);
  if (!controller) {
    throw std::runtime_error("Expected a Harmony ViewController.");
  }
  auto existing = current.lock();
  if (existing == controller) {
    return nullptr;
  }
  if (existing) {
    throw std::runtime_error("Navigation is already attached to another controller.");
  }
  return controller;
}

struct BackEntry {
  std::weak_ptr<HybridNavigationStack> stack;
  std::weak_ptr<HybridNavigationSplit> split;
};

std::vector<BackEntry>& backEntries() {
  static auto* entries = new std::vector<BackEntry>();
  return *entries;
}

std::vector<std::weak_ptr<HybridNavigationTabs>>& tabTargets() {
  static auto* tabs = new std::vector<std::weak_ptr<HybridNavigationTabs>>();
  return *tabs;
}

bool isHiddenInTree(const std::shared_ptr<renderer::HybridView>& view) {
  if (!view) return true;
  auto state = view->viewState();
  while (state) {
    if (state->hidden) return true;
    auto parent = state->parent.lock();
    state = parent ? parent->viewState() : nullptr;
  }
  return false;
}

void rememberStack(const std::shared_ptr<HybridNavigationStack>& stack) {
  if (!stack) return;
  auto& entries = backEntries();
  for (auto& entry : entries) {
    if (entry.stack.lock() == stack) return;
  }
  BackEntry entry;
  entry.stack = stack;
  entries.push_back(std::move(entry));
}

void rememberSplit(const std::shared_ptr<HybridNavigationSplit>& split) {
  if (!split) return;
  auto& entries = backEntries();
  for (auto& entry : entries) {
    if (entry.split.lock() == split) return;
  }
  BackEntry entry;
  entry.split = split;
  entries.push_back(std::move(entry));
}

void rememberTabs(const std::shared_ptr<HybridNavigationTabs>& tabs) {
  if (!tabs) return;
  auto& list = tabTargets();
  for (auto& entry : list) {
    if (entry.lock() == tabs) return;
  }
  list.push_back(tabs);
}

bool routeBackPress() {
  auto entries = backEntries();
  for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
    if (auto stack = it->stack.lock()) {
      if (stack->handleBackPress()) return true;
    } else if (auto split = it->split.lock()) {
      if (split->handleBackPress()) return true;
    }
  }
  return false;
}

bool callBackHandler(const std::optional<Callback<void()>>& handler) {
  if (!handler.has_value() || !handler->isValid()) return false;
  try {
    handler->callSync();
  } catch (...) {
    ::margelo::nitro::harmony_runtime::logMessage(LOG_ERROR, "NitroUI/Harmony",
                                                  "onAndroidBackPress handler threw");
  }
  return true;
}

} // namespace

// ---------------------------------------------------------------------------
// HybridNavigationScreen
// ---------------------------------------------------------------------------

HybridNavigationScreen::HybridNavigationScreen()
    : renderer::HybridView(ARKUI_NODE_STACK),
      controller(std::make_shared<renderer::HybridViewController>()) {}

std::shared_ptr<HybridNavigationScreen> HybridNavigationScreen::constructor() {
  auto screen = std::make_shared<HybridNavigationScreen>();
  auto view = std::dynamic_pointer_cast<renderer::HybridView>(screen->shared());
  if (!view) {
    throw std::runtime_error("NavigationScreen is not a Harmony view.");
  }
  auto viewport = ::margelo::nitro::harmony_runtime::viewportSize();
  screen->layoutIn(renderer::Frame{0, 0, viewport.width, viewport.height});
  screen->controller->adoptRootView(view);
  return screen;
}

std::shared_ptr<renderer::HybridViewControllerSpec> HybridNavigationScreen::getViewController() {
  // JavaScript creates the screen through the generated constructor, which bypasses
  // this class's `constructor()`. Adopt the screen view once it is owned by a
  // shared_ptr so the controller's view reports this screen's frame and insets.
  if (controller) {
    auto self = std::dynamic_pointer_cast<renderer::HybridView>(shared());
    if (self && controller->rootView() != self) {
      controller->adoptRootView(self);
    }
  }
  return controller;
}

bool HybridNavigationScreen::getHeaderShown() {
  return _headerShown;
}

void HybridNavigationScreen::setHeaderShown(bool headerShown) {
  if (_headerShown == headerShown) return;
  _headerShown = headerShown;
  if (onOptionsChanged) onOptionsChanged();
}

ScreenPresentation HybridNavigationScreen::getPresentation() {
  return _presentation;
}

void HybridNavigationScreen::setPresentation(ScreenPresentation presentation) {
  if (_presentation == presentation) return;
  _presentation = presentation;
  if (onOptionsChanged) onOptionsChanged();
}

std::optional<Callback<void()>> HybridNavigationScreen::getOnAndroidBackPress() {
  return _onAndroidBackPress;
}

void HybridNavigationScreen::setOnAndroidBackPress(const std::optional<Callback<void()>>& onAndroidBackPress) {
  _onAndroidBackPress = onAndroidBackPress;
}

std::optional<Callback<AndroidBackTransitionFrame(const AndroidBackTransitionInput&)>> HybridNavigationScreen::getAndroidBackTransition() {
  return _androidBackTransition;
}

void HybridNavigationScreen::setAndroidBackTransition(
    const std::optional<Callback<AndroidBackTransitionFrame(const AndroidBackTransitionInput&)>>& androidBackTransition) {
  _androidBackTransition = androidBackTransition;
}

std::optional<std::string> HybridNavigationScreen::getTitle() {
  return _title;
}

void HybridNavigationScreen::setTitle(const std::optional<std::string>& title) {
  _title = title;
  if (onOptionsChanged) onOptionsChanged();
}

std::optional<double> HybridNavigationScreen::getHeaderTintColor() {
  return _headerTintColor;
}

void HybridNavigationScreen::setHeaderTintColor(const std::optional<double>& headerTintColor) {
  if (headerTintColor.has_value()) {
    (void)renderer::detail::colorToArgb(*headerTintColor);
  }
  _headerTintColor = headerTintColor;
  if (onOptionsChanged) onOptionsChanged();
}

std::optional<std::string> HybridNavigationScreen::getSharedElementId() {
  return _sharedElementId;
}

void HybridNavigationScreen::setSharedElementId(const std::optional<std::string>& sharedElementId) {
  _sharedElementId = sharedElementId;
  if (onOptionsChanged) onOptionsChanged();
}

std::optional<std::variant<std::shared_ptr<renderer::HybridImageSpec>, std::shared_ptr<renderer::HybridImageLoaderSpec>>>
HybridNavigationScreen::getTabBarImage() {
  return _tabBarImage;
}

void HybridNavigationScreen::setTabBarImage(
    const std::optional<std::variant<std::shared_ptr<renderer::HybridImageSpec>, std::shared_ptr<renderer::HybridImageLoaderSpec>>>& tabBarImage) {
  _tabBarImage = tabBarImage;
  if (onOptionsChanged) onOptionsChanged();
}

std::optional<std::string> HybridNavigationScreen::getTabBarSFSymbol() {
  return _tabBarSFSymbol;
}

void HybridNavigationScreen::setTabBarSFSymbol(const std::optional<std::string>& tabBarSFSymbol) {
  if (tabBarSFSymbol.has_value() && !tabBarSFSymbol->empty()) {
    throw std::runtime_error("SF Symbols are only available on iOS. Use Platform.select to pass an image with the harmony platform.");
  }
  _tabBarSFSymbol = std::nullopt;
}

std::optional<std::string> HybridNavigationScreen::getTabBarBadge() {
  return _tabBarBadge;
}

void HybridNavigationScreen::setTabBarBadge(const std::optional<std::string>& tabBarBadge) {
  _tabBarBadge = tabBarBadge;
  if (onOptionsChanged) onOptionsChanged();
}

std::optional<std::vector<double>> HybridNavigationScreen::getSheetAllowedDetents() {
  return _sheetAllowedDetents;
}

void HybridNavigationScreen::setSheetAllowedDetents(const std::optional<std::vector<double>>& sheetAllowedDetents) {
  if (sheetAllowedDetents.has_value()) {
    const auto& detents = *sheetAllowedDetents;
    if (detents.size() > 3) {
      throw std::runtime_error("Sheets can rest at 3 heights at most.");
    }
    for (size_t i = 0; i < detents.size(); ++i) {
      const double detent = detents[i];
      if (!std::isfinite(detent) || detent <= 0 || detent > 1) {
        throw std::runtime_error("sheetAllowedDetents heights must be above 0 and at most 1.");
      }
      if (i > 0 && detent < detents[i - 1]) {
        throw std::runtime_error("sheetAllowedDetents must go from lowest to highest.");
      }
    }
  }
  _sheetAllowedDetents = sheetAllowedDetents;
  if (onOptionsChanged) onOptionsChanged();
}

std::optional<double> HybridNavigationScreen::getSheetInitialDetentIndex() {
  return _sheetInitialDetentIndex;
}

void HybridNavigationScreen::setSheetInitialDetentIndex(const std::optional<double>& sheetInitialDetentIndex) {
  _sheetInitialDetentIndex = sheetInitialDetentIndex;
  if (onOptionsChanged) onOptionsChanged();
}

std::optional<bool> HybridNavigationScreen::getSheetGrabberVisible() {
  return _sheetGrabberVisible;
}

void HybridNavigationScreen::setSheetGrabberVisible(const std::optional<bool>& sheetGrabberVisible) {
  _sheetGrabberVisible = sheetGrabberVisible;
  if (onOptionsChanged) onOptionsChanged();
}

std::optional<double> HybridNavigationScreen::getSheetCornerRadius() {
  return _sheetCornerRadius;
}

void HybridNavigationScreen::setSheetCornerRadius(const std::optional<double>& sheetCornerRadius) {
  if (sheetCornerRadius.has_value() && (!std::isfinite(*sheetCornerRadius) || *sheetCornerRadius < 0)) {
    throw std::runtime_error("sheetCornerRadius must be finite and non-negative.");
  }
  _sheetCornerRadius = sheetCornerRadius;
  if (onOptionsChanged) onOptionsChanged();
}

void HybridNavigationScreen::setFrame(const renderer::Frame&) {
  // A stack, tab bar or split owns this screen's native placement. The Yoga frame only describes the
  // size reported by the controller, so the native frame set by layoutIn stays in place.
}

void HybridNavigationScreen::layoutIn(const renderer::Frame& frame) {
  if (!viewState()) return;
  viewState()->applyFrame(frame);
  emitSizeChangedIfNeeded();
  if (controller) {
    controller->emitSafeAreaInsets(getSafeAreaInsets());
  }
}

void HybridNavigationScreen::emitSizeChangedIfNeeded() {
  if (!viewState()) return;
  const renderer::Frame frame = viewState()->layoutFrame;
  if (frame.width != _lastWidth || frame.height != _lastHeight) {
    _lastWidth = frame.width;
    _lastHeight = frame.height;
    if (controller) {
      controller->emitSizeChanged(renderer::Size{frame.width, frame.height});
    }
  }
}

// ---------------------------------------------------------------------------
// HybridNavigationSharedElement
// ---------------------------------------------------------------------------

HybridNavigationSharedElement::HybridNavigationSharedElement()
    : renderer::HybridView(ARKUI_NODE_STACK) {}

std::shared_ptr<HybridNavigationSharedElement> HybridNavigationSharedElement::constructor() {
  return std::make_shared<HybridNavigationSharedElement>();
}

std::optional<std::string> HybridNavigationSharedElement::getSharedElementId() {
  return _sharedElementId;
}

void HybridNavigationSharedElement::setSharedElementId(const std::optional<std::string>& sharedElementId) {
  _sharedElementId = sharedElementId;
}

// ---------------------------------------------------------------------------
// HybridNavigationStack
// ---------------------------------------------------------------------------

HybridNavigationStack::HybridNavigationStack()
    : renderer::HybridView(ARKUI_NODE_STACK) {}

std::shared_ptr<HybridNavigationStack> HybridNavigationStack::constructor() {
  return std::make_shared<HybridNavigationStack>();
}

void HybridNavigationStack::ensureChrome() {
  if (_chromeReady) return;
  auto self = std::dynamic_pointer_cast<renderer::HybridView>(shared());
  if (!self) return;
  _header.attach(self, 10);
  for (auto& slot : _modals) {
    if (slot.chrome && slot.chrome->created) {
      chrome::addChild(self, slot.chrome->dim);
      chrome::addChild(self, slot.chrome->sheet);
      chrome::addChild(self, slot.chrome->grabber);
      chrome::addChild(self, slot.chrome->title);
    }
  }
  _chromeReady = true;
}

void HybridNavigationStack::setScreenCallbacks(const std::shared_ptr<HybridNavigationScreen>& screen) {
  if (!screen) return;
  std::weak_ptr<HybridNavigationStack> weak = std::dynamic_pointer_cast<HybridNavigationStack>(shared());
  screen->onOptionsChanged = [weak]() {
    if (auto self = weak.lock()) self->updateScreens();
  };
}

void HybridNavigationStack::appendChild(const std::shared_ptr<renderer::HybridViewSpec>& child) {
  auto screen = requireScreen(child, "NavigationStack");
  renderer::HybridView::appendChild(child);
  _screens.erase(std::remove(_screens.begin(), _screens.end(), screen), _screens.end());
  _screens.push_back(screen);
  setScreenCallbacks(screen);
  updateScreens();
}

void HybridNavigationStack::insertBefore(const std::shared_ptr<renderer::HybridViewSpec>& child,
                                         const std::shared_ptr<renderer::HybridViewSpec>& beforeChild) {
  if (child == beforeChild) return;
  auto screen = requireScreen(child, "NavigationStack");
  auto before = std::dynamic_pointer_cast<HybridNavigationScreen>(beforeChild);
  if (!before || std::find(_screens.begin(), _screens.end(), before) == _screens.end()) {
    throw std::runtime_error("beforeChild does not belong to this stack.");
  }
  renderer::HybridView::insertBefore(child, beforeChild);
  _screens.erase(std::remove(_screens.begin(), _screens.end(), screen), _screens.end());
  auto position = std::find(_screens.begin(), _screens.end(), before);
  if (position == _screens.end()) {
    throw std::runtime_error("beforeChild does not belong to this stack.");
  }
  _screens.insert(position, screen);
  setScreenCallbacks(screen);
  updateScreens();
}

void HybridNavigationStack::removeChild(const std::shared_ptr<renderer::HybridViewSpec>& child) {
  auto screen = requireScreen(child, "NavigationStack");
  renderer::HybridView::removeChild(child);
  screen->onOptionsChanged = nullptr;
  screen->setHidden(false);
  renderer::detail::setInt(screen->viewState()->node, NODE_Z_INDEX, 0);
  auto position = std::find(_screens.begin(), _screens.end(), screen);
  if (position != _screens.end()) {
    _screens.erase(position);
    updateScreens();
  }
}

void HybridNavigationStack::attachTo(const std::shared_ptr<renderer::HybridViewControllerSpec>& parent) {
  auto controller = requireController(parent, _parent);
  if (controller) _parent = controller;
  if (auto self = std::dynamic_pointer_cast<HybridNavigationStack>(shared())) rememberStack(self);
  if (!controller) return;
  ensureChrome();
}

void HybridNavigationStack::removeFromParent() {
  _parent.reset();
}

renderer::ListenerSubscription HybridNavigationStack::addOnPopListener(const Callback<void(double count)>& listener) {
  return _popListeners->add(listener);
}

bool HybridNavigationStack::handleBackPress() {
  if (_parent.expired() || _screens.empty()) return false;
  auto self = std::dynamic_pointer_cast<renderer::HybridView>(shared());
  if (isHiddenInTree(self)) return false;
  auto& top = _screens.back();
  if (callBackHandler(top->getOnAndroidBackPress())) return true;
  if (_screens.size() > 1) {
    emitPop(1.0);
    return true;
  }
  return false;
}

void HybridNavigationStack::setFrame(const renderer::Frame& frame) {
  renderer::HybridView::setFrame(frame);
  ensureChrome();
  updateScreens();
}

void HybridNavigationStack::emitPop(double count) {
  _popListeners->emit(count);
}

void HybridNavigationStack::updateScreens() {
  if (!_chromeReady) ensureChrome();
  if (!_chromeReady) return;

  const renderer::Frame bounds = getFrame();
  const double width = std::max(0.0, bounds.width);
  const double height = std::max(0.0, bounds.height);
  if (width <= 0 || height <= 0) {
    for (auto& screen : _screens) screen->setHidden(true);
    _header.hide();
    return;
  }

  const renderer::EdgeInsets insets = getSafeAreaInsets();
  const double topInset = std::max(0.0, insets.top);

  std::vector<std::shared_ptr<HybridNavigationScreen>> cards;
  std::vector<std::shared_ptr<HybridNavigationScreen>> modals;
  for (size_t i = 0; i < _screens.size(); ++i) {
    auto& screen = _screens[i];
    if (i == 0 || screen->getPresentation() == ScreenPresentation::CARD) {
      cards.push_back(screen);
    } else {
      modals.push_back(screen);
    }
  }

  const auto topCard = cards.empty() ? std::shared_ptr<HybridNavigationScreen>() : cards.back();
  const auto topModal = modals.empty() ? std::shared_ptr<HybridNavigationScreen>() : modals.back();
  for (auto& screen : _screens) {
    // Keep the visible screens shown; toggling visibility drops focus and the keyboard.
    screen->setHidden(screen != topCard && screen != topModal);
    if (screen->viewState()) {
      renderer::detail::setInt(screen->viewState()->node, NODE_Z_INDEX, 0);
    }
  }

  if (!cards.empty()) {
    auto top = cards.back();
    top->setHidden(false);
    const bool headerShown = top->getHeaderShown();
    const double headerHeight = headerShown ? topInset + chrome::kHeaderBarHeight : 0.0;
    const renderer::Frame contentRect{0, headerHeight, width, std::max(0.0, height - headerHeight)};
    top->layoutIn(contentRect);
    std::weak_ptr<HybridNavigationStack> weak = std::dynamic_pointer_cast<HybridNavigationStack>(shared());
    _header.layout(0, 0, width, topInset, chrome::kHeaderBarHeight, headerShown, cards.size() > 1,
                   top->getTitle(), top->getHeaderTintColor(),
                   [weak]() {
                     if (auto self = weak.lock()) self->emitPop(1.0);
                   },
                   true, true);
  } else {
    _header.hide();
  }

  updateModals();
}

void HybridNavigationStack::updateModals() {
  auto self = std::dynamic_pointer_cast<renderer::HybridView>(shared());
  if (!self) return;
  const renderer::Frame bounds = getFrame();
  const double width = std::max(0.0, bounds.width);
  const double height = std::max(0.0, bounds.height);
  const renderer::EdgeInsets insets = getSafeAreaInsets();
  const double topInset = std::max(0.0, insets.top);

  std::vector<std::shared_ptr<HybridNavigationScreen>> modals;
  for (size_t i = 0; i < _screens.size(); ++i) {
    if (i > 0 && _screens[i]->getPresentation() != ScreenPresentation::CARD) {
      modals.push_back(_screens[i]);
    }
  }

  std::weak_ptr<HybridNavigationStack> weak = std::dynamic_pointer_cast<HybridNavigationStack>(shared());
  while (_modals.size() > modals.size()) {
    _modals.pop_back();
  }
  while (_modals.size() < modals.size()) {
    ModalChrome slot;
    slot.chrome = std::make_shared<chrome::ModalChrome>();
    auto mc = slot.chrome;
    mc->dim = chrome::makeBlock(chrome::kSheetDimColor);
    mc->sheet = chrome::makeBlock(0xffffffff, 16.0);
    mc->grabber = chrome::makeBlock(0x99000000, 2.5);
    mc->title = chrome::makeLabel();
    mc->title->setFontSize(17);
    mc->title->setFontWeight(renderer::FontWeight::SEMIBOLD);
    mc->title->setColor(chrome::kDefaultTitleColor);
    mc->dim->setOnClick([weak]() {
      if (auto stack = weak.lock()) stack->emitPop(1.0);
    });
    mc->sheet->setOnClick([]() {});
    chrome::addChild(self, mc->dim);
    chrome::addChild(self, mc->sheet);
    chrome::addChild(self, mc->grabber);
    chrome::addChild(self, mc->title);
    mc->created = true;
    _modals.push_back(std::move(slot));
  }

  for (size_t i = 0; i < _modals.size(); ++i) {
    auto& slot = _modals[i];
    auto screen = modals[i];
    slot.screen = screen;
    auto mc = slot.chrome;
    const bool isTop = i + 1 == _modals.size();
    if (!isTop) {
      chrome::setHidden(mc->dim, true);
      chrome::setHidden(mc->sheet, true);
      chrome::setHidden(mc->grabber, true);
      chrome::setHidden(mc->title, true);
      continue;
    }

    double detent = 1.0;
    if (auto detents = screen->getSheetAllowedDetents(); detents.has_value() && !detents->empty()) {
      int index = 0;
      if (auto requested = screen->getSheetInitialDetentIndex(); requested.has_value()) {
        index = static_cast<int>(*requested);
        if (index == -1) index = static_cast<int>(detents->size()) - 1;
      }
      index = std::clamp(index, 0, static_cast<int>(detents->size()) - 1);
      detent = (*detents)[static_cast<size_t>(index)];
    }

    double sheetTop = 0.0;
    if (detent >= 0.999) {
      sheetTop = std::min(std::max(0.0, height - 1.0), topInset + 8.0);
    } else {
      sheetTop = std::max(topInset + 8.0, height - height * detent);
    }
    sheetTop = std::clamp(sheetTop, 0.0, std::max(0.0, height - 1.0));
    const double sheetHeight = std::max(0.0, height - sheetTop);

    const bool grabberVisible = screen->getSheetGrabberVisible().value_or(false);
    const double grabberInset = grabberVisible ? 12.0 : 0.0;
    const bool headerShown = screen->getHeaderShown();
    const double headerHeight = headerShown ? chrome::kHeaderBarHeight : 0.0;
    const double contentTop = sheetTop + grabberInset + headerHeight;
    const double contentHeight = std::max(0.0, height - contentTop);

    const double radius = screen->getSheetCornerRadius().value_or(16.0);
    mc->sheet->setCornerRadius(radius);
    mc->sheet->setMaskedCorners({renderer::Corner::TOPLEFT, renderer::Corner::TOPRIGHT});

    const int32_t baseZ = 20 + static_cast<int32_t>(i) * 6;
    chrome::setHidden(mc->dim, false);
    chrome::setFrame(mc->dim, 0, 0, width, height);
    chrome::setZ(mc->dim, baseZ);
    chrome::setHidden(mc->sheet, false);
    chrome::setFrame(mc->sheet, 0, sheetTop, width, sheetHeight);
    chrome::setZ(mc->sheet, baseZ + 1);

    if (grabberVisible) {
      chrome::setHidden(mc->grabber, false);
      chrome::setFrame(mc->grabber, (width - 36.0) / 2.0, sheetTop + 7.0, 36.0, 5.0);
      chrome::setZ(mc->grabber, baseZ + 4);
    } else {
      chrome::setHidden(mc->grabber, true);
    }

    if (headerShown) {
      mc->title->setText(screen->getTitle().value_or(""));
      mc->title->setColor(screen->getHeaderTintColor().value_or(chrome::kDefaultTitleColor));
      chrome::setHidden(mc->title, false);
      chrome::setFrame(mc->title, 0, sheetTop + grabberInset, width, chrome::kHeaderBarHeight);
      chrome::setZ(mc->title, baseZ + 4);
    } else {
      chrome::setHidden(mc->title, true);
    }

    screen->setHidden(false);
    if (screen->viewState()) {
      renderer::detail::setInt(screen->viewState()->node, NODE_Z_INDEX, baseZ + 3);
    }
    screen->layoutIn(renderer::Frame{0, contentTop, width, contentHeight});
  }
}

// ---------------------------------------------------------------------------
// HybridNavigationTabs
// ---------------------------------------------------------------------------

HybridNavigationTabs::HybridNavigationTabs()
    : renderer::HybridView(ARKUI_NODE_STACK) {}

std::shared_ptr<HybridNavigationTabs> HybridNavigationTabs::constructor() {
  return std::make_shared<HybridNavigationTabs>();
}

void HybridNavigationTabs::ensureChrome() {
  if (_chromeReady) return;
  auto self = std::dynamic_pointer_cast<renderer::HybridView>(shared());
  if (!self) return;
  _tabBar.attach(self, 10);
  _chromeReady = true;
}

void HybridNavigationTabs::setScreenCallbacks(const std::shared_ptr<HybridNavigationScreen>& screen) {
  if (!screen) return;
  std::weak_ptr<HybridNavigationTabs> weak = std::dynamic_pointer_cast<HybridNavigationTabs>(shared());
  screen->onOptionsChanged = [weak]() {
    if (auto self = weak.lock()) self->updateScreens();
  };
}

double HybridNavigationTabs::getSelectedIndex() {
  return _selectedIndex;
}

void HybridNavigationTabs::setSelectedIndex(double selectedIndex) {
  if (_selectedIndex == selectedIndex) return;
  _selectedIndex = selectedIndex;
  updateScreens();
}

void HybridNavigationTabs::appendChild(const std::shared_ptr<renderer::HybridViewSpec>& child) {
  auto screen = requireScreen(child, "NavigationTabs");
  renderer::HybridView::appendChild(child);
  _screens.erase(std::remove(_screens.begin(), _screens.end(), screen), _screens.end());
  _screens.push_back(screen);
  setScreenCallbacks(screen);
  updateScreens();
}

void HybridNavigationTabs::insertBefore(const std::shared_ptr<renderer::HybridViewSpec>& child,
                                        const std::shared_ptr<renderer::HybridViewSpec>& beforeChild) {
  if (child == beforeChild) return;
  auto screen = requireScreen(child, "NavigationTabs");
  auto before = std::dynamic_pointer_cast<HybridNavigationScreen>(beforeChild);
  if (!before || std::find(_screens.begin(), _screens.end(), before) == _screens.end()) {
    throw std::runtime_error("beforeChild does not belong to these tabs.");
  }
  renderer::HybridView::insertBefore(child, beforeChild);
  _screens.erase(std::remove(_screens.begin(), _screens.end(), screen), _screens.end());
  auto position = std::find(_screens.begin(), _screens.end(), before);
  if (position == _screens.end()) {
    throw std::runtime_error("beforeChild does not belong to these tabs.");
  }
  _screens.insert(position, screen);
  setScreenCallbacks(screen);
  updateScreens();
}

void HybridNavigationTabs::removeChild(const std::shared_ptr<renderer::HybridViewSpec>& child) {
  auto screen = requireScreen(child, "NavigationTabs");
  renderer::HybridView::removeChild(child);
  screen->onOptionsChanged = nullptr;
  screen->setHidden(false);
  auto position = std::find(_screens.begin(), _screens.end(), screen);
  if (position != _screens.end()) {
    _screens.erase(position);
    updateScreens();
  }
}

void HybridNavigationTabs::attachTo(const std::shared_ptr<renderer::HybridViewControllerSpec>& parent) {
  auto controller = requireController(parent, _parent);
  if (controller) _parent = controller;
  if (auto self = std::dynamic_pointer_cast<HybridNavigationTabs>(shared())) rememberTabs(self);
  if (!controller) return;
  ensureChrome();
}

void HybridNavigationTabs::removeFromParent() {
  _parent.reset();
}

renderer::ListenerSubscription HybridNavigationTabs::addOnTabSelectedListener(const Callback<void(double index)>& listener) {
  return _tabSelectedListeners->add(listener);
}

void HybridNavigationTabs::setFrame(const renderer::Frame& frame) {
  renderer::HybridView::setFrame(frame);
  ensureChrome();
  updateScreens();
}

void HybridNavigationTabs::updateScreens() {
  if (!_chromeReady) ensureChrome();
  if (!_chromeReady) return;

  const renderer::Frame bounds = getFrame();
  const double width = std::max(0.0, bounds.width);
  const double height = std::max(0.0, bounds.height);
  if (width <= 0 || height <= 0) {
    for (auto& screen : _screens) screen->setHidden(true);
    chrome::setHidden(_tabBar.bar, true);
    chrome::setHidden(_tabBar.separator, true);
    return;
  }

  const renderer::EdgeInsets insets = getSafeAreaInsets();
  const double bottomInset = std::max(0.0, insets.bottom);
  const double barHeight = chrome::kTabBarHeight + bottomInset;
  const double contentHeight = std::max(0.0, height - barHeight);
  const int active = std::isfinite(_selectedIndex) ? static_cast<int>(_selectedIndex) : -1;

  for (size_t i = 0; i < _screens.size(); ++i) {
    auto& screen = _screens[i];
    const bool selected = static_cast<int>(i) == active;
    screen->setHidden(!selected);
    // Every tab keeps the content size it will have once selected.
    screen->layoutIn(renderer::Frame{0, 0, width, contentHeight});
    if (screen->viewState()) {
      renderer::detail::setInt(screen->viewState()->node, NODE_Z_INDEX, 0);
    }
  }
  updateTabBar();
}

void HybridNavigationTabs::updateTabBar() {
  if (!_chromeReady) return;
  const renderer::Frame bounds = getFrame();
  const double width = std::max(0.0, bounds.width);
  const double height = std::max(0.0, bounds.height);
  const double bottomInset = std::max(0.0, getSafeAreaInsets().bottom);
  const double barHeight = chrome::kTabBarHeight + bottomInset;
  const double barY = std::max(0.0, height - barHeight);
  if (_screens.empty() || width <= 0 || height <= 0) {
    chrome::setHidden(_tabBar.bar, true);
    chrome::setHidden(_tabBar.separator, true);
    _tabBar.syncItems(std::dynamic_pointer_cast<renderer::HybridView>(shared()), 0, 11);
    return;
  }

  auto self = std::dynamic_pointer_cast<renderer::HybridView>(shared());
  chrome::setHidden(_tabBar.bar, false);
  chrome::setFrame(_tabBar.bar, 0, barY, width, barHeight);
  chrome::setZ(_tabBar.bar, 10);
  chrome::setHidden(_tabBar.separator, false);
  chrome::setFrame(_tabBar.separator, 0, barY, width, 0.5);
  chrome::setZ(_tabBar.separator, 11);
  _tabBar.syncItems(self, _screens.size(), 11);

  const int active = std::isfinite(_selectedIndex) ? static_cast<int>(_selectedIndex) : -1;
  const double itemWidth = width / static_cast<double>(_screens.size());
  std::weak_ptr<HybridNavigationTabs> weak = std::dynamic_pointer_cast<HybridNavigationTabs>(shared());
  for (size_t i = 0; i < _screens.size(); ++i) {
    auto& item = _tabBar.items[i];
    auto& screen = _screens[i];
    const bool selected = static_cast<int>(i) == active;
    const double tint = selected ? chrome::kDefaultTintColor : chrome::kTabInactiveColor;

    chrome::setHidden(item.hit, false);
    chrome::setFrame(item.hit, static_cast<double>(i) * itemWidth, 0, itemWidth, chrome::kTabBarHeight);
    chrome::setZ(item.hit, 11);
    item.hit->setOnClick([weak, i]() {
      if (auto tabs = weak.lock()) tabs->selectTab(static_cast<double>(i));
    });

    auto image = screen->getTabBarImage();
    bool hasIcon = false;
    if (image.has_value()) {
      if (std::holds_alternative<std::shared_ptr<renderer::HybridImageSpec>>(*image)) {
        auto spec = std::get<std::shared_ptr<renderer::HybridImageSpec>>(*image);
        hasIcon = spec != nullptr;
        if (item.imageSpec != spec || item.imageLoader) {
          item.imageSpec = spec;
          item.imageLoader.reset();
          item.icon->setImage(image);
        }
      } else {
        auto loader = std::get<std::shared_ptr<renderer::HybridImageLoaderSpec>>(*image);
        hasIcon = loader != nullptr;
        if (item.imageLoader != loader || item.imageSpec) {
          item.imageLoader = loader;
          item.imageSpec.reset();
          item.icon->setImage(image);
        }
      }
    } else if (item.imageSpec || item.imageLoader) {
      item.imageSpec.reset();
      item.imageLoader.reset();
      item.icon->setImage(std::nullopt);
    }
    if (hasIcon) {
      item.icon->setTintColor(tint);
      chrome::setHidden(item.icon, false);
      chrome::setFrame(item.icon, (itemWidth - 26.0) / 2.0, 7.0, 26.0, 26.0);
    } else {
      chrome::setHidden(item.icon, true);
    }

    item.label->setText(screen->getTitle().value_or(""));
    item.label->setColor(tint);
    item.label->setFontSize(hasIcon ? 10.0 : 12.0);
    item.label->setFontWeight(selected ? renderer::FontWeight::MEDIUM : renderer::FontWeight::REGULAR);
    chrome::setHidden(item.label, false);
    if (hasIcon) {
      chrome::setFrame(item.label, 0, 34.0, itemWidth, 16.0);
    } else {
      chrome::setFrame(item.label, 0, 16.0, itemWidth, 24.0);
    }

    const auto badgeText = screen->getTabBarBadge();
    if (badgeText.has_value() && !badgeText->empty()) {
      const double badgeWidth = std::max(18.0, 7.0 * static_cast<double>(badgeText->size()) + 8.0);
      const double badgeX = std::min(itemWidth - badgeWidth - 2.0, (itemWidth + 26.0) / 2.0 - 8.0);
      item.badge->setText(*badgeText);
      chrome::setHidden(item.badge, false);
      chrome::setFrame(item.badge, std::max(2.0, badgeX), 3.0, badgeWidth, 18.0);
    } else {
      chrome::setHidden(item.badge, true);
    }
  }
}

void HybridNavigationTabs::selectTab(double index) {
  if (_screens.empty()) return;
  if (!std::isfinite(index) || std::floor(index) != index || index < 0 || index >= static_cast<double>(_screens.size())) {
    throw std::runtime_error("Tab index is out of range.");
  }
  _selectedIndex = index;
  updateScreens();
  _tabSelectedListeners->emit(index);
}

// ---------------------------------------------------------------------------
// HybridNavigationSplit
// ---------------------------------------------------------------------------

HybridNavigationSplit::HybridNavigationSplit()
    : renderer::HybridView(ARKUI_NODE_STACK) {}

std::shared_ptr<HybridNavigationSplit> HybridNavigationSplit::constructor() {
  return std::make_shared<HybridNavigationSplit>();
}

bool HybridNavigationSplit::getIsCollapsed() {
  return _isCollapsed;
}

bool HybridNavigationSplit::getPrefersCollapsed() {
  return _prefersCollapsed;
}

void HybridNavigationSplit::setPrefersCollapsed(bool prefersCollapsed) {
  if (_prefersCollapsed == prefersCollapsed) return;
  _prefersCollapsed = prefersCollapsed;
  updateScreens();
}

SplitDisplayMode HybridNavigationSplit::getPreferredDisplayMode() {
  return _preferredDisplayMode;
}

void HybridNavigationSplit::setPreferredDisplayMode(SplitDisplayMode preferredDisplayMode) {
  _preferredDisplayMode = preferredDisplayMode;
  _sidebarShown.reset();
  updateScreens();
}

SplitDisplayMode HybridNavigationSplit::getDisplayMode() {
  return _displayMode;
}

SplitBehavior HybridNavigationSplit::getPreferredSplitBehavior() {
  return _preferredSplitBehavior;
}

void HybridNavigationSplit::setPreferredSplitBehavior(SplitBehavior preferredSplitBehavior) {
  _preferredSplitBehavior = preferredSplitBehavior;
}

bool HybridNavigationSplit::getShowsSidebarToggle() {
  return _showsSidebarToggle;
}

void HybridNavigationSplit::setShowsSidebarToggle(bool showsSidebarToggle) {
  _showsSidebarToggle = showsSidebarToggle;
}

std::optional<double> HybridNavigationSplit::getPreferredSidebarWidth() {
  return _preferredSidebarWidth;
}

void HybridNavigationSplit::setPreferredSidebarWidth(const std::optional<double>& preferredSidebarWidth) {
  _preferredSidebarWidth = preferredSidebarWidth;
  updateScreens();
}

std::optional<double> HybridNavigationSplit::getMinimumSidebarWidth() {
  return _minimumSidebarWidth;
}

void HybridNavigationSplit::setMinimumSidebarWidth(const std::optional<double>& minimumSidebarWidth) {
  _minimumSidebarWidth = minimumSidebarWidth;
  updateScreens();
}

std::optional<double> HybridNavigationSplit::getMaximumSidebarWidth() {
  return _maximumSidebarWidth;
}

void HybridNavigationSplit::setMaximumSidebarWidth(const std::optional<double>& maximumSidebarWidth) {
  _maximumSidebarWidth = maximumSidebarWidth;
  updateScreens();
}

bool HybridNavigationSplit::getInspectorVisible() {
  return _inspectorVisible;
}

void HybridNavigationSplit::setInspectorVisible(bool inspectorVisible) {
  if (_inspectorVisible == inspectorVisible) return;
  _inspectorVisible = inspectorVisible;
  updateScreens();
}

std::optional<double> HybridNavigationSplit::getPreferredInspectorWidth() {
  return _preferredInspectorWidth;
}

void HybridNavigationSplit::setPreferredInspectorWidth(const std::optional<double>& preferredInspectorWidth) {
  _preferredInspectorWidth = preferredInspectorWidth;
  updateScreens();
}

std::optional<double> HybridNavigationSplit::getMinimumDetailWidth() {
  return _minimumDetailWidth;
}

void HybridNavigationSplit::setMinimumDetailWidth(const std::optional<double>& minimumDetailWidth) {
  _minimumDetailWidth = minimumDetailWidth;
  updateScreens();
}

void HybridNavigationSplit::appendChild(const std::shared_ptr<renderer::HybridViewSpec>& child) {
  auto screen = requireScreen(child, "NavigationSplit");
  renderer::HybridView::appendChild(child);
  _screens.erase(std::remove(_screens.begin(), _screens.end(), screen), _screens.end());
  _screens.push_back(screen);
  setScreenCallbacks(screen);
  updateScreens();
}

void HybridNavigationSplit::insertBefore(const std::shared_ptr<renderer::HybridViewSpec>& child,
                                         const std::shared_ptr<renderer::HybridViewSpec>& beforeChild) {
  if (child == beforeChild) return;
  auto screen = requireScreen(child, "NavigationSplit");
  auto before = std::dynamic_pointer_cast<HybridNavigationScreen>(beforeChild);
  if (!before || std::find(_screens.begin(), _screens.end(), before) == _screens.end()) {
    throw std::runtime_error("beforeChild does not belong to this split.");
  }
  renderer::HybridView::insertBefore(child, beforeChild);
  _screens.erase(std::remove(_screens.begin(), _screens.end(), screen), _screens.end());
  auto position = std::find(_screens.begin(), _screens.end(), before);
  if (position == _screens.end()) {
    throw std::runtime_error("beforeChild does not belong to this split.");
  }
  _screens.insert(position, screen);
  setScreenCallbacks(screen);
  updateScreens();
}

void HybridNavigationSplit::removeChild(const std::shared_ptr<renderer::HybridViewSpec>& child) {
  auto screen = requireScreen(child, "NavigationSplit");
  renderer::HybridView::removeChild(child);
  screen->onOptionsChanged = nullptr;
  screen->setHidden(false);
  auto position = std::find(_screens.begin(), _screens.end(), screen);
  if (position != _screens.end()) {
    _screens.erase(position);
    updateScreens();
  }
}

void HybridNavigationSplit::setFrame(const renderer::Frame& frame) {
  renderer::HybridView::setFrame(frame);
  updateScreens();
}

void HybridNavigationSplit::attachTo(const std::shared_ptr<renderer::HybridViewControllerSpec>& parent) {
  auto controller = requireController(parent, _parent);
  if (controller) _parent = controller;
  if (auto self = std::dynamic_pointer_cast<HybridNavigationSplit>(shared())) rememberSplit(self);
  if (!controller) return;
}

void HybridNavigationSplit::removeFromParent() {
  _parent.reset();
}

renderer::ListenerSubscription HybridNavigationSplit::addOnCollapsedChangedListener(const Callback<void(bool isCollapsed)>& listener) {
  return _collapsedListeners->add(listener);
}

renderer::ListenerSubscription HybridNavigationSplit::addOnPopListener(const Callback<void(double count)>& listener) {
  return _popListeners->add(listener);
}

void HybridNavigationSplit::restoreScreens() {
  updateScreens();
}

renderer::ListenerSubscription HybridNavigationSplit::addOnDisplayModeChangedListener(
    const Callback<void(SplitDisplayMode displayMode)>& listener) {
  return _displayModeListeners->add(listener);
}

void HybridNavigationSplit::showSidebar() {
  if (_isCollapsed) return;
  const renderer::Frame bounds = getFrame();
  const double width = std::max(0.0, bounds.width);
  const double minimum = _minimumSidebarWidth.value_or(0.0);
  const double maximum = std::min(_maximumSidebarWidth.value_or(width), width);
  const double preferred = _preferredSidebarWidth.value_or(320.0);
  const double sidebarWidth = std::clamp(preferred, minimum, std::max(minimum, maximum));
  const double inspectorWidth = _preferredInspectorWidth.value_or(320.0);
  const double detailMinimum = _minimumDetailWidth.value_or(320.0);
  const bool sidebarFits = width - inspectorWidth - sidebarWidth >= detailMinimum;
  const bool inspectorShown = _inspectorVisible && _screens.size() > 1;
  _sidebarShown = true;
  if (inspectorShown && !sidebarFits) {
    // The sidebar needs the inspector's column; close the inspector as the width check does.
    _inspectorVisible = false;
    updateScreens();
    _inspectorHiddenListeners->emit();
    return;
  }
  updateScreens();
}

void HybridNavigationSplit::hideSidebar() {
  if (_isCollapsed) return;
  _sidebarShown = false;
  updateScreens();
}

renderer::ListenerSubscription HybridNavigationSplit::addOnInspectorHiddenListener(const Callback<void()>& listener) {
  return _inspectorHiddenListeners->add(listener);
}

void HybridNavigationSplit::ensureChrome() {
  if (_chromeReady) return;
  auto self = std::dynamic_pointer_cast<renderer::HybridView>(shared());
  if (!self) return;
  _header.attach(self, 10);
  _sidebarHeader.attach(self, 12);
  _inspectorHeader.attach(self, 14);
  _chromeReady = true;
}

void HybridNavigationSplit::setScreenCallbacks(const std::shared_ptr<HybridNavigationScreen>& screen) {
  if (!screen) return;
  std::weak_ptr<HybridNavigationSplit> weak = std::dynamic_pointer_cast<HybridNavigationSplit>(shared());
  screen->onOptionsChanged = [weak]() {
    if (auto self = weak.lock()) self->updateScreens();
  };
}

void HybridNavigationSplit::emitPop(double count) {
  _popListeners->emit(count);
}

void HybridNavigationSplit::updateScreens() {
  const renderer::Frame bounds = getFrame();
  const double width = std::max(0.0, bounds.width);
  const double height = std::max(0.0, bounds.height);
  // Android's medium window: both dimensions must fit a sidebar and a detail column.
  const bool fits = width >= 600.0 && height >= 480.0;
  const bool collapsed = _prefersCollapsed || !fits;
  const bool collapsedChanged = collapsed != _isCollapsed;
  _isCollapsed = collapsed;

  if (!_chromeReady) ensureChrome();
  if (!_chromeReady) return;

  const bool hasRoutes = _screens.size() > 2;
  const bool hasDetails = _screens.size() > 3;
  const size_t sidebarIndex = 2;
  const bool hasInspectorScreen = _screens.size() > 1;
  const bool showInspector = _inspectorVisible && hasInspectorScreen;
  const bool wantsSidebar = _sidebarShown.has_value()
      ? *_sidebarShown
      : (_preferredDisplayMode != SplitDisplayMode::DETAILONLY);
  bool hidesSidebar = !wantsSidebar;

  if (width > 0 && height > 0 && !_screens.empty()) {
    const renderer::EdgeInsets insets = getSafeAreaInsets();
    const double topInset = std::max(0.0, insets.top);
    std::weak_ptr<HybridNavigationSplit> weak = std::dynamic_pointer_cast<HybridNavigationSplit>(shared());
    const auto back = [weak]() {
      if (auto self = weak.lock()) self->emitPop(1.0);
    };
    if (collapsed) {
      _sidebarHeader.hide();
      _inspectorHeader.hide();
      size_t activeIndex = 0;
      if (showInspector) {
        activeIndex = 1;
      } else if (hasRoutes) {
        activeIndex = hasDetails ? _screens.size() - 1 : sidebarIndex;
        if (_sidebarShown.has_value()) {
          if (*_sidebarShown) {
            activeIndex = sidebarIndex;
          } else if (hasDetails) {
            activeIndex = _screens.size() - 1;
          }
        }
      }
      activeIndex = std::min(activeIndex, _screens.size() - 1);
      auto screen = _screens[activeIndex];
      for (auto& candidate : _screens) {
        candidate->setHidden(candidate != screen);
        if (candidate->viewState()) {
          renderer::detail::setInt(candidate->viewState()->node, NODE_Z_INDEX, 0);
        }
      }
      const bool headerShown = screen->getHeaderShown();
      const double headerHeight = headerShown ? topInset + chrome::kHeaderBarHeight : 0.0;
      screen->layoutIn(renderer::Frame{0, headerHeight, width, std::max(0.0, height - headerHeight)});
      const bool showBack = !showInspector && hasDetails && activeIndex >= 3;
      _header.layout(0, 0, width, topInset, chrome::kHeaderBarHeight, headerShown, showBack,
                     screen->getTitle(), screen->getHeaderTintColor(), back, true, true);
    } else {
      // Wide: the sidebar, the detail and the inspector column side by side.
      const double minimum = _minimumSidebarWidth.value_or(0.0);
      const double maximum = std::min(_maximumSidebarWidth.value_or(width), width);
      const double preferred = _preferredSidebarWidth.value_or(320.0);
      const double sidebarWidth = std::clamp(preferred, minimum, std::max(minimum, maximum));
      const double inspectorWidth = _preferredInspectorWidth.value_or(320.0);
      const double detailMinimum = _minimumDetailWidth.value_or(320.0);
      const bool inspectorFits = width - inspectorWidth >= detailMinimum;
      const bool sidebarFits = width - inspectorWidth - sidebarWidth >= detailMinimum;
      const bool inspectorBeside = showInspector && inspectorFits;
      // The inspector's column wins over the sidebar when both leave the detail too narrow.
      hidesSidebar = !wantsSidebar || (inspectorBeside && !sidebarFits);
      const bool showsSidebar = hasRoutes && !hidesSidebar;

      const double inspectorColumnWidth = inspectorBeside ? inspectorWidth : 0.0;
      const double sidebarColumnWidth = showsSidebar ? sidebarWidth : 0.0;
      const double detailX = sidebarColumnWidth;
      const double detailWidth = std::max(0.0, width - detailX - inspectorColumnWidth);
      const double inspectorX = std::max(detailX, width - inspectorColumnWidth);

      auto detailScreen = hasDetails ? _screens.back() : _screens[0];
      auto sidebarScreen = hasRoutes ? _screens[sidebarIndex] : nullptr;
      auto inspectorScreen = hasInspectorScreen ? _screens[1] : nullptr;

      for (auto& candidate : _screens) {
        const bool shown = candidate == detailScreen
            || (showsSidebar && candidate == sidebarScreen)
            || (inspectorBeside && candidate == inspectorScreen);
        candidate->setHidden(!shown);
        if (candidate->viewState()) {
          renderer::detail::setInt(candidate->viewState()->node, NODE_Z_INDEX, 0);
        }
      }

      auto layoutColumn = [&](const std::shared_ptr<HybridNavigationScreen>& screen, double x, double columnWidth,
                              chrome::HeaderChrome& header, bool showBack) {
        if (columnWidth <= 0.0) {
          header.hide();
          return;
        }
        const bool headerShown = screen->getHeaderShown();
        const double headerHeight = headerShown ? topInset + chrome::kHeaderBarHeight : 0.0;
        screen->layoutIn(renderer::Frame{x, headerHeight, columnWidth, std::max(0.0, height - headerHeight)});
        header.layout(x, 0, columnWidth, topInset, chrome::kHeaderBarHeight, headerShown, showBack,
                      screen->getTitle(), screen->getHeaderTintColor(), back, true, true);
      };

      if (showsSidebar && sidebarScreen) {
        layoutColumn(sidebarScreen, 0, sidebarColumnWidth, _sidebarHeader, false);
      } else {
        _sidebarHeader.hide();
      }
      // The detail keeps a back button only while it shows more than its first screen.
      layoutColumn(detailScreen, detailX, detailWidth, _header, hasDetails && _screens.size() > 4);
      if (inspectorBeside && inspectorScreen) {
        layoutColumn(inspectorScreen, inspectorX, inspectorColumnWidth, _inspectorHeader, false);
      } else {
        _inspectorHeader.hide();
      }
    }
  } else {
    for (auto& screen : _screens) {
      screen->setHidden(true);
      if (screen->viewState()) {
        renderer::detail::setInt(screen->viewState()->node, NODE_Z_INDEX, 0);
      }
    }
    _header.hide();
    _sidebarHeader.hide();
    _inspectorHeader.hide();
  }

  if (collapsedChanged) {
    _collapsedListeners->emit(_isCollapsed);
  }

  if (!collapsed && width > 0 && height > 0 && !_screens.empty()) {
    const SplitDisplayMode mode = _preferredDisplayMode != SplitDisplayMode::AUTOMATIC
        ? _preferredDisplayMode
        : (hidesSidebar ? SplitDisplayMode::DETAILONLY : SplitDisplayMode::SIDEBARBESIDEDETAIL);
    if (mode != _displayMode) {
      _displayMode = mode;
      _displayModeListeners->emit(_displayMode);
    }
  }
}

bool HybridNavigationSplit::handleBackPress() {
  if (_parent.expired() || _screens.empty()) return false;
  auto self = std::dynamic_pointer_cast<renderer::HybridView>(shared());
  if (isHiddenInTree(self)) return false;
  // Screens 0 and 1 are the placeholder and the inspector; routes start at index 2.
  const size_t routeCount = _screens.size() > 2 ? _screens.size() - 2 : 0;
  if (routeCount == 0) return false;
  auto& top = _screens.back();
  if (callBackHandler(top->getOnAndroidBackPress())) return true;
  if (routeCount > 1) {
    emitPop(1.0);
    return true;
  }
  if (_inspectorVisible) {
    _inspectorVisible = false;
    updateScreens();
    _inspectorHiddenListeners->emit();
    return true;
  }
  return false;
}

void initializeNavigationHostBridge() {
  ::margelo::nitro::harmony_runtime::setBackPressHandler(routeBackPress);
  static std::once_flag once;
  std::call_once(once, []() {
    ::margelo::nitro::harmony_runtime::addWindowMetricsListener([]() {
      auto entries = backEntries();
      for (auto& entry : entries) {
        if (auto stack = entry.stack.lock()) {
          stack->updateScreens();
        } else if (auto split = entry.split.lock()) {
          split->updateScreens();
        }
      }
      auto tabs = tabTargets();
      for (auto& weak : tabs) {
        if (auto tab = weak.lock()) tab->updateScreens();
      }
    });
  });
}

} // namespace margelo::nitro::navigation::harmony
