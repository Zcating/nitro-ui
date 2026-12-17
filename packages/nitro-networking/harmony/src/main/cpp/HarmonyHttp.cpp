#include "HarmonyHttp.hpp"

#include "CaBundle.hpp"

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
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace margelo::nitro::networking::harmony::http {
namespace {

  constexpr size_t kMaxHeaderBytes = 256 * 1024;
  constexpr size_t kMaxHeaderLines = 512;

  std::string mbedtlsError(int code) {
    char buffer[256] = {};
    mbedtls_strerror(code, buffer, sizeof(buffer));
    return std::string(buffer);
  }

  mbedtls_x509_crt* caChain() {
    static std::once_flag once;
    static mbedtls_x509_crt chain;
    static int parseResult = 0;
    std::call_once(once, [] {
      mbedtls_x509_crt_init(&chain);
      parseResult = mbedtls_x509_crt_parse(&chain,
                                           reinterpret_cast<const unsigned char*>(
                                               ::margelo::nitro::nitrofetchwebsockets::kCacertPemData),
                                           ::margelo::nitro::nitrofetchwebsockets::kCacertPemLen + 1);
    });
    if (parseResult < 0) {
      throw std::runtime_error("Could not parse the CA certificate bundle: " + mbedtlsError(parseResult));
    }
    return &chain;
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

  bool containsIgnoreCase(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return true;
    if (haystack.size() < needle.size()) return false;
    for (size_t index = 0; index + needle.size() <= haystack.size(); ++index) {
      if (startsWithIgnoreCase(haystack.substr(index), needle)) return true;
    }
    return false;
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
  url.originKey = url.scheme + "://" + toLower(url.host) + ":" + std::to_string(url.port);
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

Transport::Transport(const std::atomic<bool>* cancelled) : _cancelled(cancelled) {}

Transport::~Transport() {
  close();
}

void Transport::close() {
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
  if (_fd >= 0) {
    ::close(_fd);
    _fd = -1;
  }
  _buffer.clear();
  _offset = 0;
}

bool Transport::isCancelled() const {
  return _cancelled != nullptr && _cancelled->load();
}

void Transport::checkCancelled() const {
  if (isCancelled()) throw std::runtime_error("The request was cancelled.");
}

void Transport::waitSocket(short events) {
  for (;;) {
    checkCancelled();
    pollfd descriptor{_fd, events, 0};
    const int result = ::poll(&descriptor, 1, 100);
    if (result > 0) {
      if (descriptor.revents & POLLNVAL) throw std::runtime_error("The connection is no longer valid.");
      if (events == POLLOUT && (descriptor.revents & (POLLERR | POLLHUP))) {
        throw std::runtime_error("The connection failed while sending the request.");
      }
      return;
    }
    if (result < 0 && errno != EINTR) {
      throw std::runtime_error(std::string("Socket poll failed: ") + std::strerror(errno));
    }
  }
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

void Transport::startTls(const std::string& host) {
  if (caChain() == nullptr) throw std::runtime_error("CA certificates are unavailable.");
  mbedtls_ssl_init(&_ssl);
  _sslInitialized = true;
  mbedtls_ssl_config_init(&_conf);
  _confInitialized = true;
  mbedtls_entropy_init(&_entropy);
  _entropyInitialized = true;
  mbedtls_ctr_drbg_init(&_drbg);
  _drbgInitialized = true;

  static constexpr const char* personalization = "nitro-ui-networking";
  int result = mbedtls_ctr_drbg_seed(&_drbg, mbedtls_entropy_func, &_entropy,
                                     reinterpret_cast<const unsigned char*>(personalization),
                                     std::strlen(personalization));
  if (result != 0) throw std::runtime_error("Could not seed the TLS random generator: " + mbedtlsError(result));

  result = mbedtls_ssl_config_defaults(&_conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                       MBEDTLS_SSL_PRESET_DEFAULT);
  if (result != 0) throw std::runtime_error("Could not configure TLS: " + mbedtlsError(result));
  mbedtls_ssl_conf_authmode(&_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
  mbedtls_ssl_conf_ca_chain(&_conf, caChain(), nullptr);
  mbedtls_ssl_conf_rng(&_conf, mbedtls_ctr_drbg_random, &_drbg);

  result = mbedtls_ssl_setup(&_ssl, &_conf);
  if (result != 0) throw std::runtime_error("Could not create the TLS session: " + mbedtlsError(result));
  result = mbedtls_ssl_set_hostname(&_ssl, host.c_str());
  if (result != 0) throw std::runtime_error("Could not set the TLS hostname: " + mbedtlsError(result));
  mbedtls_ssl_set_bio(&_ssl, this, &Transport::bioSend, &Transport::bioRecv, nullptr);

  for (;;) {
    checkCancelled();
    result = mbedtls_ssl_handshake(&_ssl);
    if (result == 0) break;
    if (result == MBEDTLS_ERR_SSL_WANT_READ) {
      waitSocket(POLLIN);
      continue;
    }
    if (result == MBEDTLS_ERR_SSL_WANT_WRITE) {
      waitSocket(POLLOUT);
      continue;
    }
    checkCancelled();
    throw std::runtime_error("TLS handshake failed: " + mbedtlsError(result));
  }
}

void Transport::connect(const ParsedUrl& url) {
  close();
  checkCancelled();

  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* resolved = nullptr;
  const std::string portText = std::to_string(url.port);
  const int gai = getaddrinfo(url.host.c_str(), portText.c_str(), &hints, &resolved);
  if (gai != 0) {
    throw std::runtime_error("Could not resolve host \"" + url.host + "\": " + gai_strerror(gai));
  }

  int lastError = 0;
  for (auto* address = resolved; address != nullptr; address = address->ai_next) {
    const int fd = ::socket(address->ai_family, address->ai_socktype | SOCK_CLOEXEC, address->ai_protocol);
    if (fd < 0) {
      lastError = errno;
      continue;
    }
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    const int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    bool connected = false;
    const int result = ::connect(fd, address->ai_addr, address->ai_addrlen);
    if (result == 0) {
      connected = true;
    } else if (errno == EINPROGRESS) {
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
      for (;;) {
        if (isCancelled()) {
          ::close(fd);
          freeaddrinfo(resolved);
          throw std::runtime_error("The request was cancelled.");
        }
        const auto remaining = deadline - std::chrono::steady_clock::now();
        if (remaining <= std::chrono::seconds(0)) {
          lastError = ETIMEDOUT;
          break;
        }
        pollfd descriptor{fd, POLLOUT, 0};
        const int polled = ::poll(&descriptor, 1, 100);
        if (polled > 0) {
          int socketError = 0;
          socklen_t length = sizeof(socketError);
          if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &socketError, &length) == 0 && socketError == 0) {
            connected = true;
          } else {
            lastError = socketError != 0 ? socketError : errno;
          }
          break;
        }
        if (polled < 0 && errno != EINTR) {
          lastError = errno;
          break;
        }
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
    throw std::runtime_error("Could not connect to " + url.host + ": " + reason);
  }
  _tls = url.tls;
  if (_tls) startTls(url.host);
}

void Transport::writeAll(const std::string& data) {
  writeAll(reinterpret_cast<const uint8_t*>(data.data()), data.size());
}

void Transport::writeAll(const uint8_t* bytes, size_t size) {
  size_t written = 0;
  while (written < size) {
    checkCancelled();
    if (_tls) {
      const int result = mbedtls_ssl_write(&_ssl, bytes + written, size - written);
      if (result > 0) {
        written += static_cast<size_t>(result);
        continue;
      }
      if (result == MBEDTLS_ERR_SSL_WANT_READ) {
        waitSocket(POLLIN);
        continue;
      }
      if (result == MBEDTLS_ERR_SSL_WANT_WRITE) {
        waitSocket(POLLOUT);
        continue;
      }
      checkCancelled();
      throw std::runtime_error("TLS write failed: " + mbedtlsError(result));
    }
    const ssize_t sent = ::send(_fd, bytes + written, size - written, MSG_NOSIGNAL);
    if (sent > 0) {
      written += static_cast<size_t>(sent);
      continue;
    }
    if (sent < 0 && errno == EINTR) continue;
    if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      waitSocket(POLLOUT);
      continue;
    }
    throw std::runtime_error(std::string("Failed to send the request: ") + std::strerror(errno));
  }
}

size_t Transport::readFromTransport(uint8_t* out, size_t maxSize) {
  for (;;) {
    checkCancelled();
    if (_tls) {
      const int result = mbedtls_ssl_read(&_ssl, out, maxSize);
      if (result > 0) return static_cast<size_t>(result);
      if (result == 0 || result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || result == MBEDTLS_ERR_SSL_CONN_EOF) return 0;
      checkCancelled();
      if (result == MBEDTLS_ERR_SSL_WANT_READ) {
        waitSocket(POLLIN);
        continue;
      }
      if (result == MBEDTLS_ERR_SSL_WANT_WRITE) {
        waitSocket(POLLOUT);
        continue;
      }
      throw std::runtime_error("TLS read failed: " + mbedtlsError(result));
    }
    const ssize_t received = ::recv(_fd, out, maxSize, 0);
    if (received >= 0) return static_cast<size_t>(received);
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      waitSocket(POLLIN);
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
    return;
  }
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
    return;
  }
  _mode = Mode::UntilClose;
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

size_t BodyReader::read(uint8_t* out, size_t maxSize) {
  if (maxSize == 0) return 0;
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

std::vector<uint8_t> downloadBytes(const std::string& url, const std::atomic<bool>* cancelled) {
  std::string current = url;
  for (int redirects = 0; redirects <= 20; ++redirects) {
    const ParsedUrl parsed = parseUrl(current);
    Transport transport(cancelled);
    transport.connect(parsed);
    std::string request = "GET " + parsed.target + " HTTP/1.1\r\n";
    request += "Host: " + parsed.hostHeader + "\r\n";
    request += "Connection: close\r\n";
    request += "Accept: */*\r\n";
    request += "\r\n";
    transport.writeAll(request);
    const ResponseHead head = transport.readHead();
    const std::string location = headerValues(head.headers, "location");
    if (isRedirectStatus(head.status) && !location.empty()) {
      if (redirects >= 20) throw std::runtime_error("Too many redirects.");
      current = resolveLocation(current, location);
      continue;
    }
    if (head.status < 200 || head.status >= 300) {
      throw std::runtime_error("Could not read FormData file (HTTP " + std::to_string(head.status) + "): " + url);
    }
    BodyReader reader(transport, head, false);
    std::vector<uint8_t> body;
    std::array<uint8_t, 64 * 1024> buffer{};
    for (;;) {
      const size_t read = reader.read(buffer.data(), buffer.size());
      if (read == 0) break;
      body.insert(body.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(read));
    }
    return body;
  }
  throw std::runtime_error("Too many redirects.");
}

} // namespace margelo::nitro::networking::harmony::http
