#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include "NitroUINavigationTypes.hpp"

#include "HybridNavigationScreenSpec.hpp"
#include "HybridNavigationSharedElementSpec.hpp"
#include "HybridNavigationSplitSpec.hpp"
#include "HybridNavigationStackSpec.hpp"
#include "HybridNavigationTabsSpec.hpp"

#include "HarmonyRendererClasses.hpp"
#include "HarmonyNavigationChrome.hpp"

namespace margelo::nitro::navigation::harmony {

using ::margelo::nitro::AnyJSON;
using ::margelo::nitro::ArrayBuffer;
using ::margelo::nitro::Callback;
using ::margelo::nitro::NullType;
using ::margelo::nitro::Promise;

namespace renderer = ::margelo::nitro::renderer::harmony;

namespace detail {

template <typename... Args>
class ListenerList final : public std::enable_shared_from_this<ListenerList<Args...>> {
public:
  ListenerList() = default;
  ListenerList(const ListenerList&) = delete;
  ListenerList& operator=(const ListenerList&) = delete;

  renderer::ListenerSubscription add(const Callback<void(Args...)>& listener) {
    const uint64_t id = _nextId++;
    _entries.push_back(Entry{id, listener});
    auto self = this->shared_from_this();
    return renderer::ListenerSubscription{Callback<void()>::make([self, id]() {
      self->remove(id);
    })};
  }

  void emit(Args... args) const {
    auto entries = _entries;
    for (const auto& entry : entries) {
      entry.callback.callAndForget(args...);
    }
  }

private:
  struct Entry {
    uint64_t id;
    Callback<void(Args...)> callback;
  };

  void remove(uint64_t id) {
    _entries.erase(std::remove_if(_entries.begin(), _entries.end(),
                                  [id](const Entry& entry) { return entry.id == id; }),
                   _entries.end());
  }

  std::vector<Entry> _entries;
  uint64_t _nextId = 1;
};

} // namespace detail

class HybridNavigationScreen final
    : public virtual HybridNavigationScreenSpec,
      public virtual renderer::HybridView {
public:
  const std::shared_ptr<const ::margelo::nitro::HybridClass>& getHybridClass() override {
    return HybridNavigationScreenSpec::Class::get();
  }

  HybridNavigationScreen();
  ~HybridNavigationScreen() override = default;

  static std::shared_ptr<HybridNavigationScreen> constructor();

  std::shared_ptr<renderer::HybridViewController> controller;
  const std::shared_ptr<renderer::HybridViewController>& viewControllerPtr() const { return controller; }

  std::shared_ptr<renderer::HybridViewControllerSpec> getViewController() override;
  bool getHeaderShown() override;
  void setHeaderShown(bool headerShown) override;
  ScreenPresentation getPresentation() override;
  void setPresentation(ScreenPresentation presentation) override;
  std::optional<Callback<void()>> getOnAndroidBackPress() override;
  void setOnAndroidBackPress(const std::optional<Callback<void()>>& onAndroidBackPress) override;
  std::optional<Callback<AndroidBackTransitionFrame(const AndroidBackTransitionInput&)>> getAndroidBackTransition() override;
  void setAndroidBackTransition(const std::optional<Callback<AndroidBackTransitionFrame(const AndroidBackTransitionInput&)>>& androidBackTransition) override;
  std::optional<std::string> getTitle() override;
  void setTitle(const std::optional<std::string>& title) override;
  std::optional<double> getHeaderTintColor() override;
  void setHeaderTintColor(const std::optional<double>& headerTintColor) override;
  std::optional<std::string> getSharedElementId() override;
  void setSharedElementId(const std::optional<std::string>& sharedElementId) override;
  std::optional<std::variant<std::shared_ptr<renderer::HybridImageSpec>, std::shared_ptr<renderer::HybridImageLoaderSpec>>> getTabBarImage() override;
  void setTabBarImage(const std::optional<std::variant<std::shared_ptr<renderer::HybridImageSpec>, std::shared_ptr<renderer::HybridImageLoaderSpec>>>& tabBarImage) override;
  std::optional<std::string> getTabBarSFSymbol() override;
  void setTabBarSFSymbol(const std::optional<std::string>& tabBarSFSymbol) override;
  std::optional<std::string> getTabBarBadge() override;
  void setTabBarBadge(const std::optional<std::string>& tabBarBadge) override;
  std::optional<std::vector<double>> getSheetAllowedDetents() override;
  void setSheetAllowedDetents(const std::optional<std::vector<double>>& sheetAllowedDetents) override;
  std::optional<double> getSheetInitialDetentIndex() override;
  void setSheetInitialDetentIndex(const std::optional<double>& sheetInitialDetentIndex) override;
  std::optional<bool> getSheetGrabberVisible() override;
  void setSheetGrabberVisible(const std::optional<bool>& sheetGrabberVisible) override;
  std::optional<double> getSheetCornerRadius() override;
  void setSheetCornerRadius(const std::optional<double>& sheetCornerRadius) override;

  void setFrame(const renderer::Frame& frame) override;
  /** Places the screen from its stack, tab bar or split and reports the new size to its controller. */
  void layoutIn(const renderer::Frame& frame);
  void emitSizeChangedIfNeeded();

  std::function<void()> onOptionsChanged;

private:
  bool _headerShown = true;
  ScreenPresentation _presentation = ScreenPresentation::CARD;
  std::optional<Callback<void()>> _onAndroidBackPress;
  std::optional<Callback<AndroidBackTransitionFrame(const AndroidBackTransitionInput&)>> _androidBackTransition;
  std::optional<std::string> _title;
  std::optional<double> _headerTintColor;
  std::optional<std::string> _sharedElementId;
  std::optional<std::variant<std::shared_ptr<renderer::HybridImageSpec>, std::shared_ptr<renderer::HybridImageLoaderSpec>>> _tabBarImage;
  std::optional<std::string> _tabBarSFSymbol;
  std::optional<std::string> _tabBarBadge;
  std::optional<std::vector<double>> _sheetAllowedDetents;
  std::optional<double> _sheetInitialDetentIndex;
  std::optional<bool> _sheetGrabberVisible;
  std::optional<double> _sheetCornerRadius;
  double _lastWidth = -1;
  double _lastHeight = -1;
};

class HybridNavigationSharedElement final
    : public virtual HybridNavigationSharedElementSpec,
      public virtual renderer::HybridView {
public:
  const std::shared_ptr<const ::margelo::nitro::HybridClass>& getHybridClass() override {
    return HybridNavigationSharedElementSpec::Class::get();
  }

  HybridNavigationSharedElement();
  ~HybridNavigationSharedElement() override = default;

  static std::shared_ptr<HybridNavigationSharedElement> constructor();

  std::optional<std::string> getSharedElementId() override;
  void setSharedElementId(const std::optional<std::string>& sharedElementId) override;

private:
  std::optional<std::string> _sharedElementId;
};

class HybridNavigationStack final
    : public virtual HybridNavigationStackSpec,
      public virtual renderer::HybridView {
public:
  const std::shared_ptr<const ::margelo::nitro::HybridClass>& getHybridClass() override {
    return HybridNavigationStackSpec::Class::get();
  }

  HybridNavigationStack();
  ~HybridNavigationStack() override = default;

  static std::shared_ptr<HybridNavigationStack> constructor();

  void appendChild(const std::shared_ptr<renderer::HybridViewSpec>& child) override;
  void insertBefore(const std::shared_ptr<renderer::HybridViewSpec>& child,
                    const std::shared_ptr<renderer::HybridViewSpec>& beforeChild) override;
  void removeChild(const std::shared_ptr<renderer::HybridViewSpec>& child) override;

  void attachTo(const std::shared_ptr<renderer::HybridViewControllerSpec>& parent) override;
  void removeFromParent() override;
  renderer::ListenerSubscription addOnPopListener(const Callback<void(double count)>& listener) override;

  /** Handles a system Back press; returns true when it popped or ran the screen's back handler. */
  bool handleBackPress();
  void updateScreens();
  void setFrame(const renderer::Frame& frame) override;
  void emitPop(double count);
  const std::vector<std::shared_ptr<HybridNavigationScreen>>& screenList() const { return _screens; }
  void setScreenCallbacks(const std::shared_ptr<HybridNavigationScreen>& screen);

private:
  struct ModalChrome {
    std::shared_ptr<chrome::ModalChrome> chrome;
    std::weak_ptr<HybridNavigationScreen> screen;
  };

  void ensureChrome();
  void updateHeader();
  void updateModals();

  std::vector<std::shared_ptr<HybridNavigationScreen>> _screens;
  std::weak_ptr<renderer::HybridViewController> _parent;
  std::shared_ptr<detail::ListenerList<double>> _popListeners = std::make_shared<detail::ListenerList<double>>();
  chrome::HeaderChrome _header;
  std::vector<ModalChrome> _modals;
  bool _chromeReady = false;
};

class HybridNavigationTabs final
    : public virtual HybridNavigationTabsSpec,
      public virtual renderer::HybridView {
public:
  const std::shared_ptr<const ::margelo::nitro::HybridClass>& getHybridClass() override {
    return HybridNavigationTabsSpec::Class::get();
  }

  HybridNavigationTabs();
  ~HybridNavigationTabs() override = default;

  static std::shared_ptr<HybridNavigationTabs> constructor();

  double getSelectedIndex() override;
  void setSelectedIndex(double selectedIndex) override;

  void appendChild(const std::shared_ptr<renderer::HybridViewSpec>& child) override;
  void insertBefore(const std::shared_ptr<renderer::HybridViewSpec>& child,
                    const std::shared_ptr<renderer::HybridViewSpec>& beforeChild) override;
  void removeChild(const std::shared_ptr<renderer::HybridViewSpec>& child) override;

  void attachTo(const std::shared_ptr<renderer::HybridViewControllerSpec>& parent) override;
  void removeFromParent() override;
  renderer::ListenerSubscription addOnTabSelectedListener(const Callback<void(double index)>& listener) override;

  void updateScreens();
  void setFrame(const renderer::Frame& frame) override;
  void selectTab(double index);
  void setScreenCallbacks(const std::shared_ptr<HybridNavigationScreen>& screen);
  const std::vector<std::shared_ptr<HybridNavigationScreen>>& screenList() const { return _screens; }

private:
  void ensureChrome();
  void updateTabBar();

  std::vector<std::shared_ptr<HybridNavigationScreen>> _screens;
  std::weak_ptr<renderer::HybridViewController> _parent;
  double _selectedIndex = 0;
  std::shared_ptr<detail::ListenerList<double>> _tabSelectedListeners = std::make_shared<detail::ListenerList<double>>();
  chrome::TabBarChrome _tabBar;
  bool _chromeReady = false;
  std::vector<std::weak_ptr<renderer::HybridImageLoader>> _iconLoaders;
};

class HybridNavigationSplit final
    : public virtual HybridNavigationSplitSpec,
      public virtual renderer::HybridView {
public:
  const std::shared_ptr<const ::margelo::nitro::HybridClass>& getHybridClass() override {
    return HybridNavigationSplitSpec::Class::get();
  }

  HybridNavigationSplit();
  ~HybridNavigationSplit() override = default;

  static std::shared_ptr<HybridNavigationSplit> constructor();

  bool getIsCollapsed() override;
  bool getPrefersCollapsed() override;
  void setPrefersCollapsed(bool prefersCollapsed) override;
  SplitDisplayMode getPreferredDisplayMode() override;
  void setPreferredDisplayMode(SplitDisplayMode preferredDisplayMode) override;
  SplitDisplayMode getDisplayMode() override;
  SplitBehavior getPreferredSplitBehavior() override;
  void setPreferredSplitBehavior(SplitBehavior preferredSplitBehavior) override;
  bool getShowsSidebarToggle() override;
  void setShowsSidebarToggle(bool showsSidebarToggle) override;
  std::optional<double> getPreferredSidebarWidth() override;
  void setPreferredSidebarWidth(const std::optional<double>& preferredSidebarWidth) override;
  std::optional<double> getMinimumSidebarWidth() override;
  void setMinimumSidebarWidth(const std::optional<double>& minimumSidebarWidth) override;
  std::optional<double> getMaximumSidebarWidth() override;
  void setMaximumSidebarWidth(const std::optional<double>& maximumSidebarWidth) override;
  bool getInspectorVisible() override;
  void setInspectorVisible(bool inspectorVisible) override;
  std::optional<double> getPreferredInspectorWidth() override;
  void setPreferredInspectorWidth(const std::optional<double>& preferredInspectorWidth) override;
  std::optional<double> getMinimumDetailWidth() override;
  void setMinimumDetailWidth(const std::optional<double>& minimumDetailWidth) override;

  void appendChild(const std::shared_ptr<renderer::HybridViewSpec>& child) override;
  void insertBefore(const std::shared_ptr<renderer::HybridViewSpec>& child,
                    const std::shared_ptr<renderer::HybridViewSpec>& beforeChild) override;
  void removeChild(const std::shared_ptr<renderer::HybridViewSpec>& child) override;
  void setFrame(const renderer::Frame& frame) override;

  void attachTo(const std::shared_ptr<renderer::HybridViewControllerSpec>& parent) override;
  void removeFromParent() override;
  renderer::ListenerSubscription addOnCollapsedChangedListener(const Callback<void(bool isCollapsed)>& listener) override;
  renderer::ListenerSubscription addOnPopListener(const Callback<void(double count)>& listener) override;
  void restoreScreens() override;
  renderer::ListenerSubscription addOnDisplayModeChangedListener(const Callback<void(SplitDisplayMode displayMode)>& listener) override;
  void showSidebar() override;
  void hideSidebar() override;
  renderer::ListenerSubscription addOnInspectorHiddenListener(const Callback<void()>& listener) override;

  /** Handles a system Back press for the split's routes; returns true when consumed. */
  bool handleBackPress();
  void updateScreens();
  void emitPop(double count);
  void setScreenCallbacks(const std::shared_ptr<HybridNavigationScreen>& screen);
  const std::vector<std::shared_ptr<HybridNavigationScreen>>& screenList() const { return _screens; }

private:
  void ensureChrome();

  std::vector<std::shared_ptr<HybridNavigationScreen>> _screens;
  std::weak_ptr<renderer::HybridViewController> _parent;
  chrome::HeaderChrome _header;
  chrome::HeaderChrome _sidebarHeader;
  chrome::HeaderChrome _inspectorHeader;
  bool _chromeReady = false;
  std::optional<bool> _sidebarShown;
  bool _isCollapsed = true;
  SplitDisplayMode _displayMode = SplitDisplayMode::SIDEBARBESIDEDETAIL;
  bool _prefersCollapsed = false;
  SplitDisplayMode _preferredDisplayMode = SplitDisplayMode::AUTOMATIC;
  SplitBehavior _preferredSplitBehavior = SplitBehavior::AUTOMATIC;
  bool _showsSidebarToggle = true;
  std::optional<double> _preferredSidebarWidth;
  std::optional<double> _minimumSidebarWidth;
  std::optional<double> _maximumSidebarWidth;
  bool _inspectorVisible = false;
  std::optional<double> _preferredInspectorWidth;
  std::optional<double> _minimumDetailWidth;

  std::shared_ptr<detail::ListenerList<bool>> _collapsedListeners = std::make_shared<detail::ListenerList<bool>>();
  std::shared_ptr<detail::ListenerList<double>> _popListeners = std::make_shared<detail::ListenerList<double>>();
  std::shared_ptr<detail::ListenerList<SplitDisplayMode>> _displayModeListeners = std::make_shared<detail::ListenerList<SplitDisplayMode>>();
  std::shared_ptr<detail::ListenerList<>> _inspectorHiddenListeners = std::make_shared<detail::ListenerList<>>();
};

/** Registers the navigation observers (layout on host window changes and system Back routing). Idempotent. */
void initializeNavigationHostBridge();

} // namespace margelo::nitro::navigation::harmony
