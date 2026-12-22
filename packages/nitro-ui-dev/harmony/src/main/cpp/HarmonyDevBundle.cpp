#include "HarmonyDevBundle.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <algorithm>
#include <climits>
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

  bool parseInt64(int64_t& value) {
    skipWhitespace();
    const bool negative = pos < text.size() && text[pos] == '-';
    if (negative) ++pos;
    if (pos >= text.size() || text[pos] < '0' || text[pos] > '9') return false;
    int64_t result = 0;
    while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
      const int digit = text[pos] - '0';
      if (result > (INT64_MAX - digit) / 10) return false;
      result = result * 10 + digit;
      ++pos;
    }
    value = negative ? -result : result;
    return true;
  }

  bool parseNullableString(std::optional<std::string>& out) {
    skipWhitespace();
    if (text.compare(pos, 4, "null") == 0) {
      pos += 4;
      out.reset();
      return true;
    }
    std::string value;
    if (!parseString(value)) return false;
    out = std::move(value);
    return true;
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

constexpr size_t kMaxSymbolicationFrames = 2048;
constexpr size_t kMaxSourceLines = 512;
constexpr size_t kMaxTokensPerLine = 4096;

bool parseIntField(JsonReader& reader, int& out) {
  int64_t value = 0;
  if (!reader.parseInt64(value)) return false;
  if (value < INT_MIN || value > INT_MAX) return false;
  out = static_cast<int>(value);
  return true;
}

bool parseFrame(JsonReader& reader, DevStackFrame& frame) {
  if (!reader.consume('{')) return false;
  reader.skipWhitespace();
  if (reader.pos < reader.text.size() && reader.text[reader.pos] == '}') {
    ++reader.pos;
    return true;
  }
  for (;;) {
    std::string key;
    if (!reader.parseString(key)) return false;
    if (!reader.consume(':')) return false;
    if (key == "name") {
      if (!reader.parseString(frame.name)) return false;
    } else if (key == "file") {
      if (!reader.parseString(frame.file)) return false;
    } else if (key == "line") {
      if (!parseIntField(reader, frame.line)) return false;
    } else if (key == "column") {
      if (!parseIntField(reader, frame.column)) return false;
    } else if (key == "internal") {
      reader.skipWhitespace();
      if (reader.text.compare(reader.pos, 4, "true") == 0) {
        reader.pos += 4;
        frame.internal = true;
      } else if (reader.text.compare(reader.pos, 5, "false") == 0) {
        reader.pos += 5;
        frame.internal = false;
      } else {
        return false;
      }
    } else if (key == "editorLocation") {
      if (!reader.parseNullableString(frame.editorLocation)) return false;
    } else if (!reader.skipValue()) {
      return false;
    }
    reader.skipWhitespace();
    if (reader.pos >= reader.text.size()) return false;
    if (reader.text[reader.pos] == ',') {
      ++reader.pos;
      continue;
    }
    if (reader.text[reader.pos] == '}') {
      ++reader.pos;
      return true;
    }
    return false;
  }
}

bool parseFrames(JsonReader& reader, std::vector<DevStackFrame>& frames) {
  if (!reader.consume('[')) return false;
  reader.skipWhitespace();
  if (reader.pos < reader.text.size() && reader.text[reader.pos] == ']') {
    ++reader.pos;
    return true;
  }
  for (;;) {
    if (frames.size() >= kMaxSymbolicationFrames) return false;
    DevStackFrame frame;
    if (!parseFrame(reader, frame)) return false;
    frames.push_back(std::move(frame));
    reader.skipWhitespace();
    if (reader.pos >= reader.text.size()) return false;
    if (reader.text[reader.pos] == ',') {
      ++reader.pos;
      continue;
    }
    if (reader.text[reader.pos] == ']') {
      ++reader.pos;
      return true;
    }
    return false;
  }
}

bool parseToken(JsonReader& reader, DevSourceToken& token) {
  if (!reader.consume('{')) return false;
  reader.skipWhitespace();
  if (reader.pos < reader.text.size() && reader.text[reader.pos] == '}') {
    ++reader.pos;
    return true;
  }
  for (;;) {
    std::string key;
    if (!reader.parseString(key)) return false;
    if (!reader.consume(':')) return false;
    if (key == "text") {
      if (!reader.parseString(token.text)) return false;
    } else if (key == "light") {
      int value = 0;
      if (!parseIntField(reader, value)) return false;
      token.light = static_cast<uint32_t>(value) & 0xFFFFFFu;
    } else if (key == "dark") {
      int value = 0;
      if (!parseIntField(reader, value)) return false;
      token.dark = static_cast<uint32_t>(value) & 0xFFFFFFu;
    } else if (!reader.skipValue()) {
      return false;
    }
    reader.skipWhitespace();
    if (reader.pos >= reader.text.size()) return false;
    if (reader.text[reader.pos] == ',') {
      ++reader.pos;
      continue;
    }
    if (reader.text[reader.pos] == '}') {
      ++reader.pos;
      return true;
    }
    return false;
  }
}

bool parseTokenLines(JsonReader& reader, std::vector<std::vector<DevSourceToken>>& lines) {
  if (!reader.consume('[')) return false;
  reader.skipWhitespace();
  if (reader.pos < reader.text.size() && reader.text[reader.pos] == ']') {
    ++reader.pos;
    return true;
  }
  for (;;) {
    if (lines.size() >= kMaxSourceLines) return false;
    std::vector<DevSourceToken> line;
    if (!reader.consume('[')) return false;
    reader.skipWhitespace();
    if (reader.pos < reader.text.size() && reader.text[reader.pos] == ']') {
      ++reader.pos;
    } else {
      for (;;) {
        if (line.size() >= kMaxTokensPerLine) return false;
        DevSourceToken token;
        if (!parseToken(reader, token)) return false;
        line.push_back(std::move(token));
        reader.skipWhitespace();
        if (reader.pos >= reader.text.size()) return false;
        if (reader.text[reader.pos] == ',') {
          ++reader.pos;
          continue;
        }
        if (reader.text[reader.pos] == ']') {
          ++reader.pos;
          break;
        }
        return false;
      }
    }
    lines.push_back(std::move(line));
    reader.skipWhitespace();
    if (reader.pos >= reader.text.size()) return false;
    if (reader.text[reader.pos] == ',') {
      ++reader.pos;
      continue;
    }
    if (reader.text[reader.pos] == ']') {
      ++reader.pos;
      return true;
    }
    return false;
  }
}

bool parseSource(JsonReader& reader, std::optional<DevSource>& out) {
  reader.skipWhitespace();
  if (reader.text.compare(reader.pos, 4, "null") == 0) {
    reader.pos += 4;
    out.reset();
    return true;
  }
  if (!reader.consume('{')) return false;
  DevSource source;
  bool hasFileName = false;
  bool hasCode = false;
  bool hasFirstLine = false;
  reader.skipWhitespace();
  if (reader.pos < reader.text.size() && reader.text[reader.pos] == '}') {
    ++reader.pos;
    return false;
  }
  for (;;) {
    std::string key;
    if (!reader.parseString(key)) return false;
    if (!reader.consume(':')) return false;
    if (key == "fileName") {
      if (!reader.parseString(source.fileName)) return false;
      hasFileName = true;
    } else if (key == "line") {
      if (!parseIntField(reader, source.line)) return false;
    } else if (key == "column") {
      if (!parseIntField(reader, source.column)) return false;
    } else if (key == "editorLocation") {
      if (!reader.parseNullableString(source.editorLocation)) return false;
    } else if (key == "firstLine") {
      if (!parseIntField(reader, source.firstLine)) return false;
      hasFirstLine = true;
    } else if (key == "code") {
      if (!reader.parseString(source.code)) return false;
      hasCode = true;
    } else if (key == "excerpt") {
      std::string excerpt;
      if (!reader.parseString(excerpt)) return false;
      if (!hasCode) source.code = std::move(excerpt);
    } else if (key == "tokens") {
      if (!parseTokenLines(reader, source.tokens)) return false;
    } else if (!reader.skipValue()) {
      return false;
    }
    reader.skipWhitespace();
    if (reader.pos >= reader.text.size()) return false;
    if (reader.text[reader.pos] == ',') {
      ++reader.pos;
      continue;
    }
    if (reader.text[reader.pos] == '}') {
      ++reader.pos;
      break;
    }
    return false;
  }
  if (!hasFileName || source.fileName.empty()) return false;
  if (!hasCode && source.tokens.empty()) return false;
  if (!hasFirstLine || source.firstLine <= 0) source.firstLine = 1;
  if (source.code.empty() && !source.tokens.empty()) {
    for (const auto& line : source.tokens) {
      for (const auto& token : line) source.code += token.text;
      source.code += "\n";
    }
  }
  out = std::move(source);
  return true;
}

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

std::optional<DevSymbolication> parseSymbolication(const std::string& body) {
  JsonReader reader{body};
  if (!reader.consume('{')) return std::nullopt;
  reader.skipWhitespace();
  if (reader.pos < body.size() && body[reader.pos] == '}') return std::nullopt;
  DevSymbolication result;
  bool hasMessage = false;
  bool hasFrames = false;
  for (;;) {
    std::string key;
    if (!reader.parseString(key)) return std::nullopt;
    if (!reader.consume(':')) return std::nullopt;
    if (key == "message") {
      if (!reader.parseString(result.message)) return std::nullopt;
      hasMessage = true;
    } else if (key == "frames") {
      if (!parseFrames(reader, result.frames)) return std::nullopt;
      hasFrames = true;
    } else if (key == "source") {
      if (!parseSource(reader, result.source)) return std::nullopt;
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
  if (!hasMessage || !hasFrames) return std::nullopt;
  return result;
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
  // Keep the full server URL beside the key so a later launcher list can show it
  // even when the key was truncated to 180 characters plus an FNV suffix.
  writeFile(root + "/url.txt", normalizeDevServerURL(serverURL));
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

namespace {

bool isValidSavedServerURL(const std::string& url) {
  if (url.empty()) return false;
  if (url.compare(0, 7, "http://") != 0 && url.compare(0, 8, "https://") != 0) return false;
  for (const unsigned char character : url) {
    if (character <= 0x20 || character == 0x7f) return false;
  }
  return url.size() > (url.compare(0, 7, "http://") == 0 ? 7 : 8);
}

// savedBundleKey encodes long URLs as the first 180 encoded characters plus
// "-<16 lowercase hex digits>"; such names cannot be decoded back to a URL.
bool looksTruncatedBundleKey(const std::string& name) {
  if (name.size() != 197 || name[180] != '-') return false;
  for (size_t index = 181; index < name.size(); ++index) {
    const char character = name[index];
    if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f'))) return false;
  }
  return true;
}

std::optional<std::string> decodeBundleKey(const std::string& name) {
  if (looksTruncatedBundleKey(name)) return std::nullopt;
  std::string decoded;
  decoded.reserve(name.size());
  for (size_t index = 0; index < name.size(); ++index) {
    const char character = name[index];
    if (character != '%') {
      decoded.push_back(character);
      continue;
    }
    if (index + 2 >= name.size()) return std::nullopt;
    const int high = hexValue(name[index + 1]);
    const int low = hexValue(name[index + 2]);
    if (high < 0 || low < 0) return std::nullopt;
    decoded.push_back(static_cast<char>((high << 4) | low));
    index += 2;
  }
  if (!isValidSavedServerURL(decoded)) return std::nullopt;
  return decoded;
}

} // namespace

std::vector<SavedBundleEntry> listSavedBundles(const std::string& filesDirectory) {
  std::vector<SavedBundleEntry> entries;
  if (filesDirectory.empty()) return entries;
  const std::string base = filesDirectory + "/nitro-ui-dev-bundles";
  DIR* directory = ::opendir(base.c_str());
  if (directory == nullptr) return entries;
  while (dirent* entry = ::readdir(directory)) {
    const std::string name = entry->d_name;
    if (name == "." || name == "..") continue;
    const std::string root = base + "/" + name;
    struct stat rootInfo {};
    if (::stat(root.c_str(), &rootInfo) != 0 || !S_ISDIR(rootInfo.st_mode)) continue;
    std::string serverURL;
    if (!readFile(root + "/url.txt", serverURL)) {
      const std::optional<std::string> decoded = decodeBundleKey(name);
      if (!decoded.has_value()) continue;
      serverURL = *decoded;
    }
    serverURL = trimWhitespace(serverURL);
    while (!serverURL.empty() && serverURL.back() == '/') serverURL.pop_back();
    if (!isValidSavedServerURL(serverURL)) continue;
    std::string version;
    if (!readFile(root + "/current", version)) continue;
    version = trimWhitespace(version);
    if (!isSafeVersionName(version)) continue;
    const std::string directoryPath = root + "/" + version;
    struct stat appInfo {};
    struct stat clientInfo {};
    if (::stat((directoryPath + "/app.js").c_str(), &appInfo) != 0 || !S_ISREG(appInfo.st_mode)) continue;
    if (::stat((directoryPath + "/client.js").c_str(), &clientInfo) != 0 || !S_ISREG(clientInfo.st_mode)) continue;
    SavedBundleEntry item;
    item.serverURL = serverURL;
    item.savedAt = static_cast<int64_t>(appInfo.st_mtime) * 1000;
    item.size = static_cast<uint64_t>(appInfo.st_size > 0 ? appInfo.st_size : 0) +
                static_cast<uint64_t>(clientInfo.st_size > 0 ? clientInfo.st_size : 0);
    entries.push_back(std::move(item));
  }
  ::closedir(directory);
  std::sort(entries.begin(), entries.end(),
            [](const SavedBundleEntry& left, const SavedBundleEntry& right) { return left.savedAt > right.savedAt; });
  return entries;
}

} // namespace margelo::nitro::dev::harmony
