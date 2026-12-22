#pragma once

#include <string>

namespace margelo::nitro::dev::harmony {

struct DevDownload {
  int status = 0;
  std::string body;
};

// Performs a synchronous GET without throwing for non-2xx responses.
DevDownload download(const std::string& url, int timeoutMs);

// Enters dev mode from NitroUI.start when devServerURL is set: installs the
// reload handler, seeds the last server and shows the dev launcher.
void startDevMode(const std::string& initialServerURL);

// Invalidates in-flight loads and detaches the reload handler on host shutdown.
void shutdownDevServer();

// Reload handler installed on the runtime host for Application.reloadRuntime().
bool reloadDevSession();

} // namespace margelo::nitro::dev::harmony
