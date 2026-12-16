#pragma once

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "HarmonyPlatform.hpp"
#include "HarmonyRendererClasses.hpp"

namespace margelo::nitro::navigation::harmony::chrome {

namespace renderer = ::margelo::nitro::renderer::harmony;

inline ArkUI_NativeNodeAPI_1* api() {
  return ::margelo::nitro::harmony_runtime::nodeApi();
}

constexpr double kHeaderBarHeight = 56.0;
constexpr double kTabBarHeight = 56.0;
constexpr double kDefaultTitleColor = 0x000000ff;
constexpr double kDefaultTintColor = 0x007affff;
constexpr double kHeaderBackgroundColor = 0xffffffff;
constexpr double kSeparatorColor = 0xe0e0e5ff;
constexpr double kTabBarBackgroundColor = 0xffffffff;
constexpr double kTabInactiveColor = 0x8e8e93ff;
constexpr double kBadgeBackgroundColor = 0xff3b30ff;
constexpr double kSheetDimColor = 0x00000066;

inline void addChild(const std::shared_ptr<renderer::HybridView>& parent,
                     const std::shared_ptr<renderer::HybridView>& child) {
  if (!parent || !child) return;
  auto* nodeApi = api();
  if (nodeApi == nullptr) return;
  auto* parentNode = parent->viewState() ? parent->viewState()->node : nullptr;
  auto* childNode = child->viewState() ? child->viewState()->node : nullptr;
  if (parentNode == nullptr || childNode == nullptr) return;
  if (nodeApi->getParent(childNode) != nullptr) return;
  nodeApi->addChild(parentNode, childNode);
}

inline void setZ(const std::shared_ptr<renderer::HybridView>& view, int32_t z) {
  if (!view || !view->viewState()) return;
  renderer::detail::setInt(view->viewState()->node, NODE_Z_INDEX, z);
}

inline void setHidden(const std::shared_ptr<renderer::HybridView>& view, bool hidden) {
  if (!view) return;
  view->setHidden(hidden);
}

inline std::shared_ptr<renderer::HybridLabel> makeLabel() {
  auto label = std::make_shared<renderer::HybridLabel>();
  label->setTextAlign(renderer::TextAlignment::CENTER);
  renderer::detail::setInt(label->viewState()->node, NODE_TEXT_VERTICAL_ALIGN,
                           ARKUI_TEXT_VERTICAL_ALIGNMENT_CENTER);
  return label;
}

inline std::shared_ptr<renderer::HybridView> makeBlock(double color, double cornerRadius = 0.0) {
  auto view = std::make_shared<renderer::HybridView>(ARKUI_NODE_STACK);
  view->setBackgroundColor(color);
  if (cornerRadius > 0) view->setCornerRadius(cornerRadius);
  return view;
}

inline void setFrame(const std::shared_ptr<renderer::HybridView>& view, double x, double y, double width,
                     double height) {
  if (!view || !view->viewState()) return;
  view->viewState()->applyFrame(renderer::Frame{x, y, std::max(0.0, width), std::max(0.0, height)});
}

struct HeaderChrome {
  std::shared_ptr<renderer::HybridView> background;
  std::shared_ptr<renderer::HybridView> separator;
  std::shared_ptr<renderer::HybridLabel> title;
  std::shared_ptr<renderer::HybridLabel> back;
  bool created = false;
  bool attached = false;
  int32_t baseZ = 10;

  void create() {
    if (created) return;
    created = true;
    background = makeBlock(kHeaderBackgroundColor);
    separator = makeBlock(kSeparatorColor);
    title = makeLabel();
    title->setFontSize(17);
    title->setFontWeight(renderer::FontWeight::SEMIBOLD);
    title->setColor(kDefaultTitleColor);
    back = makeLabel();
    back->setFontSize(34);
    back->setFontWeight(renderer::FontWeight::REGULAR);
    back->setColor(kDefaultTintColor);
    back->setText("\u2039");
  }

  void attach(const std::shared_ptr<renderer::HybridView>& parent, int32_t z) {
    create();
    baseZ = z;
    if (attached || !parent) return;
    attached = true;
    addChild(parent, background);
    addChild(parent, separator);
    addChild(parent, title);
    addChild(parent, back);
    setZ(background, baseZ);
    setZ(separator, baseZ);
    setZ(title, baseZ + 1);
    setZ(back, baseZ + 1);
  }

  void hide() {
    if (!created) return;
    setHidden(background, true);
    setHidden(separator, true);
    setHidden(title, true);
    setHidden(back, true);
  }

  void layout(double originX, double originY, double width, double topInset, double barHeight, bool show,
              bool showBack, const std::optional<std::string>& titleText,
              const std::optional<double>& tintColor, const std::function<void()>& onBack,
              bool drawBackground = true, bool drawSeparator = true, double contentInset = 0.0) {
    if (!created) return;
    if (!show) {
      hide();
      return;
    }
    const double headerHeight = topInset + contentInset + barHeight;
    if (drawBackground) {
      setHidden(background, false);
      setFrame(background, originX, originY, width, headerHeight);
    } else {
      setHidden(background, true);
    }
    if (drawSeparator) {
      setHidden(separator, false);
      setFrame(separator, originX, originY + headerHeight - 0.5, width, 0.5);
    } else {
      setHidden(separator, true);
    }
    const double barTop = originY + topInset + contentInset;
    title->setColor(tintColor.value_or(kDefaultTitleColor));
    title->setText(titleText.value_or(""));
    setHidden(title, false);
    setFrame(title, originX, barTop, width, barHeight);
    if (showBack) {
      back->setColor(tintColor.value_or(kDefaultTintColor));
      setHidden(back, false);
      setFrame(back, originX, barTop, barHeight, barHeight);
      back->setOnClick(onBack ? onBack : std::function<void()>{});
    } else {
      setHidden(back, true);
      back->setOnClick(std::function<void()>{});
    }
  }
};

struct TabItemChrome {
  std::shared_ptr<renderer::HybridView> hit;
  std::shared_ptr<renderer::HybridImageView> icon;
  std::shared_ptr<renderer::HybridLabel> label;
  std::shared_ptr<renderer::HybridLabel> badge;
  std::shared_ptr<renderer::HybridImageSpec> imageSpec;
  std::shared_ptr<renderer::HybridImageLoaderSpec> imageLoader;
};

struct TabBarChrome {
  std::shared_ptr<renderer::HybridView> bar;
  std::shared_ptr<renderer::HybridView> separator;
  std::vector<TabItemChrome> items;
  bool created = false;
  bool attached = false;

  void create() {
    if (created) return;
    created = true;
    bar = makeBlock(kTabBarBackgroundColor);
    separator = makeBlock(kSeparatorColor);
  }

  void attach(const std::shared_ptr<renderer::HybridView>& parent, int32_t z) {
    create();
    if (attached || !parent) return;
    attached = true;
    addChild(parent, bar);
    addChild(parent, separator);
    setZ(bar, z);
    setZ(separator, z + 1);
  }

  void syncItems(const std::shared_ptr<renderer::HybridView>& parent, size_t count, int32_t z) {
    create();
    if (!parent) return;
    while (items.size() > count) {
      // Removing the hit container from the bar detaches its children too.
      if (items.back().hit) {
        auto node = items.back().hit->viewState() ? items.back().hit->viewState()->node : nullptr;
        auto* nodeApi = api();
        if (nodeApi && node && nodeApi->getParent(node) == (bar ? bar->viewState()->node : nullptr)) {
          nodeApi->removeChild(bar->viewState()->node, node);
        }
      }
      items.pop_back();
    }
    while (items.size() < count) {
      TabItemChrome item;
      item.hit = std::make_shared<renderer::HybridView>(ARKUI_NODE_STACK);
      item.hit->setBackgroundColor(kTabBarBackgroundColor);
      item.icon = std::make_shared<renderer::HybridImageView>();
      item.label = makeLabel();
      item.label->setFontSize(10);
      item.badge = makeLabel();
      item.badge->setFontSize(10);
      item.badge->setFontWeight(renderer::FontWeight::SEMIBOLD);
      item.badge->setColor(0xffffffff);
      item.badge->setBackgroundColor(kBadgeBackgroundColor);
      item.badge->setCornerRadius(9);
      item.badge->setTextAlign(renderer::TextAlignment::CENTER);
      renderer::detail::setInt(item.badge->viewState()->node, NODE_TEXT_VERTICAL_ALIGN,
                               ARKUI_TEXT_VERTICAL_ALIGNMENT_CENTER);
      addChild(item.hit, item.icon);
      addChild(item.hit, item.label);
      addChild(item.hit, item.badge);
      addChild(bar, item.hit);
      setZ(item.hit, z);
      items.push_back(std::move(item));
    }
    for (auto& item : items) {
      if (item.icon) setHidden(item.icon, false);
      if (item.label) setHidden(item.label, false);
      if (item.badge) setHidden(item.badge, true);
    }
  }
};

struct ModalChrome {
  std::shared_ptr<renderer::HybridView> dim;
  std::shared_ptr<renderer::HybridView> sheet;
  std::shared_ptr<renderer::HybridView> grabber;
  std::shared_ptr<renderer::HybridLabel> title;
  bool created = false;
};

} // namespace margelo::nitro::navigation::harmony::chrome
