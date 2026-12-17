#pragma once

#include "HybridDevMenuSpec.hpp"

#include <optional>

namespace margelo::nitro::dev::harmony {

class HybridDevMenu final : public virtual HybridDevMenuSpec {
public:
  static void setOnSwitchServer(const std::optional<::margelo::nitro::Callback<void()>>& onSwitchServer);
  static void setConnected(bool isConnected);
  static void toggle();
  static void hide();
};

} // namespace margelo::nitro::dev::harmony
