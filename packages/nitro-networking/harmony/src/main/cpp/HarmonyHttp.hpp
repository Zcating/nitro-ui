#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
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
  std::vector<Header> headers;
};

// Returns all values for a header name joined with ", ". `lowerName` must be lowercase.
std::string headerValues(const std::vector<Header>& headers, const std::string& lowerName);

class Transport {
public:
  explicit Transport(const std::atomic<bool>* cancelled);
  ~Transport();
  Transport(const Transport&) = delete;
  Transport& operator=(const Transport&) = delete;

  void connect(const ParsedUrl& url);
  void writeAll(const uint8_t* data, size_t size);
  void writeAll(const std::string& data);
  // Reads the response head. Informational 1xx responses other than 101 are skipped.
  ResponseHead readHead();
  // Reads raw (possibly still chunked/encoded) body bytes. Returns 0 at EOF.
  size_t readRaw(uint8_t* out, size_t maxSize);
  void close();

private:
  static int bioSend(void* context, const unsigned char* data, size_t length);
  static int bioRecv(void* context, unsigned char* data, size_t length);

  bool isCancelled() const;
  void checkCancelled() const;
  void waitSocket(short events);
  void startTls(const std::string& host);
  bool fillBuffer();
  size_t readFromTransport(uint8_t* out, size_t maxSize);

  const std::atomic<bool>* _cancelled;
  int _fd = -1;
  bool _tls = false;
  bool _sslInitialized = false;
  bool _confInitialized = false;
  bool _entropyInitialized = false;
  bool _drbgInitialized = false;
  mbedtls_ssl_context _ssl{};
  mbedtls_ssl_config _conf{};
  mbedtls_entropy_context _entropy{};
  mbedtls_ctr_drbg_context _drbg{};
  std::vector<uint8_t> _buffer;
  size_t _offset = 0;
};

class BodyReader {
public:
  BodyReader(Transport& transport, const ResponseHead& head, bool isHeadRequest);

  // Reads decoded body bytes. Returns 0 once the body has ended.
  size_t read(uint8_t* out, size_t maxSize);

private:
  enum class Mode { None, Length, Chunked, UntilClose };

  bool readExactOrThrow(uint8_t* out, size_t size);
  bool readLine(std::string& line, size_t maxLength);

  Transport& _transport;
  Mode _mode = Mode::None;
  size_t _remaining = 0;
  bool _chunked = false;
  bool _chunkDone = false;
  bool _needChunkCrlf = false;
  size_t _chunkRemaining = 0;
};

// Performs a synchronous GET download for multipart FormData remote file references.
std::vector<uint8_t> downloadBytes(const std::string& url, const std::atomic<bool>* cancelled);

} // namespace margelo::nitro::networking::harmony::http
