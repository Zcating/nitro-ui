#pragma once

#include "HybridDevLoadingViewSpec.hpp"

namespace margelo::nitro::dev::harmony {

class HybridDevLoadingView final : public virtual HybridDevLoadingViewSpec {
public:
  static void showReload();
  static void showRefresh();
  static void hide();
};

} // namespace margelo::nitro::dev::harmony
