#include "FetchState.hpp"

#include "HarmonyHttp.hpp"
#include "HttpCookies.hpp"
#include "HybridResponse.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace margelo::nitro::networking::harmony {
namespace {

  constexpr size_t kStreamBufferLimit = 1024 * 1024;

  void appendCodePoint(std::string& out, uint32_t codePoint) {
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

  void appendReplacement(std::string& out) {
    out += "\xEF\xBF\xBD";
  }

  std::string decodeUtf8(const std::vector<uint8_t>& bytes, size_t offset = 0) {
    std::string out;
    if (offset < bytes.size()) out.reserve(bytes.size() - offset);
    size_t index = offset;
    while (index < bytes.size()) {
      const uint8_t first = bytes[index];
      if (first < 0x80) {
        out.push_back(static_cast<char>(first));
        ++index;
        continue;
      }
      if ((first & 0xE0) == 0xC0 && index + 1 < bytes.size()) {
        const uint8_t second = bytes[index + 1];
        if ((second & 0xC0) == 0x80) {
          const uint32_t codePoint = ((first & 0x1Fu) << 6) | (second & 0x3Fu);
          if (codePoint >= 0x80) {
            appendCodePoint(out, codePoint);
            index += 2;
            continue;
          }
        }
      } else if ((first & 0xF0) == 0xE0 && index + 2 < bytes.size()) {
        const uint8_t second = bytes[index + 1];
        const uint8_t third = bytes[index + 2];
        if ((second & 0xC0) == 0x80 && (third & 0xC0) == 0x80) {
          const uint32_t codePoint = ((first & 0x0Fu) << 12) | ((second & 0x3Fu) << 6) | (third & 0x3Fu);
          if (codePoint >= 0x800 && !(codePoint >= 0xD800 && codePoint <= 0xDFFF)) {
            appendCodePoint(out, codePoint);
            index += 3;
            continue;
          }
        }
      } else if ((first & 0xF8) == 0xF0 && index + 3 < bytes.size()) {
        const uint8_t second = bytes[index + 1];
        const uint8_t third = bytes[index + 2];
        const uint8_t fourth = bytes[index + 3];
        if ((second & 0xC0) == 0x80 && (third & 0xC0) == 0x80 && (fourth & 0xC0) == 0x80) {
          const uint32_t codePoint = ((first & 0x07u) << 18) | ((second & 0x3Fu) << 12) |
                                     ((third & 0x3Fu) << 6) | (fourth & 0x3Fu);
          if (codePoint >= 0x10000 && codePoint <= 0x10FFFF) {
            appendCodePoint(out, codePoint);
            index += 4;
            continue;
          }
        }
      }
      appendReplacement(out);
      ++index;
    }
    return out;
  }

  bool hasUtf8Bom(const std::vector<uint8_t>& bytes) {
    return bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF;
  }

  std::string charsetFromContentType(const std::string& contentType) {
    const std::string lower = http::toLower(contentType);
    std::string found;
    size_t position = 0;
    while ((position = lower.find("charset", position)) != std::string::npos) {
      const auto equals = lower.find('=', position + 7);
      if (equals == std::string::npos) break;
      const auto end = lower.find(';', equals + 1);
      std::string value = http::trimWhitespace(lower.substr(equals + 1, end == std::string::npos ? std::string::npos : end - equals - 1));
      if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
      }
      if (!value.empty()) found = value;
      if (end == std::string::npos) break;
      position = end;
    }
    return found;
  }

  std::string decodeText(const std::vector<uint8_t>& bytes, const std::string& contentType) {
    const std::string charset = charsetFromContentType(contentType);
    if (charset.empty() || charset == "utf-8" || charset == "utf8") {
      return decodeUtf8(bytes, hasUtf8Bom(bytes) ? 3 : 0);
    }
    if (charset == "iso-8859-1" || charset == "iso8859-1" || charset == "latin1" ||
        charset == "latin-1" || charset == "us-ascii" || charset == "ascii") {
      std::string out;
      out.reserve(bytes.size());
      for (const uint8_t byte : bytes) appendCodePoint(out, byte);
      return out;
    }
    if (charset == "utf-16" || charset == "utf-16le" || charset == "utf-16be") {
      bool bigEndian = charset == "utf-16be";
      size_t start = 0;
      if (charset == "utf-16" && bytes.size() >= 2) {
        if (bytes[0] == 0xFF && bytes[1] == 0xFE) {
          bigEndian = false;
          start = 2;
        } else if (bytes[0] == 0xFE && bytes[1] == 0xFF) {
          bigEndian = true;
          start = 2;
        }
      }
      std::string out;
      bool first = true;
      for (size_t index = start; index + 1 < bytes.size(); index += 2) {
        const uint32_t unit = bigEndian
                                  ? ((static_cast<uint32_t>(bytes[index]) << 8) | bytes[index + 1])
                                  : ((static_cast<uint32_t>(bytes[index + 1]) << 8) | bytes[index]);
        if (first) {
          first = false;
          if (unit == 0xFEFF) continue;
        }
        if (unit >= 0xD800 && unit <= 0xDBFF && index + 3 < bytes.size()) {
          const uint32_t low = bigEndian
                                   ? ((static_cast<uint32_t>(bytes[index + 2]) << 8) | bytes[index + 3])
                                   : ((static_cast<uint32_t>(bytes[index + 3]) << 8) | bytes[index + 2]);
          if (low >= 0xDC00 && low <= 0xDFFF) {
            appendCodePoint(out, 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
            index += 2;
            continue;
          }
        }
        if (unit >= 0xD800 && unit <= 0xDFFF) {
          appendReplacement(out);
        } else {
          appendCodePoint(out, unit);
        }
      }
      return out;
    }
    return decodeUtf8(bytes, hasUtf8Bom(bytes) ? 3 : 0);
  }

  std::string percentDecode(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (size_t index = 0; index < value.size(); ++index) {
      if (value[index] == '%' && index + 2 < value.size()) {
        const auto high = value[index + 1];
        const auto low = value[index + 2];
        const auto digit = [](char character) -> int {
          if (character >= '0' && character <= '9') return character - '0';
          if (character >= 'a' && character <= 'f') return character - 'a' + 10;
          if (character >= 'A' && character <= 'F') return character - 'A' + 10;
          return -1;
        };
        const int highDigit = digit(high);
        const int lowDigit = digit(low);
        if (highDigit >= 0 && lowDigit >= 0) {
          out.push_back(static_cast<char>((highDigit << 4) | lowDigit));
          index += 2;
          continue;
        }
      }
      out.push_back(value[index]);
    }
    return out;
  }

  std::string makeBoundary() {
    static std::atomic<uint64_t> counter{0};
    std::array<uint8_t, 16> bytes{};
    bool filled = false;
    try {
      std::random_device device;
      for (auto& byte : bytes) byte = static_cast<uint8_t>(device());
      filled = true;
    } catch (...) {
    }
    if (!filled) {
      uint64_t seed = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) ^
                      (++counter * 0x9E3779B97F4A7C15ULL);
      for (auto& byte : bytes) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        byte = static_cast<uint8_t>(seed >> 33);
      }
    }
    static constexpr const char* hex = "0123456789abcdef";
    std::string result = "NitroFetch-";
    for (size_t index = 0; index < bytes.size(); ++index) {
      if (index == 4 || index == 6 || index == 8 || index == 10) result.push_back('-');
      result.push_back(hex[bytes[index] >> 4]);
      result.push_back(hex[bytes[index] & 0x0F]);
    }
    return result;
  }

  void eraseHeaderIgnoreCase(std::unordered_map<std::string, std::string>& headers, const std::string& lowerName) {
    for (auto it = headers.begin(); it != headers.end();) {
      if (http::toLower(it->first) == lowerName) {
        it = headers.erase(it);
      } else {
        ++it;
      }
    }
  }

  std::pair<std::vector<uint8_t>, std::string> encodeMultipart(const std::vector<PreparedPart>& parts,
                                                                const std::atomic<bool>* cancelled) {
    const std::string boundary = makeBoundary();
    std::vector<uint8_t> output;
    const auto appendBytes = [&](const uint8_t* data, size_t size) {
      output.insert(output.end(), data, data + size);
    };
    const auto appendText = [&](const std::string& text) {
      appendBytes(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    };

    for (const auto& part : parts) {
      appendText("--" + boundary + "\r\n");
      if (part.value.has_value()) {
        appendText("Content-Disposition: form-data; name=\"" + part.name + "\"\r\n\r\n");
        appendText(*part.value);
      } else {
        const std::string fileName = part.fileName.value_or("file");
        const std::string mimeType = part.mimeType.value_or("application/octet-stream");
        appendText("Content-Disposition: form-data; name=\"" + part.name + "\"; filename=\"" + fileName + "\"\r\n");
        appendText("Content-Type: " + mimeType + "\r\n\r\n");
        if (part.bytes.has_value()) {
          appendBytes(part.bytes->data(), part.bytes->size());
        } else {
          if (!part.fileUri.has_value() || part.fileUri->empty()) {
            throw std::runtime_error("Missing FormData file URI or bytes.");
          }
          const std::string& uri = *part.fileUri;
          const std::string lowerUri = http::toLower(uri);
          if (lowerUri.rfind("http://", 0) == 0 || lowerUri.rfind("https://", 0) == 0) {
            const auto downloaded = http::downloadBytes(uri, cancelled);
            appendBytes(downloaded.data(), downloaded.size());
          } else {
            std::string path = uri;
            if (lowerUri.rfind("file://", 0) == 0) {
              path = uri.substr(7);
              if (path.rfind("localhost/", 0) == 0) path = path.substr(9);
              path = percentDecode(path);
            }
            if (path.empty()) throw std::runtime_error("Missing FormData file URI or bytes.");
            std::ifstream file(path, std::ios::binary);
            if (!file) throw std::runtime_error("Could not open form file: " + uri);
            file.seekg(0, std::ios::end);
            const std::streamoff size = file.tellg();
            file.seekg(0, std::ios::beg);
            if (size > 0) {
              std::vector<uint8_t> data(static_cast<size_t>(size));
              if (!file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size))) {
                throw std::runtime_error("Could not read form file: " + uri);
              }
              appendBytes(data.data(), data.size());
            }
          }
        }
      }
      appendText("\r\n");
    }
    appendText("--" + boundary + "--\r\n");
    return {std::move(output), "multipart/form-data; boundary=" + boundary};
  }

} // namespace

FetchState::FetchState() : _fetchPromise(FetchPromise::pending()) {}

namespace {

  std::mutex gFetchRegistryMutex;
  std::vector<std::weak_ptr<FetchState>> gActiveFetches;

} // namespace

bool FetchState::resolveFetch(std::shared_ptr<HybridResponseSpec> response) {
  FetchPromise promise = _fetchPromise;
  {
    std::lock_guard<std::mutex> lock(_mutex);
    if (_error || _fetchSettled) return false;
    _fetchSettled = true;
  }
  promise.resolve(std::move(response));
  return true;
}

void FetchState::fail(std::exception_ptr error) {
  if (!error) error = ::margelo::nitro::makeException("The request failed.");
  std::optional<FetchPromise> fetch;
  std::optional<::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>>> chunk;
  std::vector<BulkDelivery> bulk;
  std::exception_ptr terminal;
  {
    std::lock_guard<std::mutex> lock(_mutex);
    if (_error || _finished) return;
    _error = error;
    _stopRequested.store(true);
    terminal = _error;
    if (!_fetchSettled) {
      _fetchSettled = true;
      fetch = _fetchPromise;
    }
    if (_hasPendingChunk) {
      chunk = *_pendingChunk;
      _hasPendingChunk = false;
      _pendingChunk.reset();
    }
    bulk = std::move(_bulkWaiters);
    _bulkWaiters.clear();
  }
  _cv.notify_all();
  if (fetch) fetch->reject(terminal);
  if (chunk) chunk->reject(terminal);
  for (auto& delivery : bulk) {
    try {
      delivery(nullptr, terminal);
    } catch (...) {
    }
  }
}

void FetchState::cancel(const std::string& message) {
  fail(::margelo::nitro::makeException(message));
}

void FetchState::cancelBody() {
  cancel("The response was closed.");
}

bool FetchState::isBodyUsed() {
  std::lock_guard<std::mutex> lock(_mutex);
  return _bodyUsed;
}

::margelo::nitro::Promise<::margelo::nitro::ArrayBuffer> FetchState::arrayBuffer() {
  return bulkRead<::margelo::nitro::ArrayBuffer>(
      [](const std::vector<uint8_t>& data) { return ::margelo::nitro::ArrayBuffer::copy(data); });
}

::margelo::nitro::Promise<std::string> FetchState::text(const std::string& contentType) {
  return bulkRead<std::string>(
      [contentType](const std::vector<uint8_t>& data) { return decodeText(data, contentType); });
}

::margelo::nitro::Promise<::margelo::nitro::AnyJSON> FetchState::json() {
  return bulkRead<::margelo::nitro::AnyJSON>([](const std::vector<uint8_t>& data) {
    return ::margelo::nitro::AnyJSON(decodeUtf8(data, hasUtf8Bom(data) ? 3 : 0));
  });
}

::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>> FetchState::readBodyChunk() {
  std::lock_guard<std::mutex> lock(_mutex);
  _bodyUsed = true;
  if (_error) {
    return ::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>>::rejected(_error);
  }
  if (_mode == Mode::Bulk) {
    return ::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>>::rejected(
        ::margelo::nitro::makeException("The response body has already been read."));
  }
  if (_mode == Mode::None) {
    _mode = Mode::Stream;
    _cv.notify_all();
  }
  if (_hasPendingChunk) {
    return ::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>>::rejected(
        ::margelo::nitro::makeException("The response body is already being read."));
  }
  if (!_buffered.empty()) {
    auto buffer = ::margelo::nitro::ArrayBuffer::copy(_buffered);
    _buffered.clear();
    _cv.notify_all();
    return ::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>>::resolved(
        std::optional<::margelo::nitro::ArrayBuffer>(std::move(buffer)));
  }
  if (_finished) {
    return ::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>>::resolved(
        std::optional<::margelo::nitro::ArrayBuffer>{});
  }
  _hasPendingChunk = true;
  _pendingChunk.emplace(::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>>::pending());
  return *_pendingChunk;
}

bool FetchState::pushBody(const uint8_t* data, size_t size) {
  if (size == 0) return true;
  std::unique_lock<std::mutex> lock(_mutex);
  if (_error || _stopRequested.load()) return false;
  if (_mode == Mode::Stream) {
    if (_hasPendingChunk) {
      auto promise = *_pendingChunk;
      _hasPendingChunk = false;
      _pendingChunk.reset();
      auto buffer = ::margelo::nitro::ArrayBuffer::copy(data, size);
      lock.unlock();
      promise.resolve(std::move(buffer));
      return true;
    }
    _buffered.insert(_buffered.end(), data, data + size);
    while (!_error && !_stopRequested.load() && _buffered.size() >= kStreamBufferLimit && !_hasPendingChunk) {
      _cv.wait_for(lock, std::chrono::milliseconds(100));
    }
    return !(_error || _stopRequested.load());
  }
  _buffered.insert(_buffered.end(), data, data + size);
  while (!_error && !_stopRequested.load() && _mode == Mode::None && _buffered.size() >= kStreamBufferLimit) {
    _cv.wait_for(lock, std::chrono::milliseconds(100));
  }
  return !(_error || _stopRequested.load());
}

void FetchState::finishBody() {
  std::vector<BulkDelivery> bulk;
  std::optional<::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>>> pendingChunk;
  {
    std::lock_guard<std::mutex> lock(_mutex);
    if (_error || _finished) return;
    _finished = true;
    if (_mode == Mode::Stream) {
      if (_hasPendingChunk) {
        pendingChunk = *_pendingChunk;
        _hasPendingChunk = false;
        _pendingChunk.reset();
      }
    } else {
      bulk = std::move(_bulkWaiters);
      _bulkWaiters.clear();
    }
  }
  _cv.notify_all();
  if (pendingChunk) {
    pendingChunk->resolve(std::optional<::margelo::nitro::ArrayBuffer>{});
  }
  for (auto& delivery : bulk) {
    try {
      delivery(&_buffered, nullptr);
    } catch (...) {
    }
  }
}

void FetchState::failBody(std::exception_ptr error) {
  fail(std::move(error));
}

void trackFetchState(const std::shared_ptr<FetchState>& state) {
  std::lock_guard<std::mutex> lock(gFetchRegistryMutex);
  std::erase_if(gActiveFetches, [](const std::weak_ptr<FetchState>& weak) { return weak.expired(); });
  gActiveFetches.push_back(state);
}

void shutdownFetching() {
  std::vector<std::shared_ptr<FetchState>> states;
  {
    std::lock_guard<std::mutex> lock(gFetchRegistryMutex);
    states.reserve(gActiveFetches.size());
    for (const auto& weak : gActiveFetches) {
      if (auto state = weak.lock()) states.push_back(std::move(state));
    }
    gActiveFetches.clear();
  }
  for (const auto& state : states) {
    state->cancel("The runtime was stopped.");
  }
  http::shutdownConnections();
}

void runFetch(std::shared_ptr<FetchState> state, PreparedRequest request) {
  const std::atomic<bool>* cancelled = state->stopFlag();
  try {
    const http::HttpRuntimeConfig runtimeConfig = http::loadHttpRuntimeConfig();
    const auto deadline = std::chrono::steady_clock::now() + runtimeConfig.requestTimeout;
    std::string method = request.method;
    std::unordered_map<std::string, std::string> headers = std::move(request.headers);
    std::optional<std::vector<uint8_t>> body = std::move(request.body);

    if (request.parts.has_value()) {
      auto [encodedBody, contentType] = encodeMultipart(*request.parts, cancelled);
      body = std::move(encodedBody);
      eraseHeaderIgnoreCase(headers, "content-type");
      headers.emplace("Content-Type", std::move(contentType));
    }

    std::string currentUrl = std::move(request.url);
    for (int redirects = 0;; ++redirects) {
      if (state->stopRequested()) return;
      const http::ParsedUrl parsed = http::parseUrl(currentUrl);
      const http::HttpRoute route = http::resolveHttpRoute(parsed, runtimeConfig.proxy);

      std::unique_ptr<http::Transport> transport;
      bool reused = false;
      http::ResponseHead responseHead;
      for (int attempt = 0;; ++attempt) {
        if (state->stopRequested()) return;
        transport = http::acquireConnection(
            route.poolKey, cancelled, deadline, runtimeConfig.requestTimeout, reused,
            [&](http::Transport& candidate) { http::connectTransport(candidate, parsed, route); });
        try {
          std::string head = method + " " + http::formatRequestTarget(parsed, route) + " HTTP/1.1\r\n";
          std::string cookieValue;
          for (const auto& [name, value] : headers) {
            if (name.empty() || name.find('\r') != std::string::npos || name.find('\n') != std::string::npos ||
                name.find(':') != std::string::npos || value.find('\r') != std::string::npos ||
                value.find('\n') != std::string::npos) {
              throw std::runtime_error("Invalid HTTP header.");
            }
            const std::string lower = http::toLower(name);
            if (lower == "content-length" || lower == "connection" || lower == "host") continue;
            if (lower == "proxy-authorization" || lower == "proxy-connection") continue;
            if (lower == "cookie") {
              const std::string trimmed = http::trimWhitespace(value);
              if (!trimmed.empty()) {
                if (!cookieValue.empty()) cookieValue += "; ";
                cookieValue += trimmed;
              }
              continue;
            }
            head += name + ": " + value + "\r\n";
          }
          if (!http::hasHeaderIgnoreCase(headers, "accept-encoding")) {
            head += "Accept-Encoding: gzip, deflate, br\r\n";
          }
          head += "Host: " + parsed.hostHeader + "\r\n";
          head += "Connection: keep-alive\r\n";
          if (route.useProxy && !route.tunnel) {
            head += "Proxy-Connection: keep-alive\r\n";
            if (route.proxy.hasAuthorization()) {
              head += "Proxy-Authorization: " + route.proxy.authorization + "\r\n";
            }
          }
          const std::string jarCookies = http::cookieJar().cookieHeader(parsed.host, parsed.tls, parsed.target);
          if (!jarCookies.empty()) {
            if (!cookieValue.empty()) cookieValue += "; ";
            cookieValue += jarCookies;
          }
          if (!cookieValue.empty()) head += "Cookie: " + cookieValue + "\r\n";
          if (body.has_value()) {
            head += "Content-Length: " + std::to_string(body->size()) + "\r\n";
          } else if (method == "POST" || method == "PUT" || method == "PATCH") {
            head += "Content-Length: 0\r\n";
          }
          head += "\r\n";
          transport->writeAll(head);
          if (body.has_value() && !body->empty()) {
            transport->writeAll(body->data(), body->size());
          }
          responseHead = transport->readHead();
          break;
        } catch (...) {
          const bool idempotent = method == "GET" || method == "HEAD" || method == "PUT" ||
                                  method == "DELETE" || method == "OPTIONS";
          if (attempt == 0 && reused && idempotent && !state->stopRequested() &&
              std::chrono::steady_clock::now() < deadline) {
            continue;
          }
          throw;
        }
      }

      for (const auto& header : responseHead.headers) {
        if (http::toLower(header.name) == "set-cookie") {
          http::cookieJar().storeFromSetCookie(parsed.host, parsed.tls, parsed.target, header.value);
        }
      }

      if (http::isRedirectStatus(responseHead.status)) {
        const std::string location = http::headerValues(responseHead.headers, "location");
        if (!location.empty()) {
          if (redirects >= 20) throw std::runtime_error("Too many redirects.");
          const std::string nextUrl = http::resolveLocation(currentUrl, location);
          const http::ParsedUrl nextParsed = http::parseUrl(nextUrl);
          bool dropBody = false;
          if (responseHead.status == 301 || responseHead.status == 302) {
            dropBody = method == "POST";
          } else if (responseHead.status == 303) {
            dropBody = method != "GET" && method != "HEAD";
          }
          if (dropBody) {
            method = "GET";
            body.reset();
            eraseHeaderIgnoreCase(headers, "content-type");
            eraseHeaderIgnoreCase(headers, "content-encoding");
            eraseHeaderIgnoreCase(headers, "content-language");
            eraseHeaderIgnoreCase(headers, "content-location");
          }
          if (parsed.originKey != nextParsed.originKey) {
            eraseHeaderIgnoreCase(headers, "authorization");
            eraseHeaderIgnoreCase(headers, "cookie");
          }
          currentUrl = nextUrl;
          continue;
        }
      }

      const bool headRequest = method == "HEAD";
      auto reader = std::make_unique<http::BodyReader>(*transport, responseHead, headRequest);
      const bool decoded = reader->hasContentDecoding();
      std::vector<ResponseHeader> entries;
      entries.reserve(responseHead.headers.size());
      std::unordered_map<std::string, std::string> headerMap;
      for (const auto& header : responseHead.headers) {
        const std::string lower = http::toLower(header.name);
        entries.emplace_back(lower, header.value);
        const auto found = headerMap.find(lower);
        if (found == headerMap.end()) {
          headerMap.emplace(lower, header.value);
        } else {
          found->second += ", " + header.value;
        }
      }
      if (decoded) {
        // Content-Length describes the wire (compressed) body and must not be
        // presented as the decoded body length.
        headerMap.erase("content-encoding");
        headerMap.erase("content-length");
        std::erase_if(entries, [](const ResponseHeader& header) {
          return header.name == "content-encoding" || header.name == "content-length";
        });
      }
      std::string contentType;
      if (const auto found = headerMap.find("content-type"); found != headerMap.end()) {
        contentType = found->second;
      }
      ResponseMetadata metadata;
      metadata.status = static_cast<double>(responseHead.status);
      metadata.headers = std::move(headerMap);
      metadata.headerEntries = std::move(entries);
      metadata.url = currentUrl;
      metadata.redirected = redirects > 0;
      metadata.contentType = std::move(contentType);
      auto response = std::make_shared<HybridResponse>(std::move(metadata), state);
      if (!state->resolveFetch(response)) return;

      std::vector<uint8_t> buffer(64 * 1024);
      for (;;) {
        if (state->stopRequested()) return;
        const size_t read = reader->read(buffer.data(), buffer.size());
        if (read == 0) {
          state->finishBody();
          const bool reusable = reader->canReuseConnection() && http::responseAllowsKeepAlive(responseHead);
          reader.reset();
          if (reusable) http::releaseConnection(std::move(transport));
          return;
        }
        if (!state->pushBody(buffer.data(), read)) return;
      }
    }
  } catch (...) {
    state->failBody(std::current_exception());
  }
}

} // namespace margelo::nitro::networking::harmony
