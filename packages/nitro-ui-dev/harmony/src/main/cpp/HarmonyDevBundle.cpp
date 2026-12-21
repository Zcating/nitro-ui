#include "HarmonyDevBundle.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace margelo::nitro::dev::harmony {

namespace {

std::string trimWhitespace(const std::string& value) {
  size_t start = 0;
  while (start < value.size()) {
    const char character = value[start];
    if (character != ' ' && character != '\t' && character != '\r' && character != '\n') break;
    ++start;
  }
  size_t end = value.size();
  while (end > start) {
    const char character = value[end - 1];
    if (character != ' ' && character != '\t' && character != '\r' && character != '\n') break;
    --end;
  }
  return value.substr(start, end - start);
}

bool ensureDirectory(const std::string& path) {
  if (path.empty()) return false;
  struct stat info {};
  if (::stat(path.c_str(), &info) == 0) return S_ISDIR(info.st_mode);
  const auto slash = path.rfind('/');
  if (slash != std::string::npos && slash > 0) {
    if (!ensureDirectory(path.substr(0, slash))) return false;
  }
  if (::mkdir(path.c_str(), 0755) == 0) return true;
  if (errno == EEXIST && ::stat(path.c_str(), &info) == 0) return S_ISDIR(info.st_mode);
  return false;
}

bool writeFile(const std::string& path, const std::string& contents) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
  out.flush();
  return static_cast<bool>(out);
}

bool readFile(const std::string& path, std::string& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return in.eof() || in.good();
}

void removeDirectoryTree(const std::string& path) {
  DIR* directory = ::opendir(path.c_str());
  if (directory == nullptr) {
    ::unlink(path.c_str());
    return;
  }
  while (dirent* entry = ::readdir(directory)) {
    const std::string name = entry->d_name;
    if (name == "." || name == "..") continue;
    const std::string child = path + "/" + name;
    struct stat info {};
    if (::stat(child.c_str(), &info) == 0 && S_ISDIR(info.st_mode)) {
      removeDirectoryTree(child);
    } else {
      ::unlink(child.c_str());
    }
  }
  ::closedir(directory);
  ::rmdir(path.c_str());
}

std::string bundleRoot(const std::string& filesDirectory, const std::string& serverURL) {
  if (filesDirectory.empty()) return {};
  const std::string key = savedBundleKey(serverURL);
  if (key.empty()) return {};
  return filesDirectory + "/nitro-ui-dev-bundles/" + key;
}

std::string nextVersionId() {
  static std::atomic<uint64_t> counter{0};
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  const auto ticks = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
  return std::to_string(ticks) + "-" + std::to_string(counter.fetch_add(1));
}

bool isSafeVersionName(const std::string& version) {
  if (version.empty() || version.size() > 128) return false;
  for (const char character : version) {
    const bool allowed = (character >= '0' && character <= '9') || (character >= 'a' && character <= 'z') ||
                         (character >= 'A' && character <= 'Z') || character == '-' || character == '_';
    if (!allowed) return false;
  }
  return true;
}

int hexValue(char character) {
  if (character >= '0' && character <= '9') return character - '0';
  if (character >= 'a' && character <= 'f') return character - 'a' + 10;
  if (character >= 'A' && character <= 'F') return character - 'A' + 10;
  return -1;
}

void appendUtf8(std::string& out, uint32_t codePoint) {
  if (codePoint <= 0x7F) {
    out.push_back(static_cast<char>(codePoint));
  } else if (codePoint <= 0x7FF) {
    out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
    out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
  } else if (codePoint <= 0xFFFF) {
    out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
    out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
    out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
  }
}

constexpr int kMaxJsonDepth = 32;

struct JsonReader {
  const std::string& text;
  size_t pos = 0;

  void skipWhitespace() {
    while (pos < text.size()) {
      const char character = text[pos];
      if (character != ' ' && character != '\t' && character != '\r' && character != '\n') break;
      ++pos;
    }
  }

  bool consume(char expected) {
    skipWhitespace();
    if (pos < text.size() && text[pos] == expected) {
      ++pos;
      return true;
    }
    return false;
  }

  bool parseHex4(uint32_t& value) {
    if (pos + 4 > text.size()) return false;
    value = 0;
    for (int index = 0; index < 4; ++index) {
      const int digit = hexValue(text[pos++]);
      if (digit < 0) return false;
      value = (value << 4) | static_cast<uint32_t>(digit);
    }
    return true;
  }

  bool parseString(std::string& out) {
    skipWhitespace();
    if (pos >= text.size() || text[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < text.size()) {
      const auto character = static_cast<unsigned char>(text[pos++]);
      if (character == '"') return true;
      if (character < 0x20) return false;
      if (character != '\\') {
        out.push_back(static_cast<char>(character));
        continue;
      }
      if (pos >= text.size()) return false;
      const char escape = text[pos++];
      switch (escape) {
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        case '/': out.push_back('/'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
          uint32_t unit = 0;
          if (!parseHex4(unit)) return false;
          if (unit >= 0xD800 && unit <= 0xDBFF) {
            if (pos + 2 > text.size() || text[pos] != '\\' || text[pos + 1] != 'u') return false;
            pos += 2;
            uint32_t low = 0;
            if (!parseHex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
            unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
          } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
            return false;
          }
          appendUtf8(out, unit);
          break;
        }
        default: return false;
      }
    }
    return false;
  }

  bool skipNumber() {
    if (pos < text.size() && text[pos] == '-') ++pos;
    if (pos >= text.size()) return false;
    if (text[pos] == '0') {
      ++pos;
    } else if (text[pos] >= '1' && text[pos] <= '9') {
      while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
    } else {
      return false;
    }
    if (pos < text.size() && text[pos] == '.') {
      ++pos;
      if (pos >= text.size() || text[pos] < '0' || text[pos] > '9') return false;
      while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
    }
    if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
      ++pos;
      if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) ++pos;
      if (pos >= text.size() || text[pos] < '0' || text[pos] > '9') return false;
      while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
    }
    return true;
  }

  bool skipValue(int depth = 0) {
    if (depth > kMaxJsonDepth) return false;
    skipWhitespace();
    if (pos >= text.size()) return false;
    const char character = text[pos];
    if (character == '"') {
      std::string ignored;
      return parseString(ignored);
    }
    if (character == '{') {
      ++pos;
      skipWhitespace();
      if (pos < text.size() && text[pos] == '}') {
        ++pos;
        return true;
      }
      for (;;) {
        std::string key;
        if (!parseString(key)) return false;
        if (!consume(':')) return false;
        if (!skipValue(depth + 1)) return false;
        skipWhitespace();
        if (pos < text.size() && text[pos] == ',') {
          ++pos;
          continue;
        }
        if (pos < text.size() && text[pos] == '}') {
          ++pos;
          return true;
        }
        return false;
      }
    }
    if (character == '[') {
      ++pos;
      skipWhitespace();
      if (pos < text.size() && text[pos] == ']') {
        ++pos;
        return true;
      }
      for (;;) {
        if (!skipValue(depth + 1)) return false;
        skipWhitespace();
        if (pos < text.size() && text[pos] == ',') {
          ++pos;
          continue;
        }
        if (pos < text.size() && text[pos] == ']') {
          ++pos;
          return true;
        }
        return false;
      }
    }
    if (text.compare(pos, 4, "true") == 0) {
      pos += 4;
      return true;
    }
    if (text.compare(pos, 5, "false") == 0) {
      pos += 5;
      return true;
    }
    if (text.compare(pos, 4, "null") == 0) {
      pos += 4;
      return true;
    }
    return skipNumber();
  }
};

} // namespace

std::string normalizeDevServerURL(const std::string& serverURL) {
  std::string value = trimWhitespace(serverURL);
  while (!value.empty() && value.back() == '/') value.pop_back();
  return value;
}

std::string devClientURL(const std::string& serverURL) {
  return normalizeDevServerURL(serverURL) + "/client.js";
}

std::string devAppURL(const std::string& serverURL) {
  return normalizeDevServerURL(serverURL) + "/app.js?platform=harmony";
}

std::string savedBundleKey(const std::string& serverURL) {
  const std::string value = normalizeDevServerURL(serverURL);
  if (value.empty()) return {};
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string encoded;
  encoded.reserve(value.size() * 3);
  for (const unsigned char byte : value) {
    if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9')) {
      encoded.push_back(static_cast<char>(byte));
    } else {
      encoded.push_back('%');
      encoded.push_back(kHex[byte >> 4]);
      encoded.push_back(kHex[byte & 0x0F]);
    }
  }
  if (encoded.size() <= 180) return encoded;
  uint64_t hash = 1469598103934665603ULL;
  for (const unsigned char byte : value) {
    hash ^= byte;
    hash *= 1099511628211ULL;
  }
  char suffix[24];
  std::snprintf(suffix, sizeof(suffix), "-%016llx", static_cast<unsigned long long>(hash));
  return encoded.substr(0, 180) + suffix;
}

std::optional<DevBuildError> parseDevBuildError(const std::string& body) {
  JsonReader reader{body};
  if (!reader.consume('{')) return std::nullopt;
  reader.skipWhitespace();
  if (reader.pos < body.size() && body[reader.pos] == '}') return std::nullopt;
  std::optional<std::string> title;
  std::optional<std::string> message;
  for (;;) {
    std::string key;
    if (!reader.parseString(key)) return std::nullopt;
    if (!reader.consume(':')) return std::nullopt;
    if (key == "title" || key == "message") {
      std::string value;
      if (!reader.parseString(value)) return std::nullopt;
      if (key == "title") title = std::move(value);
      else message = std::move(value);
    } else if (!reader.skipValue()) {
      return std::nullopt;
    }
    reader.skipWhitespace();
    if (reader.pos >= body.size()) return std::nullopt;
    if (body[reader.pos] == ',') {
      ++reader.pos;
      continue;
    }
    if (body[reader.pos] == '}') {
      ++reader.pos;
      break;
    }
    return std::nullopt;
  }
  if (!title.has_value() || !message.has_value()) return std::nullopt;
  return DevBuildError{std::move(*title), std::move(*message)};
}

std::optional<StagedBundle> stageSavedBundle(const std::string& filesDirectory, const std::string& serverURL,
                                             const std::string& client, const std::string& app) {
  const std::string root = bundleRoot(filesDirectory, serverURL);
  if (root.empty()) return std::nullopt;
  const std::string version = nextVersionId();
  const std::string directory = root + "/" + version;
  if (!ensureDirectory(directory)) return std::nullopt;
  StagedBundle staged{directory, directory + "/client.js", directory + "/app.js"};
  if (!writeFile(staged.clientPath, client) || !writeFile(staged.appPath, app)) {
    discardSavedBundle(staged);
    return std::nullopt;
  }
  return staged;
}

bool publishSavedBundle(const std::string& filesDirectory, const std::string& serverURL, const StagedBundle& bundle) {
  const std::string root = bundleRoot(filesDirectory, serverURL);
  if (root.empty() || bundle.directory.size() <= root.size() + 1 ||
      bundle.directory.compare(0, root.size(), root) != 0 || bundle.directory[root.size()] != '/') {
    return false;
  }
  const std::string version = bundle.directory.substr(root.size() + 1);
  if (!isSafeVersionName(version)) return false;
  std::string previous;
  if (readFile(root + "/current", previous)) previous = trimWhitespace(previous);
  const std::string temporary = root + "/current.tmp";
  if (!writeFile(temporary, version)) return false;
  if (::rename(temporary.c_str(), (root + "/current").c_str()) != 0) {
    ::unlink(temporary.c_str());
    return false;
  }
  DIR* directory = ::opendir(root.c_str());
  if (directory == nullptr) return true;
  while (dirent* entry = ::readdir(directory)) {
    const std::string name = entry->d_name;
    if (name == "." || name == ".." || name == "current" || name == "current.tmp") continue;
    if (name == version || (!previous.empty() && name == previous)) continue;
    const std::string child = root + "/" + name;
    struct stat info {};
    if (::stat(child.c_str(), &info) == 0 && S_ISDIR(info.st_mode)) removeDirectoryTree(child);
  }
  ::closedir(directory);
  return true;
}

void discardSavedBundle(const StagedBundle& bundle) {
  ::unlink(bundle.clientPath.c_str());
  ::unlink(bundle.appPath.c_str());
  ::rmdir(bundle.directory.c_str());
}

std::optional<SavedBundleContents> readSavedBundle(const std::string& filesDirectory, const std::string& serverURL) {
  const std::string root = bundleRoot(filesDirectory, serverURL);
  if (root.empty()) return std::nullopt;
  std::string version;
  if (!readFile(root + "/current", version)) return std::nullopt;
  version = trimWhitespace(version);
  if (!isSafeVersionName(version)) return std::nullopt;
  const std::string directory = root + "/" + version;
  SavedBundleContents contents;
  if (!readFile(directory + "/client.js", contents.client) || !readFile(directory + "/app.js", contents.app)) {
    return std::nullopt;
  }
  if (contents.client.empty() || contents.app.empty()) return std::nullopt;
  return contents;
}

} // namespace margelo::nitro::dev::harmony
