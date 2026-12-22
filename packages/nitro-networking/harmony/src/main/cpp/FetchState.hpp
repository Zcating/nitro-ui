#pragma once

#include "HybridResponseSpec.hpp"
#include "NitroUINetworkingTypes.hpp"

#include <NitroModules/AnyJSON.hpp>
#include <NitroModules/ArrayBuffer.hpp>
#include <NitroModules/Promise.hpp>
#include <NitroModules/RuntimeError.hpp>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace margelo::nitro::networking::harmony {

struct PreparedPart {
  std::string name;
  std::optional<std::string> value;
  std::optional<std::string> fileUri;
  std::optional<std::vector<uint8_t>> bytes;
  std::optional<std::string> fileName;
  std::optional<std::string> mimeType;
};

struct PreparedRequest {
  std::string url;
  std::string method;
  std::unordered_map<std::string, std::string> headers;
  std::optional<std::vector<uint8_t>> body;
  std::optional<std::vector<PreparedPart>> parts;
};

// Shared state between the fetch worker thread, the HybridResponse handle and
// FetchCancellation. All body transitions happen under `_mutex`.
class FetchState final : public std::enable_shared_from_this<FetchState> {
public:
  using FetchPromise = ::margelo::nitro::Promise<std::shared_ptr<HybridResponseSpec>>;

  FetchState();

  FetchPromise promise() const { return _fetchPromise; }
  const std::atomic<bool>* stopFlag() const { return &_stopRequested; }
  bool stopRequested() const { return _stopRequested.load(); }

  bool resolveFetch(std::shared_ptr<HybridResponseSpec> response);
  void cancel(const std::string& message);
  void cancelBody();

  bool isBodyUsed();
  ::margelo::nitro::Promise<::margelo::nitro::ArrayBuffer> arrayBuffer();
  ::margelo::nitro::Promise<std::string> text(const std::string& contentType);
  ::margelo::nitro::Promise<::margelo::nitro::AnyJSON> json();
  ::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>> readBodyChunk();

  bool pushBody(const uint8_t* data, size_t size);
  void finishBody();
  void failBody(std::exception_ptr error);

private:
  using BulkDelivery = std::function<void(const std::vector<uint8_t>* body, std::exception_ptr error)>;
  enum class Mode { None, Bulk, Stream };

  void fail(std::exception_ptr error);

  template <typename T>
  ::margelo::nitro::Promise<T> bulkRead(std::function<T(const std::vector<uint8_t>&)> transform) {
    std::unique_lock<std::mutex> lock(_mutex);
    _bodyUsed = true;
    if (_error) return ::margelo::nitro::Promise<T>::rejected(_error);
    if (_mode == Mode::Stream) {
      return ::margelo::nitro::Promise<T>::rejected(
          ::margelo::nitro::makeException("The response body is being streamed."));
    }
    _mode = Mode::Bulk;
    _cv.notify_all();
    if (_finished) {
      const std::vector<uint8_t>& data = _buffered;
      lock.unlock();
      try {
        return ::margelo::nitro::Promise<T>::resolved(transform(data));
      } catch (...) {
        return ::margelo::nitro::Promise<T>::rejected(std::current_exception());
      }
    }
    auto promise = ::margelo::nitro::Promise<T>::pending();
    _bulkWaiters.push_back(
        [promise, transform = std::move(transform)](const std::vector<uint8_t>* data, std::exception_ptr error) {
          if (error) {
            promise.reject(error);
            return;
          }
          try {
            promise.resolve(transform(*data));
          } catch (...) {
            promise.reject(std::current_exception());
          }
        });
    return promise;
  }

  std::mutex _mutex;
  std::condition_variable _cv;
  std::atomic<bool> _stopRequested{false};

  FetchPromise _fetchPromise;
  bool _fetchSettled = false;

  Mode _mode = Mode::None;
  bool _bodyUsed = false;
  bool _finished = false;
  std::exception_ptr _error;
  std::vector<uint8_t> _buffered;
  std::vector<BulkDelivery> _bulkWaiters;
  bool _hasPendingChunk = false;
  std::optional<::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>>> _pendingChunk;
};

void runFetch(std::shared_ptr<FetchState> state, PreparedRequest request);

// Tracks active fetch states so stopRuntime can cancel worker threads and their sockets.
void trackFetchState(const std::shared_ptr<FetchState>& state);
void shutdownFetching();

} // namespace margelo::nitro::networking::harmony
