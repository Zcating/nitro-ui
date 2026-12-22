#pragma once

#include <optional>
#include <string>
#include <vector>

namespace margelo::nitro::networking::harmony::http {

enum class ProxyKind { Http, Https, Socks5 };

struct ProxyEndpoint {
  ProxyKind kind = ProxyKind::Http;
  std::string host;
  int port = 0;
  // Host header for talking to an HTTP/HTTPS proxy itself.
  std::string hostHeader;
  // Value of Proxy-Authorization for HTTP/HTTPS proxies, or empty when the proxy URL has no credentials.
  std::string authorization;
  // Raw credentials for SOCKS5 username/password authentication.
  std::string username;
  std::string password;
  // Credential-free identity used to key pooled connections.
  std::string key;

  bool hasAuthorization() const { return !authorization.empty(); }
  bool hasCredentials() const { return !username.empty() || !password.empty(); }
  bool isTls() const { return kind == ProxyKind::Https; }
  bool isSocks() const { return kind == ProxyKind::Socks5; }
};

struct NoProxyRule {
  bool wildcard = false;
  std::string host;
  // 0 matches any port.
  int port = 0;
  // When set, `host` is an IP literal and `prefixLength` is the CIDR mask length.
  bool cidr = false;
  int family = 0;
  int prefixLength = 0;
};

struct ProxySettings {
  std::optional<ProxyEndpoint> http;
  std::optional<ProxyEndpoint> https;
  std::vector<NoProxyRule> noProxy;
};

// Parses an HTTP, HTTPS or SOCKS5 proxy URL. Errors name `envName` only and never echo credentials.
ProxyEndpoint parseProxyUrl(const std::string& raw, const std::string& envName);
std::vector<NoProxyRule> parseNoProxy(const std::string& raw);
bool shouldBypassProxy(const std::string& host, int port, const std::vector<NoProxyRule>& rules);
ProxySettings loadProxySettingsFromEnv();
std::optional<ProxyEndpoint> proxyForUrl(const std::string& scheme, const std::string& host, int port,
                                         const ProxySettings& settings);

} // namespace margelo::nitro::networking::harmony::http
