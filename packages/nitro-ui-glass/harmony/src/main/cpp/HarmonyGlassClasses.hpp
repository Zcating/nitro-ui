#pragma once

#include <memory>
#include <optional>

#include "NitroHarmonyTypes.hpp"
#include "NitroGlassTypes.hpp"

#include "HybridLiquidGlassSpec.hpp"
#include "HybridNativeLiquidGlassContainerViewSpec.hpp"
#include "HybridNativeLiquidGlassViewSpec.hpp"

#include "HarmonyRendererClasses.hpp"

namespace margelo::nitro::glass::harmony {

using namespace ::margelo::nitro::harmony;
using ::margelo::nitro::harmony::Callback;
using ::margelo::nitro::harmony::Promise;
using ::margelo::nitro::harmony::ArrayBuffer;
using ::margelo::nitro::harmony::AnyJSON;
using ::margelo::nitro::harmony::NullType;

namespace renderer = ::margelo::nitro::renderer::harmony;

class HybridLiquidGlass final {
public:
  NITRO_HARMONY_STATIC_CLASS_MEMBERS("glass.LiquidGlass")
  static bool getIsSupported();
};

class HybridNativeLiquidGlassContainerView final
    : public virtual HybridNativeLiquidGlassContainerViewSpec,
      public virtual renderer::HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridNativeLiquidGlassContainerView, "glass.NativeLiquidGlassContainerView", renderer::HybridView::Class)

  HybridNativeLiquidGlassContainerView();
  ~HybridNativeLiquidGlassContainerView() override = default;

  static std::shared_ptr<HybridNativeLiquidGlassContainerView> constructor();

  double getSpacing() override;
  void setSpacing(double spacing) override;

private:
  double _spacing = 0.0;
};

class HybridNativeLiquidGlassView final
    : public virtual HybridNativeLiquidGlassViewSpec,
      public virtual renderer::HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridNativeLiquidGlassView, "glass.NativeLiquidGlassView", renderer::HybridView::Class)

  HybridNativeLiquidGlassView();
  ~HybridNativeLiquidGlassView() override = default;

  static std::shared_ptr<HybridNativeLiquidGlassView> constructor();

  LiquidGlassEffect getEffect() override;
  void setEffect(LiquidGlassEffect effect) override;
  bool getInteractive() override;
  void setInteractive(bool interactive) override;
  std::optional<double> getTintColor() override;
  void setTintColor(const std::optional<double>& tintColor) override;
  LiquidGlassColorScheme getColorScheme() override;
  void setColorScheme(LiquidGlassColorScheme colorScheme) override;
  bool getAnimated() override;
  void setAnimated(bool animated) override;
  std::optional<double> getAnimationDuration() override;
  void setAnimationDuration(const std::optional<double>& animationDuration) override;

private:
  LiquidGlassEffect _effect = LiquidGlassEffect::REGULAR;
  bool _interactive = true;
  std::optional<double> _tintColor;
  LiquidGlassColorScheme _colorScheme = LiquidGlassColorScheme::SYSTEM;
  bool _animated = true;
  std::optional<double> _animationDuration;
};

} // namespace margelo::nitro::glass::harmony
