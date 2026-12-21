#include "HttpDecoding.hpp"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace margelo::nitro::networking::harmony::http {
namespace {

  std::string lowerAscii(std::string value) {
    for (char& character : value) {
      character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return value;
  }

  std::string trim(const std::string& value) {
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

  constexpr size_t kMaxContentCodings = 16;

  const char* codingName(ContentCoding coding) {
    return coding == ContentCoding::Gzip ? "gzip" : "deflate";
  }

} // namespace

std::vector<ContentCoding> parseContentEncoding(const std::string& headerValue) {
  std::vector<ContentCoding> codings;
  size_t start = 0;
  while (start <= headerValue.size()) {
    const auto comma = headerValue.find(',', start);
    const auto end = comma == std::string::npos ? headerValue.size() : comma;
    const std::string token = lowerAscii(trim(headerValue.substr(start, end - start)));
    if (!token.empty() && token != "identity") {
      if (codings.size() >= kMaxContentCodings) {
        throw std::runtime_error("Unsupported Content-Encoding: too many chained codings.");
      }
      if (token == "gzip" || token == "x-gzip") {
        codings.push_back(ContentCoding::Gzip);
      } else if (token == "deflate") {
        codings.push_back(ContentCoding::Deflate);
      } else if (token == "br" || token == "brotli") {
        throw std::runtime_error(
            "Unsupported Content-Encoding: brotli is not available in this build.");
      } else {
        throw std::runtime_error("Unsupported Content-Encoding: " + token);
      }
    }
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return codings;
}

struct ContentDecoder::Impl {
  struct Stage {
    explicit Stage(ContentCoding value) : coding(value), input(16 * 1024) {}

    ~Stage() {
      if (initialized) zlibEnd();
    }

    void zlibEnd() {
      inflateEnd(&stream);
      initialized = false;
    }

    ContentCoding coding;
    z_stream stream{};
    bool initialized = false;
    bool finished = false;
    bool upstreamEof = false;
    std::vector<uint8_t> input;
  };

  explicit Impl(std::vector<ContentCoding> headerOrder) {
    for (auto iterator = headerOrder.rbegin(); iterator != headerOrder.rend(); ++iterator) {
      stages.push_back(std::make_unique<Stage>(*iterator));
    }
  }

  size_t fill(size_t index, uint8_t* out, size_t maxSize, const RawReader& rawReader) {
    if (index == 0) return rawReader(out, maxSize);
    return pump(index - 1, out, maxSize, rawReader);
  }

  void initialize(Stage& stage, size_t index, const RawReader& rawReader) {
    size_t got = 0;
    const size_t initialWanted = stage.coding == ContentCoding::Deflate ? 2 : 1;
    while (got < initialWanted && stage.input.size() > got) {
      const size_t count = fill(index, stage.input.data() + got, stage.input.size() - got, rawReader);
      if (count == 0) {
        stage.upstreamEof = true;
        break;
      }
      got += count;
    }
    if (got == 0) throw std::runtime_error("Compressed response body is truncated.");

    int windowBits = 15 + 16;
    if (stage.coding == ContentCoding::Deflate) {
      const bool zlibWrapped =
          got >= 2 && (stage.input[0] & 0x0F) == 8 && (stage.input[0] >> 4) <= 7 &&
          (((static_cast<unsigned>(stage.input[0]) << 8) | stage.input[1]) % 31 == 0);
      windowBits = zlibWrapped ? 15 : -15;
    }

    const int result = inflateInit2(&stage.stream, windowBits);
    if (result != Z_OK) {
      throw std::runtime_error(std::string("Could not initialize ") + codingName(stage.coding) +
                               " response decoding.");
    }
    stage.initialized = true;
    stage.stream.next_in = stage.input.data();
    stage.stream.avail_in = static_cast<uInt>(got);
  }

  [[noreturn]] void throwDecodeError(const Stage& stage, int result) const {
    std::string message = std::string("Failed to decode ") + codingName(stage.coding) + " response body";
    const char* detail = stage.stream.msg;
    if (detail != nullptr && detail[0] != '\0') {
      message += ": ";
      message += detail;
    } else if (result != Z_OK) {
      char buffer[32];
      std::snprintf(buffer, sizeof(buffer), " (zlib error %d)", result);
      message += buffer;
    }
    message += ".";
    throw std::runtime_error(message);
  }

  size_t pump(size_t index, uint8_t* out, size_t maxSize, const RawReader& rawReader) {
    Stage& stage = *stages[index];
    if (stage.finished) return 0;
    if (maxSize == 0) return 0;
    const size_t outputLimit = std::min<size_t>(maxSize, std::numeric_limits<uInt>::max());
    if (!stage.initialized) initialize(stage, index, rawReader);

    for (;;) {
      if (stage.finished) return 0;
      if (stage.stream.avail_in == 0) {
        if (stage.upstreamEof) throw std::runtime_error("Compressed response body is truncated.");
        const size_t count = fill(index, stage.input.data(), stage.input.size(), rawReader);
        if (count == 0) {
          stage.upstreamEof = true;
          throw std::runtime_error("Compressed response body is truncated.");
        }
        stage.stream.next_in = stage.input.data();
        stage.stream.avail_in = static_cast<uInt>(count);
      }

      const uInt inputBefore = stage.stream.avail_in;
      stage.stream.next_out = out;
      stage.stream.avail_out = static_cast<uInt>(outputLimit);
      const int result = inflate(&stage.stream, Z_NO_FLUSH);
      const size_t produced = outputLimit - static_cast<size_t>(stage.stream.avail_out);

      if (result == Z_OK) {
        if (produced > 0) return produced;
        if (stage.stream.avail_in == inputBefore) {
          if (stage.stream.avail_in == 0 && !stage.upstreamEof) continue;
          throwDecodeError(stage, result);
        }
        continue;
      }
      if (result == Z_STREAM_END) {
        stage.finished = true;
        return produced;
      }
      if (result == Z_BUF_ERROR) {
        if (produced > 0) return produced;
        if (stage.stream.avail_in == 0 && !stage.upstreamEof) continue;
        throw std::runtime_error("Compressed response body is truncated.");
      }
      throwDecodeError(stage, result);
    }
  }

  std::vector<std::unique_ptr<Stage>> stages;
};

ContentDecoder::ContentDecoder(std::vector<ContentCoding> headerOrder)
    : _impl(std::make_unique<Impl>(std::move(headerOrder))) {}

ContentDecoder::~ContentDecoder() = default;
ContentDecoder::ContentDecoder(ContentDecoder&&) noexcept = default;
ContentDecoder& ContentDecoder::operator=(ContentDecoder&&) noexcept = default;

size_t ContentDecoder::read(uint8_t* out, size_t maxSize, const RawReader& rawReader) {
  if (!_impl || _impl->stages.empty() || maxSize == 0) return 0;
  return _impl->pump(_impl->stages.size() - 1, out, maxSize, rawReader);
}

} // namespace margelo::nitro::networking::harmony::http
