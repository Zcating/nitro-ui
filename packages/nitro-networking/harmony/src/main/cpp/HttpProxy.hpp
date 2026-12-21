#pragma once

#include <optional>
#include <string>
#include <vector>

namespace margelo::nitro::networking::harmony::http {

struct ProxyEndpoint {
  std::string host;
  int port = 0;
  // Host header for talking to the proxy itself.
  std::string hostHeader;
  // Value of Proxy-Authorization, or empty when the proxy URL has no credentials.
  std::string authorization;
  // Credential-free identity used to key pooled connections.
  std::string key;

  bool hasAuthorization() const { return !authorization.empty(); }
};

struct NoProxyRule {
  bool wildcard = false;
  std::string host;
  // 0 matches any port.
  int port = 0;
};

struct ProxySettings {
  std::optional<ProxyEndpoint> http;
  std::optional<ProxyEndpoint> https;
  std::vector<NoProxyRule> noProxy;
};

// Parses an HTTP proxy URL. Errors name `envName` only and never echo credentials.
ProxyEndpoint parseProxyUrl(const std::string& raw, const std::string& envName);
std::vector<NoProxyRule> parseNoProxy(const std::string& raw);
bool shouldBypassProxy(const std::string& host, int port, const std::vector<NoProxyRule>& rules);
ProxySettings loadProxySettingsFromEnv();
std::optional<ProxyEndpoint> proxyForUrl(const std::string& scheme, const std::string& host, int port,
                                         const ProxySettings& settings);

} // namespace margelo::nitro::networking::harmony::http
