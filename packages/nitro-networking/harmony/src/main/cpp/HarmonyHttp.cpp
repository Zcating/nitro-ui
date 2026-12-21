#include "HarmonyHttp.hpp"

#include "CaBundle.hpp"
#include "HttpCookies.hpp"
#if defined(NITRO_UI_OHOS)
#include "HarmonyPlatform.hpp"
#endif

#include <arpa/inet.h>
#include <fcntl.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/x509_crt.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>

namespace margelo::nitro::networking::harmony::http {
namespace {

  constexpr size_t kMaxHeaderBytes = 256 * 1024;
  constexpr size_t kMaxHeaderLines = 512;
  constexpr size_t kMaxIdleConnections = 8;
  constexpr size_t kMaxIdlePerOrigin = 2;
  constexpr int64_t kMaxRequestTimeoutMs = 24LL * 60 * 60 * 1000;

  std::string mbedtlsError(int code) {
    char buffer[256] = {};
    mbedtls_strerror(code, buffer, sizeof(buffer));
    return std::string(buffer);
  }

  std::optional<std::string> envValue(const char* name);

  mbedtls_x509_crt* caChain() {
    static std::once_flag once;
    static mbedtls_x509_crt chain;
    static std::string parseError;
    std::call_once(once, [] {
      mbedtls_x509_crt_init(&chain);
      const int bundleResult =
          mbedtls_x509_crt_parse(&chain,
                                 reinterpret_cast<const unsigned char*>(
                                     ::margelo::nitro::nitrofetchwebsockets::kCacertPemData),
                                 ::margelo::nitro::nitrofetchwebsockets::kCacertPemLen + 1);
      if (bundleResult < 0) {
        parseError = "Could not parse the CA certificate bundle: " + mbedtlsError(bundleResult);
        return;
      }

      // Additional trust anchors are appended to the bundled chain. Sources:
      // NITRO_UI_NETWORKING_CA_BUNDLE (PEM path) and filesDirectory()/nitro-networking/cacert.pem.
      std::vector<std::string> extraPaths;
      if (const auto envPath = envValue("NITRO_UI_NETWORKING_CA_BUNDLE")) {
        extraPaths.push_back(*envPath);
      }
#if defined(NITRO_UI_OHOS)
      const std::string filesDir = ::margelo::nitro::harmony_runtime::filesDirectory();
      if (!filesDir.empty()) {
        const std::string runtimePath = filesDir + "/nitro-networking/cacert.pem";
        if (::access(runtimePath.c_str(), R_OK) == 0) extraPaths.push_back(runtimePath);
      }
#endif
      for (const auto& path : extraPaths) {
        const int extraResult = mbedtls_x509_crt_parse_file(&chain, path.c_str());
        if (extraResult < 0) {
          parseError = "Could not parse CA certificates from " + path + ": " + mbedtlsError(extraResult);
          return;
        }
      }
    });
    if (!parseError.empty()) throw std::runtime_error(parseError);
    return &chain;
  }

  struct ResolveJob {
    std::string host;
    std::string portText;
    addrinfo hints{};
    addrinfo* resolved = nullptr;
    int status = 0;
    int readFd = -1;
    int writeFd = -1;
    bool done = false;
    bool abandoned = false;
    std::mutex mutex;
  };

  void abandonResolve(const std::shared_ptr<ResolveJob>& job) {
    std::lock_guard<std::mutex> lock(job->mutex);
    job->abandoned = true;
    if (job->resolved != nullptr) {
      freeaddrinfo(job->resolved);
      job->resolved = nullptr;
    }
    if (job->done && job->readFd >= 0) {
      ::close(job->readFd);
      job->readFd = -1;
    }
  }

  bool startsWithIgnoreCase(std::string_view value, std::string_view prefix) {
    if (value.size() < prefix.size()) return false;
    for (size_t index = 0; index < prefix.size(); ++index) {
      const auto left = static_cast<unsigned char>(value[index]);
      const auto right = static_cast<unsigned char>(prefix[index]);
      if (std::tolower(left) != std::tolower(right)) return false;
    }
    return true;
  }

  std::string normalizePathTarget(const std::string& rawTarget) {
    const auto queryStart = rawTarget.find('?');
    std::string path = queryStart == std::string::npos ? rawTarget : rawTarget.substr(0, queryStart);
    const std::string query = queryStart == std::string::npos ? std::string() : rawTarget.substr(queryStart);

    if (path.empty()) path = "/";
    const bool trailingSlash = path.size() > 1 && path.back() == '/';
    std::vector<std::string> segments;
    size_t start = 0;
    while (start <= path.size()) {
      const auto slash = path.find('/', start);
      const auto end = slash == std::string::npos ? path.size() : slash;
      const auto segment = path.substr(start, end - start);
      if (segment == "..") {
        if (!segments.empty()) segments.pop_back();
      } else if (!segment.empty() && segment != ".") {
        segments.push_back(segment);
      }
      if (slash == std::string::npos) break;
      start = slash + 1;
    }
    std::string normalized = "/";
    for (size_t index = 0; index < segments.size(); ++index) {
      if (index > 0) normalized += '/';
      normalized += segments[index];
    }
    if (trailingSlash && (normalized.empty() || normalized.back() != '/')) normalized += '/';
    return normalized + query;
  }

  std::string extractAuthority(const ParsedUrl& url) {
    return url.scheme + "://" + url.hostHeader;
  }

  int hexDigit(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
  }

  bool isTokenWhitespace(char value) {
    return value == ' ' || value == '\t' || value == '\r' || value == '\n';
  }

  std::string trimHeaderValue(std::string value) {
    size_t start = 0;
    while (start < value.size() && (value[start] == ' ' || value[start] == '\t')) ++start;
    size_t end = value.size();
    while (end > start && (value[end - 1] == ' ' || value[end - 1] == '\t')) --end;
    return value.substr(start, end - start);
  }

  ResponseHead parseHead(std::string_view raw) {
    ResponseHead head;
    size_t lineStart = 0;
    bool firstLine = true;
    size_t headerCount = 0;
    while (lineStart <= raw.size()) {
      const auto lineEnd = raw.find("\r\n", lineStart);
      const auto end = lineEnd == std::string_view::npos ? raw.size() : lineEnd;
      const std::string_view line = raw.substr(lineStart, end - lineStart);
      if (firstLine) {
        firstLine = false;
        const auto space = line.find(' ');
        if (space == std::string_view::npos || line.size() < space + 4 || !startsWithIgnoreCase(line, "HTTP/")) {
          throw std::runtime_error("Invalid HTTP response status line.");
        }
        if (line.substr(5, space - 5) == "1.0") head.httpMinorVersion = 0;
        size_t cursor = space;
        while (cursor < line.size() && line[cursor] == ' ') ++cursor;
        if (cursor + 3 > line.size() || !std::isdigit(static_cast<unsigned char>(line[cursor])) ||
            !std::isdigit(static_cast<unsigned char>(line[cursor + 1])) ||
            !std::isdigit(static_cast<unsigned char>(line[cursor + 2]))) {
          throw std::runtime_error("Invalid HTTP response status code.");
        }
        const int status = (line[cursor] - '0') * 100 + (line[cursor + 1] - '0') * 10 + (line[cursor + 2] - '0');
        if (status < 100 || status > 999) throw std::runtime_error("Invalid HTTP response status code.");
        head.status = status;
      } else if (!line.empty()) {
        if (++headerCount > kMaxHeaderLines) throw std::runtime_error("Too many HTTP response headers.");
        if (line[0] == ' ' || line[0] == '\t') {
          if (head.headers.empty()) throw std::runtime_error("Invalid HTTP response header.");
          head.headers.back().value += " " + trimHeaderValue(std::string(line));
        } else {
          const auto colon = line.find(':');
          if (colon == std::string_view::npos || colon == 0) {
            throw std::runtime_error("Invalid HTTP response header.");
          }
          Header header;
          header.name = std::string(line.substr(0, colon));
          header.value = trimHeaderValue(std::string(line.substr(colon + 1)));
          head.headers.push_back(std::move(header));
        }
      }
      if (lineEnd == std::string_view::npos) break;
      lineStart = lineEnd + 2;
    }
    if (head.status == 0) throw std::runtime_error("Invalid HTTP response.");
    return head;
  }

  bool headerHasToken(const std::string& joinedValues, const char* token) {
    size_t start = 0;
    while (start <= joinedValues.size()) {
      const auto comma = joinedValues.find(',', start);
      const auto end = comma == std::string::npos ? joinedValues.size() : comma;
      const std::string value = toLower(trimHeaderValue(joinedValues.substr(start, end - start)));
      if (value == token) return true;
      if (comma == std::string::npos) break;
      start = comma + 1;
    }
    return false;
  }

  std::optional<std::string> envValue(const char* name) {
    const char* raw = std::getenv(name);
    if (raw == nullptr) return std::nullopt;
    std::string value = trimWhitespace(raw);
    if (value.empty()) return std::nullopt;
    return value;
  }

  struct ConnectionPoolState {
    std::mutex mutex;
    std::unordered_map<std::string, std::vector<std::unique_ptr<Transport>>> idle;
    size_t count = 0;
    uint64_t generation = 0;
  };

  ConnectionPoolState& connectionPool() {
    static ConnectionPoolState pool;
    return pool;
  }

} // namespace

std::string toLower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
  return value;
}

std::string trimWhitespace(std::string value) {
  size_t start = 0;
  while (start < value.size() && isTokenWhitespace(value[start])) ++start;
  size_t end = value.size();
  while (end > start && isTokenWhitespace(value[end - 1])) --end;
  return value.substr(start, end - start);
}

bool isRedirectStatus(int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

bool hasHeaderIgnoreCase(const std::unordered_map<std::string, std::string>& headers, const std::string& lowerName) {
  for (const auto& [name, value] : headers) {
    if (toLower(name) == lowerName) return true;
  }
  return false;
}

ParsedUrl parseUrl(const std::string& input) {
  const auto schemeEnd = input.find("://");
  if (schemeEnd == std::string::npos) {
    throw std::runtime_error("Invalid URL: \"" + input + "\"");
  }
  ParsedUrl url;
  url.scheme = toLower(input.substr(0, schemeEnd));
  if (url.scheme != "http" && url.scheme != "https") {
    throw std::runtime_error("Unsupported URL scheme: \"" + input + "\"");
  }
  url.tls = url.scheme == "https";
  const int defaultPort = url.tls ? 443 : 80;

  const size_t authorityStart = schemeEnd + 3;
  const auto authorityEnd = input.find_first_of("/?#", authorityStart);
  std::string authority = input.substr(authorityStart, authorityEnd == std::string::npos ? std::string::npos : authorityEnd - authorityStart);
  const auto at = authority.rfind('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  if (authority.empty()) throw std::runtime_error("Invalid URL: \"" + input + "\"");

  std::string portText;
  bool ipv6 = false;
  if (authority[0] == '[') {
    const auto bracket = authority.find(']');
    if (bracket == std::string::npos) throw std::runtime_error("Invalid URL: \"" + input + "\"");
    ipv6 = true;
    url.host = authority.substr(1, bracket - 1);
    if (url.host.empty()) throw std::runtime_error("Invalid URL: \"" + input + "\"");
    in6_addr address{};
    if (inet_pton(AF_INET6, url.host.c_str(), &address) != 1) {
      throw std::runtime_error("Invalid URL: \"" + input + "\"");
    }
    const std::string suffix = authority.substr(bracket + 1);
    if (!suffix.empty()) {
      if (suffix[0] != ':') throw std::runtime_error("Invalid URL: \"" + input + "\"");
      portText = suffix.substr(1);
    }
  } else {
    const auto colon = authority.rfind(':');
    if (colon == std::string::npos) {
      url.host = authority;
    } else {
      if (authority.find(':') != colon) throw std::runtime_error("Invalid URL: \"" + input + "\"");
      url.host = authority.substr(0, colon);
      portText = authority.substr(colon + 1);
    }
    if (url.host.empty() || url.host.find(':') != std::string::npos) {
      throw std::runtime_error("Invalid URL: \"" + input + "\"");
    }
  }
  for (const unsigned char character : url.host) {
    if (character <= 0x20 || character == 0x7f) throw std::runtime_error("Invalid URL: \"" + input + "\"");
  }
  url.port = defaultPort;
  if (!portText.empty()) {
    if (portText.find_first_not_of("0123456789") != std::string::npos) {
      throw std::runtime_error("Invalid URL: \"" + input + "\"");
    }
    long parsedPort = 0;
    for (const char character : portText) {
      parsedPort = parsedPort * 10 + (character - '0');
      if (parsedPort > 65535) throw std::runtime_error("Invalid URL: \"" + input + "\"");
    }
    if (parsedPort <= 0) throw std::runtime_error("Invalid URL: \"" + input + "\"");
    url.port = static_cast<int>(parsedPort);
  }

  std::string rest = authorityEnd == std::string::npos ? std::string() : input.substr(authorityEnd);
  const auto fragment = rest.find('#');
  if (fragment != std::string::npos) rest.erase(fragment);
  if (rest.empty()) {
    rest = "/";
  } else if (rest[0] == '?') {
    rest = "/" + rest;
  }
  url.target = rest;

  url.hostHeader = ipv6 ? "[" + url.host + "]" : url.host;
  if (url.port != defaultPort) url.hostHeader += ":" + std::to_string(url.port);
  const std::string originHost = ipv6 ? "[" + toLower(url.host) + "]" : toLower(url.host);
  url.originKey = url.scheme + "://" + originHost + ":" + std::to_string(url.port);
  return url;
}

std::string resolveLocation(const std::string& baseUrl, const std::string& location) {
  const std::string trimmed = trimWhitespace(location);
  if (trimmed.empty()) return baseUrl;
  if (startsWithIgnoreCase(trimmed, "http://") || startsWithIgnoreCase(trimmed, "https://")) return trimmed;
  const ParsedUrl base = parseUrl(baseUrl);
  if (trimmed.size() >= 2 && trimmed[0] == '/' && trimmed[1] == '/') {
    return base.scheme + ":" + trimmed;
  }
  if (trimmed[0] == '/') {
    return extractAuthority(base) + trimmed;
  }
  const auto queryStart = base.target.find('?');
  const std::string basePath = queryStart == std::string::npos ? base.target : base.target.substr(0, queryStart);
  if (trimmed[0] == '?') {
    return extractAuthority(base) + basePath + trimmed;
  }
  if (trimmed[0] == '#') {
    const auto fragment = baseUrl.find('#');
    return fragment == std::string::npos ? baseUrl : baseUrl.substr(0, fragment) + trimmed;
  }
  const auto slash = basePath.rfind('/');
  const std::string directory = basePath.substr(0, slash == std::string::npos ? 0 : slash + 1);
  return extractAuthority(base) + normalizePathTarget(directory + trimmed);
}

std::string headerValues(const std::vector<Header>& headers, const std::string& lowerName) {
  std::string result;
  bool first = true;
  for (const auto& header : headers) {
    if (toLower(header.name) != lowerName) continue;
    if (!first) result += ", ";
    result += header.value;
    first = false;
  }
  return result;
}

bool responseAllowsKeepAlive(const ResponseHead& head) {
  const std::string connection = toLower(headerValues(head.headers, "connection"));
  if (headerHasToken(connection, "close")) return false;
  if (head.httpMinorVersion == 0) return headerHasToken(connection, "keep-alive");
  return true;
}

std::chrono::milliseconds requestTimeoutFromEnvironment() {
  const auto raw = envValue("NITRO_UI_NETWORKING_TIMEOUT_MS");
  if (!raw) return std::chrono::milliseconds(30000);
  unsigned long long value = 0;
  for (const char character : *raw) {
    if (character < '0' || character > '9') {
      throw std::runtime_error("Invalid NITRO_UI_NETWORKING_TIMEOUT_MS: expected a positive integer.");
    }
    if (value > static_cast<unsigned long long>(kMaxRequestTimeoutMs / 10)) {
      throw std::runtime_error("Invalid NITRO_UI_NETWORKING_TIMEOUT_MS: timeout is too large.");
    }
    value = value * 10 + static_cast<unsigned long long>(character - '0');
    if (value > static_cast<unsigned long long>(kMaxRequestTimeoutMs)) {
      throw std::runtime_error("Invalid NITRO_UI_NETWORKING_TIMEOUT_MS: timeout is too large.");
    }
  }
  if (value == 0) {
    throw std::runtime_error("Invalid NITRO_UI_NETWORKING_TIMEOUT_MS: timeout must be positive.");
  }
  return std::chrono::milliseconds(static_cast<int64_t>(value));
}

HttpRuntimeConfig loadHttpRuntimeConfig() {
  HttpRuntimeConfig config;
  config.requestTimeout = requestTimeoutFromEnvironment();
  config.proxy = loadProxySettingsFromEnv();
  return config;
}

HttpRoute resolveHttpRoute(const ParsedUrl& target, const ProxySettings& settings) {
  HttpRoute route;
  const auto proxy = proxyForUrl(target.scheme, target.host, target.port, settings);
  if (proxy) {
    route.useProxy = true;
    route.tunnel = target.tls || proxy->isSocks();
    route.proxy = *proxy;
    route.poolKey = target.originKey + (route.tunnel ? "|proxy-tunnel|" : "|proxy|") + proxy->key;
  } else {
    route.poolKey = target.originKey + "|direct";
  }
  return route;
}

std::string formatRequestTarget(const ParsedUrl& target, const HttpRoute& route) {
  if (route.useProxy && !route.tunnel) {
    return target.scheme + "://" + target.hostHeader + target.target;
  }
  return target.target;
}

void connectTransport(Transport& transport, const ParsedUrl& target, const HttpRoute& route) {
  if (route.useProxy) {
    transport.connectViaProxy(target, route.proxy, route.tunnel);
  } else {
    transport.connect(target);
  }
}

Transport::Transport(const std::atomic<bool>* cancelled) : _cancelled(cancelled) {
  _timeout = requestTimeoutFromEnvironment();
  _deadline = std::chrono::steady_clock::now() + _timeout;
}

Transport::Transport(const std::atomic<bool>* cancelled, std::chrono::steady_clock::time_point deadline,
                     std::chrono::milliseconds timeout)
    : _cancelled(cancelled), _deadline(deadline), _timeout(timeout) {}

Transport::~Transport() {
  close();
}

void Transport::freePrimaryTls() {
  if (_sslInitialized) {
    mbedtls_ssl_free(&_ssl);
    _sslInitialized = false;
  }
  if (_confInitialized) {
    mbedtls_ssl_config_free(&_conf);
    _confInitialized = false;
  }
  if (_drbgInitialized) {
    mbedtls_ctr_drbg_free(&_drbg);
    _drbgInitialized = false;
  }
  if (_entropyInitialized) {
    mbedtls_entropy_free(&_entropy);
    _entropyInitialized = false;
  }
}

void Transport::freeOuterTls() {
  if (_outerSslInitialized) {
    mbedtls_ssl_free(&_outerSsl);
    _outerSslInitialized = false;
  }
  if (_outerConfInitialized) {
    mbedtls_ssl_config_free(&_outerConf);
    _outerConfInitialized = false;
  }
  if (_outerDrbgInitialized) {
    mbedtls_ctr_drbg_free(&_outerDrbg);
    _outerDrbgInitialized = false;
  }
  if (_outerEntropyInitialized) {
    mbedtls_entropy_free(&_outerEntropy);
    _outerEntropyInitialized = false;
  }
}

void Transport::close() {
  freePrimaryTls();
  freeOuterTls();
  if (_fd >= 0) {
    ::close(_fd);
    _fd = -1;
  }
  _tls = false;
  _outerActive = false;
  _innerActive = false;
  _buffer.clear();
  _offset = 0;
}

bool Transport::isCancelled() const {
  return _cancelled != nullptr && _cancelled->load();
}

[[noreturn]] void Transport::throwTimeout(const char* stage) {
  std::string message = "The request timed out after " + std::to_string(_timeout.count()) + " ms";
  if (stage != nullptr && stage[0] != '\0') message += std::string(" while ") + stage;
  message += ".";
  close();
  throw std::runtime_error(message);
}

void Transport::ensureRequestActive(const char* stage) {
  if (isCancelled()) throw std::runtime_error("The request was cancelled.");
  if (_deadline != std::chrono::steady_clock::time_point{} && std::chrono::steady_clock::now() >= _deadline) {
    throwTimeout(stage);
  }
}

void Transport::waitFd(int fd, short events, const char* stage, bool failOnHangup) {
  for (;;) {
    ensureRequestActive(stage);
    int waitMs = 100;
    if (_deadline != std::chrono::steady_clock::time_point{}) {
      const auto remaining =
          std::chrono::duration_cast<std::chrono::milliseconds>(_deadline - std::chrono::steady_clock::now()).count();
      if (remaining < waitMs) waitMs = remaining > 0 ? static_cast<int>(remaining) : 0;
    }
    if (waitMs <= 0) waitMs = 1;
    pollfd descriptor{fd, events, 0};
    const int result = ::poll(&descriptor, 1, waitMs);
    if (result > 0) {
      if (descriptor.revents & POLLNVAL) throw std::runtime_error("The connection is no longer valid.");
      if (failOnHangup && (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL))) {
        throw std::runtime_error("The connection failed while sending the request.");
      }
      return;
    }
    if (result < 0 && errno != EINTR) {
      throw std::runtime_error(std::string("Socket poll failed: ") + std::strerror(errno));
    }
  }
}

void Transport::waitSocket(short events, const char* stage) {
  waitFd(_fd, events, stage, (events & POLLOUT) != 0);
}

int Transport::bioSend(void* context, const unsigned char* data, size_t length) {
  auto* self = static_cast<Transport*>(context);
  if (self->isCancelled()) return MBEDTLS_ERR_NET_SEND_FAILED;
  const ssize_t sent = ::send(self->_fd, data, length, MSG_NOSIGNAL);
  if (sent >= 0) return static_cast<int>(sent);
  if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) return MBEDTLS_ERR_SSL_WANT_WRITE;
  return MBEDTLS_ERR_NET_SEND_FAILED;
}

int Transport::bioRecv(void* context, unsigned char* data, size_t length) {
  auto* self = static_cast<Transport*>(context);
  if (self->isCancelled()) return MBEDTLS_ERR_NET_RECV_FAILED;
  const ssize_t received = ::recv(self->_fd, data, length, 0);
  if (received >= 0) return static_cast<int>(received);
  if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) return MBEDTLS_ERR_SSL_WANT_READ;
  return MBEDTLS_ERR_NET_RECV_FAILED;
}

int Transport::tunnelBioSend(void* context, const unsigned char* data, size_t length) {
  auto* self = static_cast<Transport*>(context);
  if (self->isCancelled()) return MBEDTLS_ERR_NET_SEND_FAILED;
  const int result = mbedtls_ssl_write(&self->_outerSsl, data, length);
  if (result > 0) return result;
  if (result == MBEDTLS_ERR_SSL_WANT_READ) return MBEDTLS_ERR_SSL_WANT_READ;
  if (result == MBEDTLS_ERR_SSL_WANT_WRITE) return MBEDTLS_ERR_SSL_WANT_WRITE;
  return MBEDTLS_ERR_NET_SEND_FAILED;
}

int Transport::tunnelBioRecv(void* context, unsigned char* data, size_t length) {
  auto* self = static_cast<Transport*>(context);
  if (self->isCancelled()) return MBEDTLS_ERR_NET_RECV_FAILED;
  const int result = mbedtls_ssl_read(&self->_outerSsl, data, length);
  if (result > 0) return result;
  if (result == 0 || result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
  if (result == MBEDTLS_ERR_SSL_WANT_READ) return MBEDTLS_ERR_SSL_WANT_READ;
  if (result == MBEDTLS_ERR_SSL_WANT_WRITE) return MBEDTLS_ERR_SSL_WANT_WRITE;
  return MBEDTLS_ERR_NET_RECV_FAILED;
}

void Transport::startTls(const std::string& host) {
  startTlsSession(host, false, false);
}

void Transport::startTlsSession(const std::string& host, bool outer, bool viaOuter) {
  mbedtls_x509_crt* chain = caChain();
  if (chain == nullptr) throw std::runtime_error("CA certificates are unavailable.");
  if (outer) {
    freeOuterTls();
  } else {
    freePrimaryTls();
  }
  mbedtls_ssl_context& ssl = outer ? _outerSsl : _ssl;
  mbedtls_ssl_config& conf = outer ? _outerConf : _conf;
  mbedtls_entropy_context& entropy = outer ? _outerEntropy : _entropy;
  mbedtls_ctr_drbg_context& drbg = outer ? _outerDrbg : _drbg;
  bool& sslInitialized = outer ? _outerSslInitialized : _sslInitialized;
  bool& confInitialized = outer ? _outerConfInitialized : _confInitialized;
  bool& entropyInitialized = outer ? _outerEntropyInitialized : _entropyInitialized;
  bool& drbgInitialized = outer ? _outerDrbgInitialized : _drbgInitialized;

  mbedtls_ssl_init(&ssl);
  sslInitialized = true;
  mbedtls_ssl_config_init(&conf);
  confInitialized = true;
  mbedtls_entropy_init(&entropy);
  entropyInitialized = true;
  mbedtls_ctr_drbg_init(&drbg);
  drbgInitialized = true;

  static constexpr const char* personalization = "nitro-ui-networking";
  int result = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                     reinterpret_cast<const unsigned char*>(personalization),
                                     std::strlen(personalization));
  if (result != 0) throw std::runtime_error("Could not seed the TLS random generator: " + mbedtlsError(result));

  result = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                       MBEDTLS_SSL_PRESET_DEFAULT);
  if (result != 0) throw std::runtime_error("Could not configure TLS: " + mbedtlsError(result));
  mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
  mbedtls_ssl_conf_ca_chain(&conf, chain, nullptr);
  mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);

  result = mbedtls_ssl_setup(&ssl, &conf);
  if (result != 0) throw std::runtime_error("Could not create the TLS session: " + mbedtlsError(result));
  result = mbedtls_ssl_set_hostname(&ssl, host.c_str());
  if (result != 0) throw std::runtime_error("Could not set the TLS hostname: " + mbedtlsError(result));
  if (viaOuter) {
    mbedtls_ssl_set_bio(&ssl, this, &Transport::tunnelBioSend, &Transport::tunnelBioRecv, nullptr);
  } else {
    mbedtls_ssl_set_bio(&ssl, this, &Transport::bioSend, &Transport::bioRecv, nullptr);
  }

  for (;;) {
    ensureRequestActive("performing the TLS handshake");
    result = mbedtls_ssl_handshake(&ssl);
    if (result == 0) break;
    if (result == MBEDTLS_ERR_SSL_WANT_READ) {
      waitSocket(POLLIN, "performing the TLS handshake");
      continue;
    }
    if (result == MBEDTLS_ERR_SSL_WANT_WRITE) {
      waitSocket(POLLOUT, "performing the TLS handshake");
      continue;
    }
    ensureRequestActive("performing the TLS handshake");
    throw std::runtime_error("TLS handshake failed: " + mbedtlsError(result));
  }
}

void Transport::openSocket(const std::string& host, int port) {
  ensureRequestActive("connecting");
  int fds[2] = {-1, -1};
  if (::pipe(fds) != 0) {
    throw std::runtime_error(std::string("Could not create the resolver pipe: ") + std::strerror(errno));
  }
  fcntl(fds[0], F_SETFD, FD_CLOEXEC);
  fcntl(fds[1], F_SETFD, FD_CLOEXEC);

  auto job = std::make_shared<ResolveJob>();
  job->host = host;
  job->portText = std::to_string(port);
  job->hints.ai_family = AF_UNSPEC;
  job->hints.ai_socktype = SOCK_STREAM;
  job->readFd = fds[0];
  job->writeFd = fds[1];

  std::thread([job] {
    addrinfo* result = nullptr;
    const int status = getaddrinfo(job->host.c_str(), job->portText.c_str(), &job->hints, &result);
    std::lock_guard<std::mutex> lock(job->mutex);
    job->resolved = result;
    job->status = status;
    job->done = true;
    if (job->writeFd >= 0) {
      const char ready = 1;
      const ssize_t ignored = ::write(job->writeFd, &ready, 1);
      (void)ignored;
      ::close(job->writeFd);
      job->writeFd = -1;
    }
    if (job->abandoned) {
      if (job->resolved != nullptr) {
        freeaddrinfo(job->resolved);
        job->resolved = nullptr;
      }
      if (job->readFd >= 0) {
        ::close(job->readFd);
        job->readFd = -1;
      }
    }
  }).detach();

  addrinfo* resolved = nullptr;
  int gai = 0;
  try {
    for (;;) {
      waitFd(fds[0], POLLIN, "resolving host", false);
      char ready = 0;
      const ssize_t count = ::read(fds[0], &ready, 1);
      if (count > 0) break;
      if (count < 0 && errno == EINTR) continue;
      if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
      // The helper closed the pipe without a result.
      break;
    }
  } catch (...) {
    abandonResolve(job);
    throw;
  }

  {
    std::lock_guard<std::mutex> lock(job->mutex);
    resolved = job->resolved;
    job->resolved = nullptr;
    gai = job->status;
    job->abandoned = true;
    if (job->readFd >= 0) {
      ::close(job->readFd);
      job->readFd = -1;
    }
  }

  if (gai != 0 || resolved == nullptr) {
    if (resolved != nullptr) freeaddrinfo(resolved);
    const std::string detail = gai != 0 ? gai_strerror(gai) : "no usable address";
    throw std::runtime_error("Could not resolve host \"" + host + "\": " + detail);
  }
  ensureRequestActive("connecting");

  int lastError = 0;
  for (auto* address = resolved; address != nullptr; address = address->ai_next) {
    ensureRequestActive("connecting");
    const int fd = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (fd < 0) {
      lastError = errno;
      continue;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    const int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    bool connected = false;
    const int result = ::connect(fd, address->ai_addr, address->ai_addrlen);
    if (result == 0) {
      connected = true;
    } else if (errno == EINPROGRESS) {
      try {
        waitFd(fd, POLLOUT, "connecting", false);
      } catch (...) {
        ::close(fd);
        freeaddrinfo(resolved);
        throw;
      }
      int socketError = 0;
      socklen_t length = sizeof(socketError);
      if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &socketError, &length) == 0 && socketError == 0) {
        connected = true;
      } else {
        lastError = socketError != 0 ? socketError : errno;
      }
    } else {
      lastError = errno;
    }
    if (connected) {
      _fd = fd;
      break;
    }
    ::close(fd);
  }
  freeaddrinfo(resolved);

  if (_fd < 0) {
    const std::string reason = lastError != 0 ? std::strerror(lastError) : "no usable address";
    throw std::runtime_error("Could not connect to " + host + ": " + reason);
  }
}

void Transport::connect(const ParsedUrl& url) {
  close();
  ensureRequestActive("connecting");
  openSocket(url.host, url.port);
  _tls = url.tls;
  if (_tls) {
    try {
      startTls(url.host);
    } catch (...) {
      close();
      throw;
    }
  }
}

void Transport::readExactRaw(uint8_t* out, size_t size, const char* stage) {
  size_t received = 0;
  while (received < size) {
    if (_offset < _buffer.size()) {
      const size_t available = _buffer.size() - _offset;
      const size_t count = std::min(size - received, available);
      std::memcpy(out + received, _buffer.data() + _offset, count);
      _offset += count;
      received += count;
      if (_offset >= _buffer.size()) {
        _buffer.clear();
        _offset = 0;
      }
      continue;
    }
    ensureRequestActive(stage);
    const size_t count = readFromTransport(out + received, size - received);
    if (count == 0) throw std::runtime_error("The proxy closed the connection during the SOCKS5 handshake.");
    received += count;
  }
}

void Transport::socks5Connect(const ParsedUrl& url, const ProxyEndpoint& proxy) {
  const bool wantsCredentials = proxy.hasCredentials();
  std::vector<uint8_t> greeting;
  greeting.push_back(0x05);
  greeting.push_back(wantsCredentials ? 0x02 : 0x01);
  greeting.push_back(0x00);
  if (wantsCredentials) greeting.push_back(0x02);
  writeAll(greeting.data(), greeting.size());

  uint8_t methodReply[2] = {};
  readExactRaw(methodReply, sizeof(methodReply), "negotiating with the SOCKS5 proxy");
  if (methodReply[0] != 0x05) throw std::runtime_error("Invalid SOCKS5 proxy greeting.");
  if (methodReply[1] == 0xFF) throw std::runtime_error("SOCKS5 proxy rejected all authentication methods.");
  if (methodReply[1] == 0x02) {
    if (!wantsCredentials) throw std::runtime_error("SOCKS5 proxy requested username/password authentication.");
    if (proxy.username.size() > 255 || proxy.password.size() > 255) {
      throw std::runtime_error("SOCKS5 proxy credentials are too long.");
    }
    std::vector<uint8_t> auth;
    auth.push_back(0x01);
    auth.push_back(static_cast<uint8_t>(proxy.username.size()));
    auth.insert(auth.end(), proxy.username.begin(), proxy.username.end());
    auth.push_back(static_cast<uint8_t>(proxy.password.size()));
    auth.insert(auth.end(), proxy.password.begin(), proxy.password.end());
    writeAll(auth.data(), auth.size());
    uint8_t authReply[2] = {};
    readExactRaw(authReply, sizeof(authReply), "authenticating with the SOCKS5 proxy");
    if (authReply[0] != 0x01 || authReply[1] != 0x00) {
      throw std::runtime_error("SOCKS5 proxy authentication failed.");
    }
  } else if (methodReply[1] != 0x00) {
    throw std::runtime_error("SOCKS5 proxy selected an unsupported authentication method.");
  }

  std::vector<uint8_t> request;
  request.push_back(0x05);
  request.push_back(0x01); // CONNECT
  request.push_back(0x00);
  in_addr ipv4{};
  in6_addr ipv6{};
  if (inet_pton(AF_INET, url.host.c_str(), &ipv4) == 1) {
    request.push_back(0x01);
    const auto* bytes = reinterpret_cast<const uint8_t*>(&ipv4);
    request.insert(request.end(), bytes, bytes + 4);
  } else if (inet_pton(AF_INET6, url.host.c_str(), &ipv6) == 1) {
    request.push_back(0x04);
    const auto* bytes = reinterpret_cast<const uint8_t*>(&ipv6);
    request.insert(request.end(), bytes, bytes + 16);
  } else {
    if (url.host.empty() || url.host.size() > 255) {
      throw std::runtime_error("SOCKS5 target host name is invalid.");
    }
    request.push_back(0x03);
    request.push_back(static_cast<uint8_t>(url.host.size()));
    request.insert(request.end(), url.host.begin(), url.host.end());
  }
  request.push_back(static_cast<uint8_t>((url.port >> 8) & 0xFF));
  request.push_back(static_cast<uint8_t>(url.port & 0xFF));
  writeAll(request.data(), request.size());

  uint8_t replyHead[4] = {};
  readExactRaw(replyHead, sizeof(replyHead), "connecting through the SOCKS5 proxy");
  if (replyHead[0] != 0x05) throw std::runtime_error("Invalid SOCKS5 proxy reply.");
  if (replyHead[1] != 0x00) {
    throw std::runtime_error("SOCKS5 proxy CONNECT failed with status " + std::to_string(replyHead[1]) + ".");
  }
  size_t addressLength = 0;
  if (replyHead[3] == 0x01) {
    addressLength = 4;
  } else if (replyHead[3] == 0x04) {
    addressLength = 16;
  } else if (replyHead[3] == 0x03) {
    uint8_t length = 0;
    readExactRaw(&length, 1, "connecting through the SOCKS5 proxy");
    addressLength = length;
  } else {
    throw std::runtime_error("Invalid SOCKS5 proxy reply address type.");
  }
  std::vector<uint8_t> discard(addressLength + 2);
  if (!discard.empty()) readExactRaw(discard.data(), discard.size(), "connecting through the SOCKS5 proxy");
}

void Transport::connectViaProxy(const ParsedUrl& url, const ProxyEndpoint& proxy, bool tunnel) {
  close();
  ensureRequestActive("connecting");
  openSocket(proxy.host, proxy.port);
  try {
    if (proxy.isSocks()) {
      _tls = false;
      socks5Connect(url, proxy);
      if (url.tls) {
        _tls = true;
        startTls(url.host);
      }
      return;
    }

    _tls = false;
    if (proxy.isTls()) {
      startTlsSession(proxy.host, true, false);
      _outerActive = true;
      _tls = true;
    }
    if (tunnel) {
      const std::string targetAuthority =
          (url.host.find(':') != std::string::npos ? "[" + url.host + "]" : url.host) + ":" +
          std::to_string(url.port);
      std::string head = "CONNECT " + targetAuthority + " HTTP/1.1\r\n";
      head += "Host: " + targetAuthority + "\r\n";
      head += "Proxy-Connection: keep-alive\r\n";
      if (proxy.hasAuthorization()) head += "Proxy-Authorization: " + proxy.authorization + "\r\n";
      head += "\r\n";
      writeAll(head);
      const ResponseHead response = readHead();
      if (response.status < 200 || response.status >= 300) {
        const int status = response.status;
        close();
        throw std::runtime_error("HTTP proxy CONNECT failed with status " + std::to_string(status) + ".");
      }
      if (_offset < _buffer.size()) {
        close();
        throw std::runtime_error("HTTP proxy returned unexpected bytes after CONNECT.");
      }
      _buffer.clear();
      _offset = 0;
      _tls = true;
      const bool overProxyTls = proxy.isTls();
      startTlsSession(url.host, false, overProxyTls);
      _innerActive = overProxyTls;
    }
  } catch (...) {
    close();
    throw;
  }
}

void Transport::writeAll(const std::string& data) {
  writeAll(reinterpret_cast<const uint8_t*>(data.data()), data.size());
}

void Transport::writeAll(const uint8_t* bytes, size_t size) {
  size_t written = 0;
  while (written < size) {
    ensureRequestActive("sending the request");
    if (_tls) {
      const int result = mbedtls_ssl_write(&activeTls(), bytes + written, size - written);
      if (result > 0) {
        written += static_cast<size_t>(result);
        continue;
      }
      if (result == MBEDTLS_ERR_SSL_WANT_READ) {
        waitSocket(POLLIN, "sending the request");
        continue;
      }
      if (result == MBEDTLS_ERR_SSL_WANT_WRITE) {
        waitSocket(POLLOUT, "sending the request");
        continue;
      }
      ensureRequestActive("sending the request");
      throw std::runtime_error("TLS write failed: " + mbedtlsError(result));
    }
    const ssize_t sent = ::send(_fd, bytes + written, size - written, MSG_NOSIGNAL);
    if (sent > 0) {
      written += static_cast<size_t>(sent);
      continue;
    }
    if (sent < 0 && errno == EINTR) continue;
    if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      waitSocket(POLLOUT, "sending the request");
      continue;
    }
    throw std::runtime_error(std::string("Failed to send the request: ") + std::strerror(errno));
  }
}

size_t Transport::readFromTransport(uint8_t* out, size_t maxSize) {
  for (;;) {
    ensureRequestActive("reading the response");
    if (_tls) {
      const int result = mbedtls_ssl_read(&activeTls(), out, maxSize);
      if (result > 0) return static_cast<size_t>(result);
      if (result == 0 || result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || result == MBEDTLS_ERR_SSL_CONN_EOF) return 0;
      if (result == MBEDTLS_ERR_SSL_WANT_READ) {
        waitSocket(POLLIN, "reading the response");
        continue;
      }
      if (result == MBEDTLS_ERR_SSL_WANT_WRITE) {
        waitSocket(POLLOUT, "reading the response");
        continue;
      }
      ensureRequestActive("reading the response");
      throw std::runtime_error("TLS read failed: " + mbedtlsError(result));
    }
    const ssize_t received = ::recv(_fd, out, maxSize, 0);
    if (received >= 0) return static_cast<size_t>(received);
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      waitSocket(POLLIN, "reading the response");
      continue;
    }
    throw std::runtime_error(std::string("Failed to read the response: ") + std::strerror(errno));
  }
}

bool Transport::fillBuffer() {
  if (_offset > 0) {
    _buffer.erase(_buffer.begin(), _buffer.begin() + static_cast<std::ptrdiff_t>(_offset));
    _offset = 0;
  }
  uint8_t temporary[16384];
  const size_t read = readFromTransport(temporary, sizeof(temporary));
  if (read == 0) return false;
  _buffer.insert(_buffer.end(), temporary, temporary + read);
  return true;
}

ResponseHead Transport::readHead() {
  for (;;) {
    ensureRequestActive("reading the response headers");
    size_t headerEnd = std::string::npos;
    if (_offset < _buffer.size()) {
      const uint8_t* begin = _buffer.data() + _offset;
      const size_t length = _buffer.size() - _offset;
      for (size_t index = 0; index + 3 < length; ++index) {
        if (begin[index] == '\r' && begin[index + 1] == '\n' && begin[index + 2] == '\r' && begin[index + 3] == '\n') {
          headerEnd = index;
          break;
        }
      }
      if (headerEnd != std::string::npos) {
        const std::string_view raw(reinterpret_cast<const char*>(begin), headerEnd);
        _offset += headerEnd + 4;
        ResponseHead head = parseHead(raw);
        if (head.status >= 100 && head.status < 200 && head.status != 101) continue;
        return head;
      }
    }
    if (_buffer.size() - _offset > kMaxHeaderBytes) {
      throw std::runtime_error("The HTTP response headers are too large.");
    }
    if (!fillBuffer()) {
      if (_offset >= _buffer.size()) throw std::runtime_error("The connection closed before an HTTP response was received.");
      throw std::runtime_error("The connection closed before the HTTP response headers were complete.");
    }
  }
}

size_t Transport::readRaw(uint8_t* out, size_t maxSize) {
  if (maxSize == 0) return 0;
  ensureRequestActive("reading the response body");
  if (_offset < _buffer.size()) {
    const size_t available = _buffer.size() - _offset;
    const size_t count = std::min(maxSize, available);
    std::memcpy(out, _buffer.data() + _offset, count);
    _offset += count;
    if (_offset >= _buffer.size()) {
      _buffer.clear();
      _offset = 0;
    }
    return count;
  }
  return readFromTransport(out, maxSize);
}

void Transport::resetForRequest(const std::atomic<bool>* cancelled, std::chrono::steady_clock::time_point deadline,
                                std::chrono::milliseconds timeout) {
  _cancelled = cancelled;
  _deadline = deadline;
  _timeout = timeout;
  _buffer.clear();
  _offset = 0;
}

bool Transport::verifyIdleAlive() {
  if (_fd < 0) return false;
  if (hasBufferedBytes()) return false;
  if (_tls && (_sslInitialized || _outerSslInitialized) && mbedtls_ssl_check_pending(&activeTls()) != 0) return false;
  for (;;) {
    pollfd descriptor{_fd, POLLIN, 0};
    const int result = ::poll(&descriptor, 1, 0);
    if (result < 0 && errno == EINTR) continue;
    if (result < 0) return false;
    return result == 0;
  }
}

void Transport::prepareForIdle() {
  _cancelled = nullptr;
  _deadline = {};
  _buffer.clear();
  _offset = 0;
}

void Transport::setPoolIdentity(std::string key, uint64_t generation) {
  _poolKey = std::move(key);
  _poolGeneration = generation;
}

std::unique_ptr<Transport> acquireConnection(const std::string& poolKey, const std::atomic<bool>* cancelled,
                                             std::chrono::steady_clock::time_point deadline,
                                             std::chrono::milliseconds timeout, bool& reused,
                                             const std::function<void(Transport&)>& connect) {
  auto& pool = connectionPool();
  reused = false;
  for (;;) {
    std::unique_ptr<Transport> candidate;
    uint64_t generation = 0;
    {
      std::lock_guard<std::mutex> lock(pool.mutex);
      generation = pool.generation;
      const auto found = pool.idle.find(poolKey);
      if (found != pool.idle.end() && !found->second.empty()) {
        candidate = std::move(found->second.back());
        found->second.pop_back();
        if (found->second.empty()) pool.idle.erase(found);
        --pool.count;
      }
    }
    if (!candidate) {
      auto created = std::make_unique<Transport>(cancelled, deadline, timeout);
      created->setPoolIdentity(poolKey, generation);
      connect(*created);
      return created;
    }
    if (candidate->poolGeneration() == generation && candidate->verifyIdleAlive()) {
      candidate->resetForRequest(cancelled, deadline, timeout);
      candidate->setPoolIdentity(poolKey, generation);
      reused = true;
      return candidate;
    }
    // The idle socket was closed or came from a shut-down pool generation; try the next one.
  }
}

void releaseConnection(std::unique_ptr<Transport> transport) {
  if (!transport || !transport->isOpen() || transport->poolKey().empty()) return;
  if (transport->hasBufferedBytes()) return;
  auto& pool = connectionPool();
  std::lock_guard<std::mutex> lock(pool.mutex);
  if (transport->poolGeneration() != pool.generation) return;
  if (pool.count >= kMaxIdleConnections) return;
  auto& idle = pool.idle[transport->poolKey()];
  if (idle.size() >= kMaxIdlePerOrigin) return;
  transport->prepareForIdle();
  idle.push_back(std::move(transport));
  ++pool.count;
}

void shutdownConnections() {
  auto& pool = connectionPool();
  std::unordered_map<std::string, std::vector<std::unique_ptr<Transport>>> old;
  {
    std::lock_guard<std::mutex> lock(pool.mutex);
    ++pool.generation;
    old.swap(pool.idle);
    pool.count = 0;
  }
  old.clear();
}

size_t idleConnectionCount() {
  auto& pool = connectionPool();
  std::lock_guard<std::mutex> lock(pool.mutex);
  return pool.count;
}

BodyReader::BodyReader(Transport& transport, const ResponseHead& head, bool isHeadRequest) : _transport(transport) {
  if (isHeadRequest || head.status == 204 || head.status == 205 || head.status == 304 ||
      (head.status >= 100 && head.status < 200)) {
    _mode = Mode::None;
    return;
  }
  const std::string transferEncoding = toLower(headerValues(head.headers, "transfer-encoding"));
  if (transferEncoding.find("chunked") != std::string::npos) {
    _mode = Mode::Chunked;
    _chunked = true;
  } else {
    const std::string contentLength = headerValues(head.headers, "content-length");
    if (!contentLength.empty()) {
      const std::string trimmed = trimHeaderValue(contentLength);
      if (trimmed.empty() || trimmed.find_first_not_of("0123456789") != std::string::npos) {
        throw std::runtime_error("Invalid Content-Length header in HTTP response.");
      }
      size_t length = 0;
      for (const char character : trimmed) {
        if (length > (static_cast<size_t>(-1) - 9) / 10) throw std::runtime_error("The response body is too large.");
        length = length * 10 + static_cast<size_t>(character - '0');
      }
      _mode = Mode::Length;
      _remaining = length;
    } else {
      _mode = Mode::UntilClose;
    }
  }

  const auto codings = parseContentEncoding(headerValues(head.headers, "content-encoding"));
  if (!codings.empty()) _decoder = std::make_unique<ContentDecoder>(codings);
}

bool BodyReader::readExactOrThrow(uint8_t* out, size_t size) {
  size_t received = 0;
  while (received < size) {
    const size_t count = _transport.readRaw(out + received, size - received);
    if (count == 0) return false;
    received += count;
  }
  return true;
}

bool BodyReader::readLine(std::string& line, size_t maxLength) {
  line.clear();
  for (;;) {
    uint8_t byte = 0;
    if (!readExactOrThrow(&byte, 1)) return false;
    if (byte == '\n') break;
    if (line.size() >= maxLength) throw std::runtime_error("Invalid chunked response line.");
    line.push_back(static_cast<char>(byte));
  }
  if (!line.empty() && line.back() == '\r') line.pop_back();
  return true;
}

size_t BodyReader::readRawFramed(uint8_t* out, size_t maxSize) {
  switch (_mode) {
    case Mode::None:
      return 0;
    case Mode::Length: {
      if (_remaining == 0) return 0;
      const size_t want = std::min(maxSize, _remaining);
      const size_t received = _transport.readRaw(out, want);
      if (received == 0) throw std::runtime_error("The connection closed before the response body was complete.");
      _remaining -= received;
      return received;
    }
    case Mode::UntilClose:
      return _transport.readRaw(out, maxSize);
    case Mode::Chunked:
      for (;;) {
        if (_chunkDone) return 0;
        if (_chunkRemaining > 0) {
          const size_t want = std::min(maxSize, _chunkRemaining);
          const size_t received = _transport.readRaw(out, want);
          if (received == 0) throw std::runtime_error("The connection closed in the middle of a chunked response body.");
          _chunkRemaining -= received;
          if (_chunkRemaining == 0) _needChunkCrlf = true;
          return received;
        }
        if (_needChunkCrlf) {
          uint8_t crlf[2] = {};
          if (!readExactOrThrow(crlf, 2) || crlf[0] != '\r' || crlf[1] != '\n') {
            throw std::runtime_error("Invalid chunked response framing.");
          }
          _needChunkCrlf = false;
        }
        std::string line;
        if (!readLine(line, 4096)) throw std::runtime_error("The connection closed before a chunk size was received.");
        const auto semicolon = line.find(';');
        std::string sizeText = trimHeaderValue(semicolon == std::string::npos ? line : line.substr(0, semicolon));
        if (sizeText.empty()) throw std::runtime_error("Invalid chunked response size.");
        size_t chunkSize = 0;
        for (const char character : sizeText) {
          const int digit = hexDigit(character);
          if (digit < 0) throw std::runtime_error("Invalid chunked response size.");
          if (chunkSize > (static_cast<size_t>(-1) >> 4)) throw std::runtime_error("Chunk size is too large.");
          chunkSize = (chunkSize << 4) | static_cast<size_t>(digit);
        }
        if (chunkSize == 0) {
          for (;;) {
            std::string trailer;
            if (!readLine(trailer, 8192)) throw std::runtime_error("The connection closed before chunked trailers ended.");
            if (trailer.empty()) break;
          }
          _chunkDone = true;
          return 0;
        }
        _chunkRemaining = chunkSize;
      }
  }
  return 0;
}

size_t BodyReader::read(uint8_t* out, size_t maxSize) {
  if (maxSize == 0) return 0;
  if (_complete) return 0;
  _transport.ensureRequestActive("reading the response body");
  if (_decoder) {
    const size_t decoded = _decoder->read(out, maxSize, [this](uint8_t* buffer, size_t size) {
      return readRawFramed(buffer, size);
    });
    if (decoded > 0) return decoded;
    if (_mode != Mode::UntilClose) {
      std::array<uint8_t, 4096> discard{};
      for (;;) {
        _transport.ensureRequestActive("finishing the response body");
        if (readRawFramed(discard.data(), discard.size()) == 0) break;
      }
    }
    _complete = true;
    return 0;
  }
  const size_t received = readRawFramed(out, maxSize);
  if (received == 0) _complete = true;
  return received;
}

bool BodyReader::canReuseConnection() const {
  return _complete && _mode != Mode::UntilClose;
}

namespace {

struct GetResult {
  int status = 0;
  std::string body;
};

GetResult requestWithStatus(const std::string& method, const std::string& url, const std::string& contentType,
                            const std::string& body, const std::atomic<bool>* cancelled,
                            std::chrono::milliseconds timeout) {
  if (timeout.count() <= 0) throw std::runtime_error("The request timeout must be positive.");
  const HttpRuntimeConfig config = loadHttpRuntimeConfig();
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  auto isCancelled = [cancelled] { return cancelled != nullptr && cancelled->load(); };
  std::string current = url;
  std::string currentMethod = method;
  std::string currentContentType = contentType;
  std::string currentBody = body;
  for (int redirects = 0; redirects <= 20; ++redirects) {
    if (isCancelled()) throw std::runtime_error("The request was cancelled.");
    const ParsedUrl parsed = parseUrl(current);
    const HttpRoute route = resolveHttpRoute(parsed, config.proxy);
    std::unique_ptr<Transport> transport;
    bool reused = false;
    ResponseHead responseHead;
    for (int attempt = 0;; ++attempt) {
      if (isCancelled()) throw std::runtime_error("The request was cancelled.");
      transport = acquireConnection(route.poolKey, cancelled, deadline, timeout, reused,
                                    [&](Transport& candidate) { connectTransport(candidate, parsed, route); });
      try {
        const bool sendsBody = currentMethod != "GET" || !currentBody.empty();
        std::string request = currentMethod + " " + formatRequestTarget(parsed, route) + " HTTP/1.1\r\n";
        request += "Host: " + parsed.hostHeader + "\r\n";
        request += "Connection: keep-alive\r\n";
        if (route.useProxy && !route.tunnel) {
          request += "Proxy-Connection: keep-alive\r\n";
          if (route.proxy.hasAuthorization()) request += "Proxy-Authorization: " + route.proxy.authorization + "\r\n";
        }
        request += "Accept: */*\r\n";
        request += "Accept-Encoding: gzip, deflate, br\r\n";
        if (sendsBody) {
          if (!currentContentType.empty()) request += "Content-Type: " + currentContentType + "\r\n";
          request += "Content-Length: " + std::to_string(currentBody.size()) + "\r\n";
        }
        const std::string cookies = cookieJar().cookieHeader(parsed.host, parsed.tls, parsed.target);
        if (!cookies.empty()) request += "Cookie: " + cookies + "\r\n";
        request += "\r\n";
        if (sendsBody) request += currentBody;
        transport->writeAll(request);
        responseHead = transport->readHead();
        break;
      } catch (...) {
        if (attempt == 0 && reused && !isCancelled() && std::chrono::steady_clock::now() < deadline) {
          continue;
        }
        throw;
      }
    }

    for (const auto& header : responseHead.headers) {
      if (toLower(header.name) == "set-cookie") {
        cookieJar().storeFromSetCookie(parsed.host, parsed.tls, parsed.target, header.value);
      }
    }

    const std::string location = headerValues(responseHead.headers, "location");
    if (isRedirectStatus(responseHead.status) && !location.empty()) {
      if (redirects >= 20) throw std::runtime_error("Too many redirects.");
      // 303 always drops the body, and 301/302 HTTP clients conventionally turn a
      // POST into a GET. 307/308 replay the method and body unchanged.
      if (responseHead.status == 303 ||
          ((responseHead.status == 301 || responseHead.status == 302) && currentMethod != "GET")) {
        currentMethod = "GET";
        currentBody.clear();
        currentContentType.clear();
      }
      current = resolveLocation(current, location);
      continue;
    }

    std::string responseBody;
    bool reusable = false;
    {
      BodyReader reader(*transport, responseHead, false);
      std::array<uint8_t, 64 * 1024> buffer{};
      for (;;) {
        if (isCancelled()) throw std::runtime_error("The request was cancelled.");
        const size_t read = reader.read(buffer.data(), buffer.size());
        if (read == 0) break;
        responseBody.append(reinterpret_cast<const char*>(buffer.data()), read);
      }
      reusable = reader.canReuseConnection() && responseAllowsKeepAlive(responseHead);
    }
    if (reusable) releaseConnection(std::move(transport));
    return GetResult{responseHead.status, std::move(responseBody)};
  }
  throw std::runtime_error("Too many redirects.");
}

} // namespace

std::vector<uint8_t> downloadBytes(const std::string& url, const std::atomic<bool>* cancelled) {
  const HttpRuntimeConfig config = loadHttpRuntimeConfig();
  GetResult result = requestWithStatus("GET", url, {}, {}, cancelled, config.requestTimeout);
  if (result.status < 200 || result.status >= 300) {
    throw std::runtime_error("Could not read FormData file (HTTP " + std::to_string(result.status) + "): " + url);
  }
  return std::vector<uint8_t>(result.body.begin(), result.body.end());
}

HttpResponse get(const std::string& url, const std::atomic<bool>* cancelled, std::chrono::milliseconds timeout) {
  GetResult result = requestWithStatus("GET", url, {}, {}, cancelled, timeout);
  HttpResponse response;
  response.status = result.status;
  response.body = std::move(result.body);
  return response;
}

HttpResponse post(const std::string& url, const std::string& contentType, const std::string& body,
                  const std::atomic<bool>* cancelled, std::chrono::milliseconds timeout) {
  GetResult result = requestWithStatus("POST", url, contentType, body, cancelled, timeout);
  HttpResponse response;
  response.status = result.status;
  response.body = std::move(result.body);
  return response;
}

} // namespace margelo::nitro::networking::harmony::http
