#include "HarmonyGlassClasses.hpp"

#include <cmath>
#include <stdexcept>

namespace margelo::nitro::glass::harmony {

using namespace ::margelo::nitro::harmony;

namespace renderer = ::margelo::nitro::renderer::harmony;

// ---------------------------------------------------------------------------
// HybridLiquidGlass
// ---------------------------------------------------------------------------

bool HybridLiquidGlass::getIsSupported() {
  return false;
}

// ---------------------------------------------------------------------------
// HybridNativeLiquidGlassContainerView
// ---------------------------------------------------------------------------

HybridNativeLiquidGlassContainerView::HybridNativeLiquidGlassContainerView()
    : renderer::HybridView(ARKUI_NODE_STACK) {}

std::shared_ptr<HybridNativeLiquidGlassContainerView> HybridNativeLiquidGlassContainerView::constructor() {
  return std::make_shared<HybridNativeLiquidGlassContainerView>();
}

double HybridNativeLiquidGlassContainerView::getSpacing() {
  return _spacing;
}

void HybridNativeLiquidGlassContainerView::setSpacing(double spacing) {
  if (!std::isfinite(spacing)) {
    throw std::runtime_error("LiquidGlassContainerView spacing must be a finite number.");
  }
  _spacing = spacing;
}

// ---------------------------------------------------------------------------
// HybridNativeLiquidGlassView
// ---------------------------------------------------------------------------

HybridNativeLiquidGlassView::HybridNativeLiquidGlassView()
    : renderer::HybridView(ARKUI_NODE_STACK) {}

std::shared_ptr<HybridNativeLiquidGlassView> HybridNativeLiquidGlassView::constructor() {
  return std::make_shared<HybridNativeLiquidGlassView>();
}

LiquidGlassEffect HybridNativeLiquidGlassView::getEffect() {
  return _effect;
}

void HybridNativeLiquidGlassView::setEffect(LiquidGlassEffect effect) {
  _effect = effect;
}

bool HybridNativeLiquidGlassView::getInteractive() {
  return _interactive;
}

void HybridNativeLiquidGlassView::setInteractive(bool interactive) {
  _interactive = interactive;
}

std::optional<double> HybridNativeLiquidGlassView::getTintColor() {
  return _tintColor;
}

void HybridNativeLiquidGlassView::setTintColor(const std::optional<double>& tintColor) {
  _tintColor = tintColor;
  setBackgroundColor(tintColor);
}

LiquidGlassColorScheme HybridNativeLiquidGlassView::getColorScheme() {
  return _colorScheme;
}

void HybridNativeLiquidGlassView::setColorScheme(LiquidGlassColorScheme colorScheme) {
  _colorScheme = colorScheme;
}

bool HybridNativeLiquidGlassView::getAnimated() {
  return _animated;
}

void HybridNativeLiquidGlassView::setAnimated(bool animated) {
  _animated = animated;
}

std::optional<double> HybridNativeLiquidGlassView::getAnimationDuration() {
  return _animationDuration;
}

void HybridNativeLiquidGlassView::setAnimationDuration(const std::optional<double>& animationDuration) {
  if (animationDuration.has_value() && (!std::isfinite(*animationDuration) || *animationDuration < 0)) {
    throw std::runtime_error("LiquidGlassView animationDuration must be a finite non-negative number.");
  }
  _animationDuration = animationDuration;
}

} // namespace margelo::nitro::glass::harmony
