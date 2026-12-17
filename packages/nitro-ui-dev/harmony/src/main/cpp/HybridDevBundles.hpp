#pragma once

#include "HybridDevBundlesSpec.hpp"

#include <optional>
#include <string>

namespace margelo::nitro::dev::harmony {

class HybridDevBundles final : public virtual HybridDevBundlesSpec {
public:
  static std::string getServerURL();
  static bool isSavedBundle();
  static bool hasAppBundle();
  static void showLauncher(const ::margelo::nitro::Callback<void(const std::string& serverURL, bool useSavedBundle)>& onOpen,
                           const std::optional<::margelo::nitro::Callback<void()>>& onClose);
  static void openAfterRestart(const std::string& serverURL, bool useSavedBundle);
  static void hideLauncher();
};

} // namespace margelo::nitro::dev::harmony
