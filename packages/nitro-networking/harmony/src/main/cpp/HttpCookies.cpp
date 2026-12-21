#include "HttpCookies.hpp"

#include <arpa/inet.h>

#include <algorithm>
#include <cctype>
#include <limits>

namespace margelo::nitro::networking::harmony::http {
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

} // namespace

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
    } else if (!isIpHost(domain) && domain.find('.') == std::string::npos && domain != host) {
      // Reject obvious TLD supercookies; a full Public Suffix List is not bundled.
      return;
    }
    cookie.domain = std::move(domain);
  } else {
    cookie.domain = host;
  }
  cookie.path = hasPath ? path : defaultCookiePath(requestPath);

  const auto now = std::chrono::system_clock::now();
  if (hasMaxAge) {
    if (maxAge <= 0) {
      std::lock_guard<std::mutex> lock(_mutex);
      std::erase_if(_cookies, [&](const StoredCookie& existing) {
        return existing.name == cookie.name && existing.domain == cookie.domain && existing.path == cookie.path;
      });
      return;
    }
    const long long maxSeconds = 10LL * 365 * 24 * 60 * 60;
    const long long bounded = std::min(maxAge, maxSeconds);
    cookie.hasExpiry = true;
    cookie.expires = now + std::chrono::seconds(bounded);
  } else if (hasExpires) {
    if (expires <= now) {
      std::lock_guard<std::mutex> lock(_mutex);
      std::erase_if(_cookies, [&](const StoredCookie& existing) {
        return existing.name == cookie.name && existing.domain == cookie.domain && existing.path == cookie.path;
      });
      return;
    }
    cookie.hasExpiry = true;
    cookie.expires = expires;
  }

  std::lock_guard<std::mutex> lock(_mutex);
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
}

std::string CookieJar::cookieHeader(const std::string& requestHost, bool requestTls,
                                    const std::string& requestPath) const {
  const std::string host = normalizeHost(requestHost);
  if (host.empty()) return {};
  const std::string path = pathWithoutQuery(requestPath);
  const auto now = std::chrono::system_clock::now();

  std::lock_guard<std::mutex> lock(_mutex);
  std::erase_if(_cookies, [&](const StoredCookie& cookie) {
    return cookie.hasExpiry && cookie.expires <= now;
  });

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
  _cookies.clear();
}

CookieJar& cookieJar() {
  static CookieJar jar;
  return jar;
}

} // namespace margelo::nitro::networking::harmony::http
