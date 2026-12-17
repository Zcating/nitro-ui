#pragma once

#include "HybridDevToastSpec.hpp"

#include <optional>
#include <string>

namespace margelo::nitro::dev::harmony {

class HybridDevToast final : public virtual HybridDevToastSpec {
public:
  static void show(const std::string& message, const std::string& symbol,
                   const std::optional<::margelo::nitro::Callback<void()>>& onPress);
  static void hide();
};

} // namespace margelo::nitro::dev::harmony
