#pragma once

#include <optional>
#include <string>

namespace margelo::nitro::dev::harmony {

struct DevBuildError {
  std::string title;
  std::string message;
};

// Trims surrounding whitespace and removes trailing slashes.
std::string normalizeDevServerURL(const std::string& serverURL);
std::string devClientURL(const std::string& serverURL);
std::string devAppURL(const std::string& serverURL);
// Percent-encodes the server URL into one path-safe directory name.
std::string savedBundleKey(const std::string& serverURL);
// Parses the dev server's HTTP 500 JSON body ({title, message}).
std::optional<DevBuildError> parseDevBuildError(const std::string& body);

struct StagedBundle {
  std::string directory;
  std::string clientPath;
  std::string appPath;
};

struct SavedBundleContents {
  std::string client;
  std::string app;
};

// Writes the pair into a new version directory under the saved bundle store.
std::optional<StagedBundle> stageSavedBundle(const std::string& filesDirectory, const std::string& serverURL,
                                             const std::string& client, const std::string& app);
// Makes the staged pair current and removes older versions.
bool publishSavedBundle(const std::string& filesDirectory, const std::string& serverURL, const StagedBundle& bundle);
// Removes a staged pair that never became current.
void discardSavedBundle(const StagedBundle& bundle);
// Reads the current saved pair for the server, if one was published.
std::optional<SavedBundleContents> readSavedBundle(const std::string& filesDirectory, const std::string& serverURL);

} // namespace margelo::nitro::dev::harmony
