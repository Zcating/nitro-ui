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

using ::margelo::nitro::AnyJSON;
using ::margelo::nitro::ArrayBuffer;
using ::margelo::nitro::Callback;
using ::margelo::nitro::NullType;
using ::margelo::nitro::Promise;

namespace renderer = ::margelo::nitro::renderer::harmony;

class HybridLiquidGlass final {
public:
  static bool getIsSupported();
};

class HybridNativeLiquidGlassContainerView final
    : public virtual HybridNativeLiquidGlassContainerViewSpec,
      public virtual renderer::HybridView {
public:
  const std::shared_ptr<const ::margelo::nitro::HybridClass>& getHybridClass() override {
    return HybridNativeLiquidGlassContainerViewSpec::Class::get();
  }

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
  const std::shared_ptr<const ::margelo::nitro::HybridClass>& getHybridClass() override {
    return HybridNativeLiquidGlassViewSpec::Class::get();
  }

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
