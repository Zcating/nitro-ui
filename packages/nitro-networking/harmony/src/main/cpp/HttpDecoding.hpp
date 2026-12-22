#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace margelo::nitro::networking::harmony::http {

enum class ContentCoding { Gzip, Deflate, Brotli };

// Parses Content-Encoding in application order. Throws for unknown codings.
std::vector<ContentCoding> parseContentEncoding(const std::string& headerValue);

// Streaming gzip/deflate/brotli decoder. Header order is reversed internally so
// the outermost applied coding is decoded first.
class ContentDecoder {
public:
  using RawReader = std::function<size_t(uint8_t*, size_t)>;

  explicit ContentDecoder(std::vector<ContentCoding> headerOrder);
  ~ContentDecoder();
  ContentDecoder(ContentDecoder&&) noexcept;
  ContentDecoder& operator=(ContentDecoder&&) noexcept;
  ContentDecoder(const ContentDecoder&) = delete;
  ContentDecoder& operator=(const ContentDecoder&) = delete;

  // Reads decoded bytes. Returns 0 once every coding has reached end-of-stream.
  // Throws if the raw stream ends early or a coding is malformed.
  size_t read(uint8_t* out, size_t maxSize, const RawReader& rawReader);

private:
  struct Impl;
  std::unique_ptr<Impl> _impl;
};

} // namespace margelo::nitro::networking::harmony::http
