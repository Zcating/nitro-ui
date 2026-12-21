#include "HttpProxy.hpp"

#include <arpa/inet.h>

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <sys/socket.h>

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

  bool endsWith(const std::string& value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
  }

  bool parsePortText(const std::string& text, int& port) {
    if (text.empty()) return false;
    int parsed = 0;
    for (const char character : text) {
      if (character < '0' || character > '9') return false;
      parsed = parsed * 10 + (character - '0');
      if (parsed > 65535) return false;
    }
    if (parsed <= 0) return false;
    port = parsed;
    return true;
  }

  bool isValidHostText(const std::string& host) {
    if (host.empty()) return false;
    for (const unsigned char character : host) {
      if (character <= 0x20 || character == 0x7F || character == '/' || character == '?' || character == '#' ||
          character == '@' || character == '[' || character == ']') {
        return false;
      }
    }
    return true;
  }

  bool parseIpAddress(const std::string& host, int& family, unsigned char* bytes) {
    if (inet_pton(AF_INET, host.c_str(), bytes) == 1) {
      family = AF_INET;
      return true;
    }
    if (inet_pton(AF_INET6, host.c_str(), bytes) == 1) {
      family = AF_INET6;
      return true;
    }
    return false;
  }

  bool prefixMatches(const unsigned char* network, const unsigned char* address, int prefixLength) {
    const int fullBytes = prefixLength / 8;
    const int remainingBits = prefixLength % 8;
    for (int index = 0; index < fullBytes; ++index) {
      if (network[index] != address[index]) return false;
    }
    if (remainingBits > 0) {
      const unsigned char mask = static_cast<unsigned char>(0xFFu << (8 - remainingBits));
      if ((network[fullBytes] & mask) != (address[fullBytes] & mask)) return false;
    }
    return true;
  }

  std::string normalizeHost(std::string host) {
    host = lowerAscii(trim(std::move(host)));
    if (host.size() >= 2 && host.front() == '[' && host.back() == ']') {
      host = host.substr(1, host.size() - 2);
    }
    while (!host.empty() && host.back() == '.') host.pop_back();
    return host;
  }

  std::string percentDecode(const std::string& value) {
    auto hex = [](char character) -> int {
      if (character >= '0' && character <= '9') return character - '0';
      if (character >= 'a' && character <= 'f') return character - 'a' + 10;
      if (character >= 'A' && character <= 'F') return character - 'A' + 10;
      return -1;
    };
    std::string decoded;
    decoded.reserve(value.size());
    for (size_t index = 0; index < value.size(); ++index) {
      if (value[index] == '%' && index + 2 < value.size()) {
        const int high = hex(value[index + 1]);
        const int low = hex(value[index + 2]);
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

  std::string base64Encode(const std::string& input) {
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    encoded.reserve(((input.size() + 2) / 3) * 4);
    size_t index = 0;
    while (index + 2 < input.size()) {
      const uint32_t value = (static_cast<uint32_t>(static_cast<unsigned char>(input[index])) << 16) |
                             (static_cast<uint32_t>(static_cast<unsigned char>(input[index + 1])) << 8) |
                             static_cast<uint32_t>(static_cast<unsigned char>(input[index + 2]));
      encoded.push_back(alphabet[(value >> 18) & 0x3F]);
      encoded.push_back(alphabet[(value >> 12) & 0x3F]);
      encoded.push_back(alphabet[(value >> 6) & 0x3F]);
      encoded.push_back(alphabet[value & 0x3F]);
      index += 3;
    }
    if (index < input.size()) {
      uint32_t value = static_cast<uint32_t>(static_cast<unsigned char>(input[index])) << 16;
      if (index + 1 < input.size()) {
        value |= static_cast<uint32_t>(static_cast<unsigned char>(input[index + 1])) << 8;
      }
      encoded.push_back(alphabet[(value >> 18) & 0x3F]);
      encoded.push_back(alphabet[(value >> 12) & 0x3F]);
      encoded.push_back(index + 1 < input.size() ? alphabet[(value >> 6) & 0x3F] : '=');
      encoded.push_back('=');
    }
    return encoded;
  }

  std::optional<std::string> firstNonEmptyEnv(const char* lowerName, const char* upperName) {
    for (const char* name : {lowerName, upperName}) {
      const char* value = std::getenv(name);
      if (value == nullptr) continue;
      std::string trimmed = trim(value);
      if (!trimmed.empty()) return trimmed;
    }
    return std::nullopt;
  }

} // namespace

ProxyEndpoint parseProxyUrl(const std::string& raw, const std::string& envName) {
  const std::string trimmed = trim(raw);
  if (trimmed.empty()) throw std::runtime_error(envName + " is empty.");

  size_t authorityStart = 0;
  ProxyEndpoint endpoint;
  const auto schemeEnd = trimmed.find("://");
  if (schemeEnd != std::string::npos) {
    const std::string scheme = lowerAscii(trimmed.substr(0, schemeEnd));
    if (scheme == "http") {
      endpoint.kind = ProxyKind::Http;
    } else if (scheme == "https") {
      endpoint.kind = ProxyKind::Https;
    } else if (scheme == "socks5" || scheme == "socks5h") {
      endpoint.kind = ProxyKind::Socks5;
    } else {
      throw std::runtime_error("Unsupported proxy scheme in " + envName + ".");
    }
    authorityStart = schemeEnd + 3;
  } else if (trimmed.find(':') == 0 || trimmed.find('/') == 0) {
    throw std::runtime_error("Invalid proxy URL in " + envName + ".");
  }
  const auto authorityEnd = trimmed.find_first_of("/?#", authorityStart);
  std::string authority = trimmed.substr(
      authorityStart, authorityEnd == std::string::npos ? std::string::npos : authorityEnd - authorityStart);
  if (authority.empty()) throw std::runtime_error("Invalid proxy URL in " + envName + ".");

  const auto at = authority.rfind('@');
  if (at != std::string::npos) {
    const std::string userInfo = authority.substr(0, at);
    authority = authority.substr(at + 1);
    const auto colon = userInfo.find(':');
    const std::string user = percentDecode(colon == std::string::npos ? userInfo : userInfo.substr(0, colon));
    const std::string password = colon == std::string::npos ? std::string() : percentDecode(userInfo.substr(colon + 1));
    endpoint.username = user;
    endpoint.password = password;
    if (endpoint.kind != ProxyKind::Socks5) {
      endpoint.authorization = "Basic " + base64Encode(user + ":" + password);
    }
  }
  if (authority.empty()) throw std::runtime_error("Invalid proxy URL in " + envName + ".");

  bool ipv6 = false;
  std::string portText;
  if (authority[0] == '[') {
    const auto bracket = authority.find(']');
    if (bracket == std::string::npos) throw std::runtime_error("Invalid proxy URL in " + envName + ".");
    ipv6 = true;
    endpoint.host = lowerAscii(authority.substr(1, bracket - 1));
    in6_addr address{};
    if (endpoint.host.empty() || inet_pton(AF_INET6, endpoint.host.c_str(), &address) != 1) {
      throw std::runtime_error("Invalid proxy URL in " + envName + ".");
    }
    const std::string suffix = authority.substr(bracket + 1);
    if (!suffix.empty()) {
      if (suffix[0] != ':' || suffix.size() == 1) throw std::runtime_error("Invalid proxy URL in " + envName + ".");
      portText = suffix.substr(1);
    }
  } else {
    const auto firstColon = authority.find(':');
    const auto lastColon = authority.rfind(':');
    if (firstColon != lastColon) throw std::runtime_error("Invalid proxy URL in " + envName + ".");
    if (lastColon == std::string::npos) {
      endpoint.host = lowerAscii(authority);
    } else {
      endpoint.host = lowerAscii(authority.substr(0, lastColon));
      portText = authority.substr(lastColon + 1);
      if (portText.empty()) throw std::runtime_error("Invalid proxy URL in " + envName + ".");
    }
    if (!isValidHostText(endpoint.host)) throw std::runtime_error("Invalid proxy URL in " + envName + ".");
  }

  const int defaultPort = endpoint.kind == ProxyKind::Https ? 443
                          : endpoint.kind == ProxyKind::Socks5 ? 1080
                                                               : 80;
  endpoint.port = defaultPort;
  if (!portText.empty() && !parsePortText(portText, endpoint.port)) {
    throw std::runtime_error("Invalid proxy port in " + envName + ".");
  }

  const std::string hostPart = ipv6 ? "[" + endpoint.host + "]" : endpoint.host;
  endpoint.hostHeader = endpoint.port == defaultPort ? hostPart : hostPart + ":" + std::to_string(endpoint.port);
  const char* schemeName = endpoint.kind == ProxyKind::Https ? "https"
                           : endpoint.kind == ProxyKind::Socks5 ? "socks5"
                                                                : "http";
  endpoint.key = std::string(schemeName) + "://" + hostPart + ":" + std::to_string(endpoint.port);
  return endpoint;
}

std::vector<NoProxyRule> parseNoProxy(const std::string& raw) {
  std::vector<NoProxyRule> rules;
  size_t start = 0;
  while (start <= raw.size()) {
    const auto comma = raw.find(',', start);
    const auto end = comma == std::string::npos ? raw.size() : comma;
    std::string token = trim(raw.substr(start, end - start));
    if (!token.empty()) {
      if (token == "*") {
        rules.push_back(NoProxyRule{true, {}, 0, false, 0, 0});
      } else {
        const auto schemeEnd = token.find("://");
        if (schemeEnd != std::string::npos) token = token.substr(schemeEnd + 3);
        bool handled = false;
        const auto slash = token.find('/');
        if (slash != std::string::npos) {
          const std::string left = token.substr(0, slash);
          const std::string right = token.substr(slash + 1);
          std::string literal = left;
          if (literal.size() >= 2 && literal.front() == '[' && literal.back() == ']') {
            literal = literal.substr(1, literal.size() - 2);
          }
          int family = 0;
          unsigned char address[16] = {};
          const bool rightIsNumeric =
              !right.empty() && right.find_first_not_of("0123456789") == std::string::npos;
          if (rightIsNumeric && parseIpAddress(literal, family, address)) {
            handled = true;
            int prefixLength = 0;
            bool overflow = false;
            for (const char character : right) {
              prefixLength = prefixLength * 10 + (character - '0');
              if (prefixLength > 128) {
                overflow = true;
                break;
              }
            }
            const int maxBits = family == AF_INET ? 32 : 128;
            if (!overflow && prefixLength <= maxBits) {
              NoProxyRule rule;
              rule.host = normalizeHost(literal);
              rule.cidr = true;
              rule.family = family;
              rule.prefixLength = prefixLength;
              rules.push_back(std::move(rule));
            }
          }
          if (!handled) token = left;
        }
        if (handled) {
          // CIDR token already parsed.
        } else {
          bool valid = !token.empty();
          std::string host;
          int port = 0;
          if (valid && token[0] == '[') {
            const auto bracket = token.find(']');
            if (bracket == std::string::npos) {
              valid = false;
            } else {
              host = token.substr(1, bracket - 1);
              const std::string suffix = token.substr(bracket + 1);
              if (!suffix.empty()) {
                if (suffix[0] != ':' || !parsePortText(suffix.substr(1), port)) valid = false;
              }
            }
          } else {
            const auto firstColon = token.find(':');
            const auto lastColon = token.rfind(':');
            if (firstColon != lastColon) {
              host = token;
            } else if (lastColon != std::string::npos) {
              host = token.substr(0, lastColon);
              if (!parsePortText(token.substr(lastColon + 1), port)) valid = false;
            } else {
              host = token;
            }
          }
          if (valid) {
            if (host.size() >= 2 && host.front() == '*' && host[1] == '.') host = host.substr(2);
            while (!host.empty() && host.front() == '.') host.erase(host.begin());
            host = normalizeHost(std::move(host));
            if (!host.empty() && isValidHostText(host)) {
              rules.push_back(NoProxyRule{false, std::move(host), port, false, 0, 0});
            }
          }
        }
      }
    }
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return rules;
}

bool shouldBypassProxy(const std::string& host, int port, const std::vector<NoProxyRule>& rules) {
  const std::string normalized = normalizeHost(host);
  if (normalized.empty()) return false;
  int hostFamily = 0;
  unsigned char hostAddress[16] = {};
  const bool hostIsIp = parseIpAddress(normalized, hostFamily, hostAddress);
  for (const auto& rule : rules) {
    if (rule.port != 0 && rule.port != port) continue;
    if (rule.wildcard) return true;
    if (rule.cidr) {
      if (!hostIsIp || hostFamily != rule.family) continue;
      int ruleFamily = 0;
      unsigned char networkAddress[16] = {};
      if (!parseIpAddress(rule.host, ruleFamily, networkAddress) || ruleFamily != hostFamily) continue;
      if (prefixMatches(networkAddress, hostAddress, rule.prefixLength)) return true;
      continue;
    }
    if (normalized == rule.host) return true;
    int ruleFamily = 0;
    unsigned char ruleAddress[16] = {};
    const bool ruleIsIp = parseIpAddress(rule.host, ruleFamily, ruleAddress);
    if (hostIsIp && ruleIsIp && hostFamily == ruleFamily &&
        std::memcmp(hostAddress, ruleAddress, hostFamily == AF_INET ? 4 : 16) == 0) {
      return true;
    }
    if (hostIsIp || ruleIsIp) continue;
    if (normalized.size() > rule.host.size() && endsWith(normalized, "." + rule.host)) return true;
  }
  return false;
}

ProxySettings loadProxySettingsFromEnv() {
  ProxySettings settings;
  if (const auto raw = firstNonEmptyEnv("http_proxy", "HTTP_PROXY")) {
    settings.http = parseProxyUrl(*raw, "HTTP_PROXY");
  }
  if (const auto raw = firstNonEmptyEnv("https_proxy", "HTTPS_PROXY")) {
    settings.https = parseProxyUrl(*raw, "HTTPS_PROXY");
  }
  if (const auto raw = firstNonEmptyEnv("no_proxy", "NO_PROXY")) {
    settings.noProxy = parseNoProxy(*raw);
  }
  return settings;
}

std::optional<ProxyEndpoint> proxyForUrl(const std::string& scheme, const std::string& host, int port,
                                         const ProxySettings& settings) {
  if (shouldBypassProxy(host, port, settings.noProxy)) return std::nullopt;
  const std::string normalizedScheme = lowerAscii(trim(scheme));
  if (normalizedScheme == "http") return settings.http;
  if (normalizedScheme == "https") return settings.https;
  return std::nullopt;
}

} // namespace margelo::nitro::networking::harmony::http
