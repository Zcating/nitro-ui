#pragma once

#include <NitroModules/Callback.hpp>

#include <optional>
#include <string>

namespace margelo::nitro::dev::harmony {

using ::margelo::nitro::Callback;

// DevBundles
std::string devGetServerURL();
bool devIsSavedBundle();
bool devHasAppBundle();
void devShowLauncher(const Callback<void(const std::string&, bool)>& onOpen,
                     const std::optional<Callback<void()>>& onClose);
void devOpenAfterRestart(const std::string& serverURL, bool useSavedBundle);
void devHideLauncher();

// DevErrors
void devSetOnReload(const std::optional<Callback<void()>>& onReload);
void devConfigure(const std::string& serverURL);
// Adds a runtime report and shows the compact notification pill; clicking it opens the sheet.
void devShowError(const std::string& message, const std::string& title);
// Adds a load failure report and opens the error sheet immediately.
void devShowLoadError(const std::string& message, const std::string& title);
void devHideErrors();
void devShowBuildError(const std::string& title, const std::string& message);
void devHideBuildError();

// DevLoadingView
void devShowLoading(bool refresh);
void devHideLoading();

// DevMenu
void devSetOnSwitchServer(const std::optional<Callback<void()>>& onSwitchServer);
void devSetConnected(bool connected);
void devToggleMenu();
void devHideMenu();

// DevToast
void devShowToast(const std::string& message, const std::string& symbol,
                  const std::optional<Callback<void()>>& onPress);
void devHideToast();

// Marks the currently evaluated app bundle as loaded. Called by the runtime host after JS evaluation.
void markDevAppLoaded();

// Updates the selected server and cached-bundle flag before a dev bundle is evaluated.
void devPrepareSession(const std::string& serverURL, bool fromCache);
// Seeds the launcher's last-server row with a launch-provided dev server URL.
void devSeedServerURL(const std::string& serverURL);

// Clears runtime-bound callbacks and destroys the ArkUI overlay tree on host stop.
void shutdownDev();

} // namespace margelo::nitro::dev::harmony
