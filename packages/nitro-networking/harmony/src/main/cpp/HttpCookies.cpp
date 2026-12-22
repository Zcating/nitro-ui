#include "HttpCookies.hpp"

#include <arpa/inet.h>

#if defined(NITRO_UI_OHOS)
#include "HarmonyPlatform.hpp"
#endif

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <sstream>
#include <string_view>
#include <unordered_map>

namespace margelo::nitro::networking::harmony::http {

extern const char kPublicSuffixListData[];
extern const unsigned int kPublicSuffixListLen;

namespace {

  std::string lowerAscii(std::string value) {
    for (char& character : value) {
      character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return value;
  }

  std::string trim(std::string value) {
    size_t start = 0;
    while (start < value.size() && (value[start] == ' ' || value[start] == '\t' || value[start] == '\r' ||
                                    value[start] == '\n')) {
      ++start;
    }
    size_t end = value.size();
    while (end > start && (value[end - 1] == ' ' || value[end - 1] == '\t' || value[end - 1] == '\r' ||
                           value[end - 1] == '\n')) {
      --end;
    }
    return value.substr(start, end - start);
  }

  bool endsWith(const std::string& value, const std::string& suffix) {
    return value.size() >= suffix.size() &&
           value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
  }

  bool isIpHost(const std::string& host) {
    in_addr ipv4{};
    if (inet_pton(AF_INET, host.c_str(), &ipv4) == 1) return true;
    in6_addr ipv6{};
    return inet_pton(AF_INET6, host.c_str(), &ipv6) == 1;
  }

  std::string normalizeHost(std::string host) {
    host = lowerAscii(trim(std::move(host)));
    if (host.size() >= 2 && host.front() == '[' && host.back() == ']') {
      host = host.substr(1, host.size() - 2);
    }
    while (!host.empty() && host.back() == '.') host.pop_back();
    return host;
  }

  std::string pathWithoutQuery(const std::string& target) {
    const auto end = target.find_first_of("?#");
    return end == std::string::npos ? target : target.substr(0, end);
  }

  std::string defaultCookiePath(const std::string& target) {
    const std::string path = pathWithoutQuery(target);
    if (path.empty() || path[0] != '/') return "/";
    const auto slash = path.rfind('/');
    if (slash == std::string::npos || slash == 0) return "/";
    return path.substr(0, slash);
  }

  bool pathMatches(const std::string& cookiePath, const std::string& requestPath) {
    if (requestPath == cookiePath) return true;
    if (requestPath.size() <= cookiePath.size()) return false;
    if (requestPath.compare(0, cookiePath.size(), cookiePath) != 0) return false;
    if (cookiePath.back() == '/') return true;
    return requestPath[cookiePath.size()] == '/';
  }

  bool isCookieName(const std::string& name) {
    if (name.empty()) return false;
    for (const unsigned char character : name) {
      if (character <= 0x20 || character >= 0x7F) return false;
      switch (character) {
        case '(':
        case ')':
        case '<':
        case '>':
        case '@':
        case ',':
        case ';':
        case ':':
        case '\\':
        case '"':
        case '/':
        case '[':
        case ']':
        case '?':
        case '=':
        case '{':
        case '}':
          return false;
        default:
          break;
      }
    }
    return true;
  }

  bool isCookieValue(const std::string& value) {
    for (const unsigned char character : value) {
      if (character < 0x20 || character == 0x7F) return false;
    }
    return true;
  }

  bool isCookieDomain(const std::string& domain) {
    if (domain.empty()) return false;
    for (const unsigned char character : domain) {
      if (std::isalnum(character) == 0 && character != '-' && character != '_' && character != '.') return false;
    }
    if (domain.front() == '.' || domain.back() == '.') return false;
    if (domain.find("..") != std::string::npos) return false;
    return true;
  }

  bool domainMatchesRequest(const std::string& host, const std::string& domain) {
    if (host == domain) return true;
    if (isIpHost(host) || isIpHost(domain)) return false;
    return host.size() > domain.size() && endsWith(host, "." + domain);
  }

  bool parseTimeOfDay(const std::string& text, int& hour, int& minute, int& second) {
    if (text.size() != 8 || text[2] != ':' || text[5] != ':') return false;
    auto twoDigits = [&](size_t offset, int& value) {
      if (text[offset] < '0' || text[offset] > '9' || text[offset + 1] < '0' || text[offset + 1] > '9') {
        return false;
      }
      value = (text[offset] - '0') * 10 + (text[offset + 1] - '0');
      return true;
    };
    if (!twoDigits(0, hour) || !twoDigits(3, minute) || !twoDigits(6, second)) return false;
    return hour <= 23 && minute <= 59 && second <= 60;
  }

  bool parseDigits(const std::string& text, int& value) {
    if (text.empty() || text.size() > 4) return false;
    value = 0;
    for (const char character : text) {
      if (character < '0' || character > '9') return false;
      value = value * 10 + (character - '0');
    }
    return true;
  }

  int monthNumber(std::string month) {
    static constexpr const char* names[] = {"jan", "feb", "mar", "apr", "may", "jun",
                                            "jul", "aug", "sep", "oct", "nov", "dec"};
    month = lowerAscii(std::move(month));
    for (int index = 0; index < 12; ++index) {
      if (month == names[index]) return index + 1;
    }
    return 0;
  }

  bool isLeapYear(int year) {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  }

  int daysInMonth(int year, int month) {
    static constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) return 0;
    if (month == 2 && isLeapYear(year)) return 29;
    return days[month - 1];
  }

  // Days since 1970-01-01 for a proleptic Gregorian date.
  int64_t daysFromCivil(int year, int month, int day) {
    year -= month <= 2 ? 1 : 0;
    const int64_t era = (year >= 0 ? year : year - 399) / 400;
    const int64_t yearOfEra = year - era * 400;
    const int64_t dayOfYear =
        (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const int64_t dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return era * 146097 + dayOfEra - 719468;
  }

  bool makeUtcTime(int year, int month, int day, int hour, int minute, int second,
                   std::chrono::system_clock::time_point& result) {
    // Keep the converted duration inside 64-bit nanoseconds to avoid overflow on
    // platforms where system_clock uses a finer tick than seconds.
    if (year < 1900 || year > 2200 || month < 1 || month > 12) return false;
    if (day < 1 || day > daysInMonth(year, month)) return false;
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60) return false;
    const int64_t seconds =
        daysFromCivil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
    result = std::chrono::system_clock::time_point(std::chrono::seconds(seconds));
    return true;
  }

  bool parseHttpDate(const std::string& raw, std::chrono::system_clock::time_point& result) {
    std::string text = trim(raw);
    if (text.empty()) return false;
    const auto comma = text.find(',');
    if (comma != std::string::npos) text = trim(text.substr(comma + 1));

    std::vector<std::string> tokens;
    size_t start = 0;
    while (start <= text.size()) {
      while (start < text.size() && (text[start] == ' ' || text[start] == '\t')) ++start;
      if (start >= text.size()) break;
      size_t end = start;
      while (end < text.size() && text[end] != ' ' && text[end] != '\t') ++end;
      tokens.emplace_back(text.substr(start, end - start));
      start = end;
    }
    if (tokens.empty()) return false;

    // IMF-fixdate: "Sun, 06 Nov 1994 08:49:37 GMT" (weekday already removed)
    if (tokens.size() >= 4 && tokens[0].find('-') == std::string::npos &&
        tokens[0].find(':') == std::string::npos && tokens[1].size() == 3) {
      int day = 0;
      int month = 0;
      int year = 0;
      int hour = 0;
      int minute = 0;
      int second = 0;
      if (parseDigits(tokens[0], day) && (month = monthNumber(tokens[1])) != 0 &&
          parseDigits(tokens[2], year) && tokens[2].size() >= 2 &&
          parseTimeOfDay(tokens[3], hour, minute, second)) {
        if (tokens[2].size() == 2) year += year >= 70 ? 1900 : 2000;
        return makeUtcTime(year, month, day, hour, minute, second, result);
      }
    }

    // RFC 850: "Sunday, 06-Nov-94 08:49:37 GMT"
    if (tokens.size() >= 2 && tokens[0].find('-') != std::string::npos) {
      const auto firstDash = tokens[0].find('-');
      const auto secondDash = tokens[0].find('-', firstDash + 1);
      if (firstDash != std::string::npos && secondDash != std::string::npos) {
        int day = 0;
        int year = 0;
        int hour = 0;
        int minute = 0;
        int second = 0;
        const int month = monthNumber(tokens[0].substr(firstDash + 1, secondDash - firstDash - 1));
        if (parseDigits(tokens[0].substr(0, firstDash), day) &&
            parseDigits(tokens[0].substr(secondDash + 1), year) && month != 0 &&
            parseTimeOfDay(tokens[1], hour, minute, second)) {
          if (tokens[0].substr(secondDash + 1).size() == 2) year += year >= 70 ? 1900 : 2000;
          return makeUtcTime(year, month, day, hour, minute, second, result);
        }
      }
    }

    // asctime: "Sun Nov  6 08:49:37 1994"
    if (tokens.size() >= 5) {
      const int month = monthNumber(tokens[1]);
      int day = 0;
      int year = 0;
      int hour = 0;
      int minute = 0;
      int second = 0;
      if (month != 0 && parseDigits(tokens[2], day) && parseTimeOfDay(tokens[3], hour, minute, second) &&
          parseDigits(tokens[4], year)) {
        return makeUtcTime(year, month, day, hour, minute, second, result);
      }
    }
    return false;
  }

  bool parseSignedInteger(const std::string& raw, long long& value) {
    std::string text = trim(raw);
    if (text.empty()) return false;
    size_t index = 0;
    bool negative = false;
    if (text[index] == '+' || text[index] == '-') {
      negative = text[index] == '-';
      ++index;
    }
    if (index >= text.size()) return false;
    long long parsed = 0;
    for (; index < text.size(); ++index) {
      const char character = text[index];
      if (character < '0' || character > '9') return false;
      if (parsed > (std::numeric_limits<long long>::max() - (character - '0')) / 10) {
        parsed = std::numeric_limits<long long>::max();
        break;
      }
      parsed = parsed * 10 + (character - '0');
    }
    value = negative ? -parsed : parsed;
    return true;
  }

  std::vector<std::string> splitAttributes(const std::string& raw) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= raw.size()) {
      const auto semicolon = raw.find(';', start);
      const auto end = semicolon == std::string::npos ? raw.size() : semicolon;
      parts.push_back(trim(raw.substr(start, end - start)));
      if (semicolon == std::string::npos) break;
      start = semicolon + 1;
    }
    return parts;
  }

  struct PublicSuffixRuleSet {
    std::unordered_map<std::string, uint8_t> exact;
    std::unordered_map<std::string, uint8_t> wildcard;
    std::unordered_map<std::string, uint8_t> exceptionRules;

    void load() {
      const std::string_view data(kPublicSuffixListData, kPublicSuffixListLen);
      size_t start = 0;
      while (start < data.size()) {
        const auto newline = data.find('\n', start);
        const size_t end = newline == std::string_view::npos ? data.size() : newline;
        std::string line(data.substr(start, end - start));
        if (!line.empty() && line.back() == '\r') line.pop_back();
        start = newline == std::string_view::npos ? data.size() : newline + 1;
        if (line.empty() || line[0] == '/') continue;
        const std::string lower = lowerAscii(line);
        if (lower[0] == '!') {
          exceptionRules.emplace(lower.substr(1), 1);
        } else if (lower.size() > 2 && lower[0] == '*' && lower[1] == '.') {
          wildcard.emplace(lower.substr(2), 1);
        } else {
          exact.emplace(lower, 1);
        }
      }
    }
  };

  const PublicSuffixRuleSet& publicSuffixRules() {
    static std::once_flag once;
    static PublicSuffixRuleSet rules;
    std::call_once(once, [] { rules.load(); });
    return rules;
  }

  // Returns true when `domain` is itself a public suffix and therefore cannot
  // be used as a cookie Domain attribute.
  bool isPublicSuffix(const std::string& domain) {
    const auto& rules = publicSuffixRules();
    if (rules.exact.empty() && rules.wildcard.empty() && rules.exceptionRules.empty()) {
      return domain.find('.') == std::string::npos;
    }
    std::vector<std::string> labels;
    size_t start = 0;
    while (start <= domain.size()) {
      const auto dot = domain.find('.', start);
      const auto end = dot == std::string::npos ? domain.size() : dot;
      labels.push_back(domain.substr(start, end - start));
      if (dot == std::string::npos) break;
      start = dot + 1;
    }
    const int count = static_cast<int>(labels.size());
    int best = 0;
    int exceptionLabels = 0;
    for (int index = 0; index < count; ++index) {
      std::string suffix;
      for (int part = index; part < count; ++part) {
        if (!suffix.empty()) suffix += '.';
        suffix += labels[part];
      }
      if (rules.exceptionRules.find(suffix) != rules.exceptionRules.end()) {
        exceptionLabels = count - index;
        break;
      }
      if (rules.exact.find(suffix) != rules.exact.end()) {
        best = std::max(best, count - index);
      }
      if (index + 1 < count) {
        std::string base;
        for (int part = index + 1; part < count; ++part) {
          if (!base.empty()) base += '.';
          base += labels[part];
        }
        if (rules.wildcard.find(base) != rules.wildcard.end()) {
          best = std::max(best, count - index);
        }
      }
    }
    const int prevailing = exceptionLabels > 0 ? exceptionLabels - 1 : (best > 0 ? best : 1);
    return count <= prevailing;
  }

  std::string persistPath() {
#if defined(NITRO_UI_OHOS)
    const std::string filesDir = ::margelo::nitro::harmony_runtime::filesDirectory();
    if (!filesDir.empty()) return filesDir + "/nitro-networking/cookies.txt";
#else
    const char* overrideDir = std::getenv("NITRO_UI_HOME");
    if (overrideDir != nullptr && overrideDir[0] != '\0') {
      return std::string(overrideDir) + "/nitro-networking/cookies.txt";
    }
#endif
    return {};
  }

  std::string escapeField(const std::string& value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (const unsigned char character : value) {
      switch (character) {
        case '%':
          escaped += "%25";
          break;
        case '\t':
          escaped += "%09";
          break;
        case '\n':
          escaped += "%0A";
          break;
        case '\r':
          escaped += "%0D";
          break;
        default:
          escaped.push_back(static_cast<char>(character));
          break;
      }
    }
    return escaped;
  }

  std::string unescapeField(const std::string& value) {
    auto digit = [](char character) -> int {
      if (character >= '0' && character <= '9') return character - '0';
      if (character >= 'a' && character <= 'f') return character - 'a' + 10;
      if (character >= 'A' && character <= 'F') return character - 'A' + 10;
      return -1;
    };
    std::string decoded;
    decoded.reserve(value.size());
    for (size_t index = 0; index < value.size(); ++index) {
      if (value[index] == '%' && index + 2 < value.size()) {
        const int high = digit(value[index + 1]);
        const int low = digit(value[index + 2]);
        if (high >= 0 && low >= 0) {
          decoded.push_back(static_cast<char>((high << 4) | low));
          index += 2;
          continue;
        }
      }
      decoded.push_back(value[index]);
    }
    return decoded;
  }

  std::string sameSiteName(int value) {
    switch (value) {
      case 1:
        return "strict";
      case 2:
        return "lax";
      case 3:
        return "none";
      default:
        return "unspecified";
    }
  }

  int sameSiteValue(const std::string& value) {
    if (value == "strict") return 1;
    if (value == "lax") return 2;
    if (value == "none") return 3;
    return 0;
  }

  bool parseInt64(const std::string& text, long long& value) {
    if (text.empty()) return false;
    size_t index = 0;
    bool negative = false;
    if (text[0] == '-') {
      negative = true;
      index = 1;
      if (index >= text.size()) return false;
    }
    long long parsed = 0;
    for (; index < text.size(); ++index) {
      if (text[index] < '0' || text[index] > '9') return false;
      parsed = parsed * 10 + (text[index] - '0');
    }
    value = negative ? -parsed : parsed;
    return true;
  }

} // namespace

void CookieJar::ensureLoadedLocked() const {
  if (_loaded) return;
  _loaded = true;
  const std::string path = persistPath();
  if (path.empty()) return;
  std::ifstream file(path);
  if (!file) return;
  const auto now = std::chrono::system_clock::now();
  std::string line;
  bool headerSeen = false;
  while (std::getline(file, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!headerSeen) {
      if (line == "# nitro-networking cookies v1") headerSeen = true;
      continue;
    }
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> fields;
    size_t start = 0;
    while (start <= line.size()) {
      const auto tab = line.find('\t', start);
      const auto end = tab == std::string::npos ? line.size() : tab;
      fields.push_back(unescapeField(line.substr(start, end - start)));
      if (tab == std::string::npos) break;
      start = tab + 1;
    }
    if (fields.size() != 9) continue;
    StoredCookie cookie;
    cookie.domain = fields[0];
    cookie.hostOnly = fields[1] == "1";
    cookie.path = fields[2];
    cookie.secure = fields[3] == "1";
    cookie.httpOnly = fields[4] == "1";
    cookie.sameSite = static_cast<SameSite>(sameSiteValue(fields[5]));
    long long expiresSeconds = 0;
    if (!parseInt64(fields[6], expiresSeconds)) continue;
    if (expiresSeconds != 0) {
      cookie.hasExpiry = true;
      cookie.expires = std::chrono::system_clock::time_point(std::chrono::seconds(expiresSeconds));
      if (cookie.expires <= now) continue;
    }
    cookie.name = fields[7];
    cookie.value = fields[8];
    if (!isCookieName(cookie.name) || !isCookieValue(cookie.value) || cookie.domain.empty()) continue;
    cookie.sequence = _nextSequence++;
    _cookies.push_back(std::move(cookie));
  }
}

bool CookieJar::saveLocked() const {
  const std::string path = persistPath();
  if (path.empty()) return false;
  std::error_code error;
  const auto parent = std::filesystem::path(path).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent, error);
  std::ostringstream output;
  output << "# nitro-networking cookies v1\n";
  for (const StoredCookie& cookie : _cookies) {
    long long expiresSeconds = 0;
    if (cookie.hasExpiry) {
      expiresSeconds = std::chrono::duration_cast<std::chrono::seconds>(
                           cookie.expires.time_since_epoch())
                           .count();
    }
    output << escapeField(cookie.domain) << '\t' << (cookie.hostOnly ? '1' : '0') << '\t'
           << escapeField(cookie.path) << '\t' << (cookie.secure ? '1' : '0') << '\t'
           << (cookie.httpOnly ? '1' : '0') << '\t'
           << sameSiteName(static_cast<int>(cookie.sameSite)) << '\t' << expiresSeconds << '\t'
           << escapeField(cookie.name) << '\t' << escapeField(cookie.value) << '\n';
  }
  const std::string temporary = path + ".tmp";
  {
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    const std::string content = output.str();
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!file) return false;
  }
  std::filesystem::rename(temporary, path, error);
  if (error) {
    std::filesystem::remove(temporary, error);
    return false;
  }
  return true;
}

void CookieJar::storeFromSetCookie(const std::string& requestHost, bool requestTls, const std::string& requestPath,
                                   const std::string& setCookie) {
  const std::vector<std::string> parts = splitAttributes(setCookie);
  if (parts.empty() || parts[0].empty()) return;

  const std::string& pair = parts[0];
  const auto equals = pair.find('=');
  if (equals == std::string::npos) return;
  std::string name = trim(pair.substr(0, equals));
  std::string value = trim(pair.substr(equals + 1));
  if (!isCookieName(name) || !isCookieValue(value)) return;
  if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
    value = value.substr(1, value.size() - 2);
  }

  const std::string host = normalizeHost(requestHost);
  if (host.empty()) return;

  bool hasDomain = false;
  std::string domain;
  bool hasPath = false;
  std::string path;
  bool hasExpires = false;
  std::chrono::system_clock::time_point expires{};
  bool hasMaxAge = false;
  long long maxAge = 0;
  bool secure = false;
  bool httpOnly = false;
  SameSite sameSite = SameSite::Unspecified;

  for (size_t index = 1; index < parts.size(); ++index) {
    const std::string& attribute = parts[index];
    if (attribute.empty()) continue;
    const auto separator = attribute.find('=');
    const std::string key = lowerAscii(trim(attribute.substr(0, separator == std::string::npos
                                                                      ? attribute.size()
                                                                      : separator)));
    const std::string attributeValue =
        separator == std::string::npos ? std::string() : trim(attribute.substr(separator + 1));
    if (key == "domain") {
      std::string candidate = lowerAscii(attributeValue);
      while (!candidate.empty() && candidate.front() == '.') candidate.erase(candidate.begin());
      if (candidate.empty() || !isCookieDomain(candidate)) return;
      hasDomain = true;
      domain = std::move(candidate);
    } else if (key == "path") {
      if (!attributeValue.empty() && attributeValue.front() == '/') {
        hasPath = true;
        path = attributeValue;
      }
    } else if (key == "expires") {
      std::chrono::system_clock::time_point parsed{};
      if (parseHttpDate(attributeValue, parsed)) {
        hasExpires = true;
        expires = parsed;
      }
    } else if (key == "max-age") {
      long long parsed = 0;
      if (parseSignedInteger(attributeValue, parsed)) {
        hasMaxAge = true;
        maxAge = parsed;
      }
    } else if (key == "secure") {
      secure = true;
    } else if (key == "httponly") {
      httpOnly = true;
    } else if (key == "samesite") {
      const std::string mode = lowerAscii(attributeValue);
      if (mode == "strict") {
        sameSite = SameSite::Strict;
      } else if (mode == "lax") {
        sameSite = SameSite::Lax;
      } else if (mode == "none") {
        sameSite = SameSite::None;
      } else {
        sameSite = SameSite::Unspecified;
      }
    }
  }

  if (secure && !requestTls) return;

  StoredCookie cookie;
  cookie.name = std::move(name);
  cookie.value = std::move(value);
  cookie.secure = secure;
  cookie.httpOnly = httpOnly;
  cookie.sameSite = sameSite;
  cookie.hostOnly = !hasDomain;
  if (hasDomain) {
    if (!domainMatchesRequest(host, domain)) return;
    if (isIpHost(host)) {
      if (host != domain) return;
    } else if (!isIpHost(domain) && isPublicSuffix(domain)) {
      // A public suffix is not registrable as a cookie Domain. When it equals
      // the request host, RFC 6265 treats the cookie as host-only.
      if (domain != host) return;
      hasDomain = false;
    }
    cookie.domain = hasDomain ? std::move(domain) : host;
    cookie.hostOnly = !hasDomain;
  } else {
    cookie.domain = host;
  }
  cookie.path = hasPath ? path : defaultCookiePath(requestPath);

  const auto now = std::chrono::system_clock::now();
  if (hasMaxAge) {
    if (maxAge <= 0) {
      std::lock_guard<std::mutex> lock(_mutex);
      ensureLoadedLocked();
      std::erase_if(_cookies, [&](const StoredCookie& existing) {
        return existing.name == cookie.name && existing.domain == cookie.domain && existing.path == cookie.path;
      });
      saveLocked();
      return;
    }
    const long long maxSeconds = 10LL * 365 * 24 * 60 * 60;
    const long long bounded = std::min(maxAge, maxSeconds);
    cookie.hasExpiry = true;
    cookie.expires = now + std::chrono::seconds(bounded);
  } else if (hasExpires) {
    if (expires <= now) {
      std::lock_guard<std::mutex> lock(_mutex);
      ensureLoadedLocked();
      std::erase_if(_cookies, [&](const StoredCookie& existing) {
        return existing.name == cookie.name && existing.domain == cookie.domain && existing.path == cookie.path;
      });
      saveLocked();
      return;
    }
    cookie.hasExpiry = true;
    cookie.expires = expires;
  }

  std::lock_guard<std::mutex> lock(_mutex);
  ensureLoadedLocked();
  std::erase_if(_cookies, [&](const StoredCookie& existing) {
    if (existing.hasExpiry && existing.expires <= now) return true;
    return existing.name == cookie.name && existing.domain == cookie.domain && existing.path == cookie.path;
  });
  cookie.sequence = _nextSequence++;
  _cookies.push_back(std::move(cookie));

  constexpr size_t kMaxCookies = 1024;
  while (_cookies.size() > kMaxCookies) {
    auto oldest = std::min_element(_cookies.begin(), _cookies.end(),
                                   [](const StoredCookie& left, const StoredCookie& right) {
                                     return left.sequence < right.sequence;
                                   });
    _cookies.erase(oldest);
  }
  saveLocked();
}

std::string CookieJar::cookieHeader(const std::string& requestHost, bool requestTls,
                                    const std::string& requestPath) const {
  const std::string host = normalizeHost(requestHost);
  if (host.empty()) return {};
  const std::string path = pathWithoutQuery(requestPath);
  const auto now = std::chrono::system_clock::now();

  std::lock_guard<std::mutex> lock(_mutex);
  ensureLoadedLocked();
  const size_t before = _cookies.size();
  std::erase_if(_cookies, [&](const StoredCookie& cookie) {
    return cookie.hasExpiry && cookie.expires <= now;
  });
  if (_cookies.size() != before) saveLocked();

  std::vector<const StoredCookie*> matches;
  for (const StoredCookie& cookie : _cookies) {
    if (cookie.secure && !requestTls) continue;
    const bool domainMatch = cookie.hostOnly ? host == cookie.domain : domainMatchesRequest(host, cookie.domain);
    if (!domainMatch) continue;
    if (!pathMatches(cookie.path, path)) continue;
    matches.push_back(&cookie);
  }
  std::sort(matches.begin(), matches.end(), [](const StoredCookie* left, const StoredCookie* right) {
    if (left->path.size() != right->path.size()) return left->path.size() > right->path.size();
    return left->sequence < right->sequence;
  });

  std::string header;
  for (const StoredCookie* cookie : matches) {
    if (!header.empty()) header += "; ";
    header += cookie->name + "=" + cookie->value;
  }
  return header;
}

void CookieJar::clear() {
  std::lock_guard<std::mutex> lock(_mutex);
  ensureLoadedLocked();
  _cookies.clear();
  saveLocked();
}

CookieJar& cookieJar() {
  static CookieJar jar;
  return jar;
}

} // namespace margelo::nitro::networking::harmony::http
