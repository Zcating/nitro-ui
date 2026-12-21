#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace margelo::nitro::dev::harmony {

struct DevBuildError {
  std::string title;
  std::string message;
};

struct DevStackFrame {
  std::string name;
  std::string file;
  int line = 0;
  int column = 0;
  bool internal = false;
  std::optional<std::string> editorLocation;
};

struct DevSourceToken {
  std::string text;
  uint32_t light = 0x24292f;
  uint32_t dark = 0xffffff;
};

struct DevSource {
  std::string fileName;
  int line = 0;
  int column = 0;
  std::optional<std::string> editorLocation;
  int firstLine = 1;
  std::string code;
  std::vector<std::vector<DevSourceToken>> tokens;
};

// The dev server's POST /symbolicate response.
struct DevSymbolication {
  std::string message;
  std::vector<DevStackFrame> frames;
  std::optional<DevSource> source;
};

struct SavedBundleEntry {
  std::string serverURL;
  int64_t savedAt = 0;
  uint64_t size = 0;
};

// Trims surrounding whitespace and removes trailing slashes.
std::string normalizeDevServerURL(const std::string& serverURL);
std::string devClientURL(const std::string& serverURL);
std::string devAppURL(const std::string& serverURL);
// Percent-encodes the server URL into one path-safe directory name.
std::string savedBundleKey(const std::string& serverURL);
// Parses the dev server's HTTP 500 JSON body ({title, message}).
std::optional<DevBuildError> parseDevBuildError(const std::string& body);
// Parses the dev server's POST /symbolicate response ({message, frames, source}).
std::optional<DevSymbolication> parseSymbolication(const std::string& body);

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
// Lists servers with a published saved pair, newest first.
std::vector<SavedBundleEntry> listSavedBundles(const std::string& filesDirectory);

} // namespace margelo::nitro::dev::harmony
