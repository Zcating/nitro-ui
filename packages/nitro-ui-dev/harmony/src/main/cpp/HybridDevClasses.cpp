#include "HarmonyDevSupport.hpp"

#include "HybridDevBundles.hpp"
#include "HybridDevErrors.hpp"
#include "HybridDevLoadingView.hpp"
#include "HybridDevMenu.hpp"
#include "HybridDevToast.hpp"

namespace margelo::nitro::dev::harmony {

std::string HybridDevBundles::getServerURL() {
  return devGetServerURL();
}

bool HybridDevBundles::isSavedBundle() {
  return devIsSavedBundle();
}

bool HybridDevBundles::hasAppBundle() {
  return devHasAppBundle();
}

void HybridDevBundles::showLauncher(
    const ::margelo::nitro::Callback<void(const std::string& serverURL, bool useSavedBundle)>& onOpen,
    const std::optional<::margelo::nitro::Callback<void()>>& onClose) {
  devShowLauncher(onOpen, onClose);
}

void HybridDevBundles::openAfterRestart(const std::string& serverURL, bool useSavedBundle) {
  devOpenAfterRestart(serverURL, useSavedBundle);
}

void HybridDevBundles::hideLauncher() {
  devHideLauncher();
}

void HybridDevErrors::setOnReload(const std::optional<::margelo::nitro::Callback<void()>>& onReload) {
  devSetOnReload(onReload);
}

void HybridDevErrors::configure(const std::string& serverURL) {
  devConfigure(serverURL);
}

void HybridDevErrors::show(const std::string& message, const std::string& title) {
  devShowError(message, title);
}

void HybridDevErrors::hide() {
  devHideErrors();
}

void HybridDevErrors::showBuildError(const std::string& title, const std::string& message) {
  devShowBuildError(title, message);
}

void HybridDevErrors::hideBuildError() {
  devHideBuildError();
}

void HybridDevLoadingView::showReload() {
  devShowLoading(false);
}

void HybridDevLoadingView::showRefresh() {
  devShowLoading(true);
}

void HybridDevLoadingView::hide() {
  devHideLoading();
}

void HybridDevMenu::setOnSwitchServer(
    const std::optional<::margelo::nitro::Callback<void()>>& onSwitchServer) {
  devSetOnSwitchServer(onSwitchServer);
}

void HybridDevMenu::setConnected(bool isConnected) {
  devSetConnected(isConnected);
}

void HybridDevMenu::toggle() {
  devToggleMenu();
}

void HybridDevMenu::hide() {
  devHideMenu();
}

void HybridDevToast::show(const std::string& message, const std::string& symbol,
                          const std::optional<::margelo::nitro::Callback<void()>>& onPress) {
  devShowToast(message, symbol, onPress);
}

void HybridDevToast::hide() {
  devHideToast();
}

} // namespace margelo::nitro::dev::harmony
