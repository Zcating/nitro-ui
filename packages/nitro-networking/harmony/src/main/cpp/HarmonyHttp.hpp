#pragma once

#include "HttpDecoding.hpp"
#include "HttpProxy.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ssl.h>

namespace margelo::nitro::networking::harmony::http {

struct ParsedUrl {
  std::string scheme;
  std::string host;
  int port = 0;
  std::string target = "/";
  std::string hostHeader;
  std::string originKey;
  bool tls = false;
};

struct HttpRuntimeConfig {
  std::chrono::milliseconds requestTimeout{30000};
  ProxySettings proxy;
};

ParsedUrl parseUrl(const std::string& input);
std::string resolveLocation(const std::string& baseUrl, const std::string& location);
std::string toLower(std::string value);
std::string trimWhitespace(std::string value);
// True for 301, 302, 303, 307 and 308.
bool isRedirectStatus(int status);
// Case-insensitive lookup; `lowerName` must be lowercase.
bool hasHeaderIgnoreCase(const std::unordered_map<std::string, std::string>& headers, const std::string& lowerName);

struct Header {
  std::string name;
  std::string value;
};

struct ResponseHead {
  int status = 0;
  int httpMinorVersion = 1;
  std::vector<Header> headers;
};

// Returns all values for a header name joined with ", ". `lowerName` must be lowercase.
std::string headerValues(const std::vector<Header>& headers, const std::string& lowerName);
// True when an HTTP/1.1 response permits reuse or an HTTP/1.0 response explicitly keeps alive.
bool responseAllowsKeepAlive(const ResponseHead& head);

std::chrono::milliseconds requestTimeoutFromEnvironment();
HttpRuntimeConfig loadHttpRuntimeConfig();

struct HttpRoute {
  bool useProxy = false;
  bool tunnel = false;
  ProxyEndpoint proxy;
  std::string poolKey;
};

class Transport;

HttpRoute resolveHttpRoute(const ParsedUrl& target, const ProxySettings& settings);
// Absolute-form for plain HTTP through a proxy, origin-form otherwise.
std::string formatRequestTarget(const ParsedUrl& target, const HttpRoute& route);
void connectTransport(Transport& transport, const ParsedUrl& target, const HttpRoute& route);

class Transport {
public:
  explicit Transport(const std::atomic<bool>* cancelled);
  Transport(const std::atomic<bool>* cancelled, std::chrono::steady_clock::time_point deadline,
            std::chrono::milliseconds timeout);
  ~Transport();
  Transport(const Transport&) = delete;
  Transport& operator=(const Transport&) = delete;

  void connect(const ParsedUrl& url);
  void connectViaProxy(const ParsedUrl& url, const ProxyEndpoint& proxy, bool tunnel);
  void writeAll(const uint8_t* data, size_t size);
  void writeAll(const std::string& data);
  // Reads the response head. Informational 1xx responses other than 101 are skipped.
  ResponseHead readHead();
  // Reads raw (possibly still chunked/encoded) body bytes. Returns 0 at EOF.
  size_t readRaw(uint8_t* out, size_t maxSize);
  void close();

  // Checks cancellation first, then the shared request deadline. Throws and closes on timeout.
  void ensureRequestActive(const char* stage);
  void resetForRequest(const std::atomic<bool>* cancelled, std::chrono::steady_clock::time_point deadline,
                       std::chrono::milliseconds timeout);
  bool isOpen() const { return _fd >= 0; }
  bool hasBufferedBytes() const { return _offset < _buffer.size(); }
  bool verifyIdleAlive();
  void prepareForIdle();
  void setPoolIdentity(std::string key, uint64_t generation);
  const std::string& poolKey() const { return _poolKey; }
  uint64_t poolGeneration() const { return _poolGeneration; }

private:
  static int bioSend(void* context, const unsigned char* data, size_t length);
  static int bioRecv(void* context, unsigned char* data, size_t length);
  static int tunnelBioSend(void* context, const unsigned char* data, size_t length);
  static int tunnelBioRecv(void* context, unsigned char* data, size_t length);

  bool isCancelled() const;
  [[noreturn]] void throwTimeout(const char* stage);
  void waitFd(int fd, short events, const char* stage, bool failOnHangup);
  void waitSocket(short events, const char* stage);
  void openSocket(const std::string& host, int port);
  void startTls(const std::string& host);
  void startTlsSession(const std::string& host, bool outer, bool viaOuter);
  void freePrimaryTls();
  void freeOuterTls();
  mbedtls_ssl_context& activeTls() { return _innerActive ? _ssl : (_outerActive ? _outerSsl : _ssl); }
  void socks5Connect(const ParsedUrl& url, const ProxyEndpoint& proxy);
  void readExactRaw(uint8_t* out, size_t size, const char* stage);
  bool fillBuffer();
  size_t readFromTransport(uint8_t* out, size_t maxSize);

  const std::atomic<bool>* _cancelled;
  int _fd = -1;
  bool _tls = false;
  bool _outerActive = false;
  bool _innerActive = false;
  bool _sslInitialized = false;
  bool _confInitialized = false;
  bool _entropyInitialized = false;
  bool _drbgInitialized = false;
  mbedtls_ssl_context _ssl{};
  mbedtls_ssl_config _conf{};
  mbedtls_entropy_context _entropy{};
  mbedtls_ctr_drbg_context _drbg{};
  bool _outerSslInitialized = false;
  bool _outerConfInitialized = false;
  bool _outerEntropyInitialized = false;
  bool _outerDrbgInitialized = false;
  mbedtls_ssl_context _outerSsl{};
  mbedtls_ssl_config _outerConf{};
  mbedtls_entropy_context _outerEntropy{};
  mbedtls_ctr_drbg_context _outerDrbg{};
  std::vector<uint8_t> _buffer;
  size_t _offset = 0;
  std::chrono::steady_clock::time_point _deadline{};
  std::chrono::milliseconds _timeout{30000};
  std::string _poolKey;
  uint64_t _poolGeneration = 0;
};

class BodyReader {
public:
  BodyReader(Transport& transport, const ResponseHead& head, bool isHeadRequest);

  // Reads decoded body bytes. Returns 0 once the body has ended.
  size_t read(uint8_t* out, size_t maxSize);
  bool hasContentDecoding() const { return _decoder != nullptr; }
  // True after read() returned 0 and the framing allows a pooled connection.
  bool canReuseConnection() const;

private:
  enum class Mode { None, Length, Chunked, UntilClose };

  bool readExactOrThrow(uint8_t* out, size_t size);
  bool readLine(std::string& line, size_t maxLength);
  size_t readRawFramed(uint8_t* out, size_t maxSize);

  Transport& _transport;
  Mode _mode = Mode::None;
  size_t _remaining = 0;
  bool _chunked = false;
  bool _chunkDone = false;
  bool _needChunkCrlf = false;
  size_t _chunkRemaining = 0;
  bool _complete = false;
  std::unique_ptr<ContentDecoder> _decoder;
};

std::unique_ptr<Transport> acquireConnection(const std::string& poolKey, const std::atomic<bool>* cancelled,
                                             std::chrono::steady_clock::time_point deadline,
                                             std::chrono::milliseconds timeout, bool& reused,
                                             const std::function<void(Transport&)>& connect);
void releaseConnection(std::unique_ptr<Transport> transport);
void shutdownConnections();
size_t idleConnectionCount();

// Performs a synchronous GET download for multipart FormData remote file references.
std::vector<uint8_t> downloadBytes(const std::string& url, const std::atomic<bool>* cancelled);

struct HttpResponse {
  int status = 0;
  std::string body;
};

// Performs a synchronous GET and returns the HTTP status and decoded body.
// Redirects are followed; non-2xx statuses are returned instead of thrown.
HttpResponse get(const std::string& url, const std::atomic<bool>* cancelled, std::chrono::milliseconds timeout);

// Performs a synchronous POST with the given content type and body, sharing the
// GET transport (keep-alive pool, proxy, cookies and timeout). Redirects are
// followed; non-2xx statuses are returned instead of thrown.
HttpResponse post(const std::string& url, const std::string& contentType, const std::string& body,
                  const std::atomic<bool>* cancelled, std::chrono::milliseconds timeout);

} // namespace margelo::nitro::networking::harmony::http
