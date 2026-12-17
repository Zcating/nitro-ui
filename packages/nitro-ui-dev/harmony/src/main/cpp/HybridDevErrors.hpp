#pragma once

#include "HybridDevErrorsSpec.hpp"

#include <optional>
#include <string>

namespace margelo::nitro::dev::harmony {

class HybridDevErrors final : public virtual HybridDevErrorsSpec {
public:
  static void setOnReload(const std::optional<::margelo::nitro::Callback<void()>>& onReload);
  static void configure(const std::string& serverURL);
  static void show(const std::string& message, const std::string& title);
  static void hide();
  static void showBuildError(const std::string& title, const std::string& message);
  static void hideBuildError();
};

} // namespace margelo::nitro::dev::harmony
