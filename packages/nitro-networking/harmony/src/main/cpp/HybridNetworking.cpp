#include "HybridNetworking.hpp"

#include "FetchState.hpp"
#include "HarmonyHttp.hpp"
#include "HybridFetchCancellation.hpp"
#include "HybridResponse.hpp"

#include <NitroModules/RuntimeError.hpp>

#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace margelo::nitro::networking::harmony {
namespace {

  std::string methodName(RequestMethod method) {
    switch (method) {
      case RequestMethod::GET:
        return "GET";
      case RequestMethod::HEAD:
        return "HEAD";
      case RequestMethod::POST:
        return "POST";
      case RequestMethod::PUT:
        return "PUT";
      case RequestMethod::PATCH:
        return "PATCH";
      case RequestMethod::DELETE:
        return "DELETE";
      case RequestMethod::OPTIONS:
        return "OPTIONS";
    }
    throw std::runtime_error("Unsupported HTTP method.");
  }

  bool hasHeaderIgnoreCase(const std::unordered_map<std::string, std::string>& headers, const std::string& lowerName) {
    for (const auto& [name, value] : headers) {
      if (http::toLower(name) == lowerName) return true;
    }
    return false;
  }

} // namespace

::margelo::nitro::Promise<std::shared_ptr<HybridResponseSpec>> HybridNetworking::fetch(
    const std::string& url, const std::optional<RequestOptions>& options,
    const std::optional<std::shared_ptr<HybridFetchCancellationSpec>>& cancellation) {
  using Result = std::shared_ptr<HybridResponseSpec>;
  try {
    http::parseUrl(url);

    const RequestMethod method = options && options->method ? *options->method : RequestMethod::GET;
    const bool hasBody = options && (options->body.has_value() || options->bodyFormData.has_value());
    if (hasBody && (method == RequestMethod::GET || method == RequestMethod::HEAD)) {
      throw std::runtime_error("GET and HEAD requests cannot have a body.");
    }

    PreparedRequest request;
    request.url = url;
    request.method = methodName(method);

    if (options && options->headers.has_value()) {
      for (const auto& [name, value] : *options->headers) {
        if (name.empty() || name.find('\r') != std::string::npos || name.find('\n') != std::string::npos ||
            name.find(':') != std::string::npos || value.find('\r') != std::string::npos ||
            value.find('\n') != std::string::npos) {
          throw std::runtime_error("Invalid HTTP header.");
        }
        request.headers.emplace(name, value);
      }
    }

    if (options && options->bodyFormData.has_value()) {
      std::vector<PreparedPart> parts;
      parts.reserve(options->bodyFormData->size());
      for (const auto& part : *options->bodyFormData) {
        PreparedPart prepared;
        prepared.name = part.name;
        prepared.value = part.value;
        prepared.fileUri = part.fileUri;
        prepared.fileName = part.fileName;
        prepared.mimeType = part.mimeType;
        if (part.bytes.has_value()) {
          const auto& buffer = *part.bytes;
          const size_t size = buffer.size();
          if (size > 0) {
            const auto* data = buffer.data();
            if (data == nullptr) throw std::runtime_error("The FormData buffer is unavailable.");
            prepared.bytes = std::vector<uint8_t>(data, data + size);
          } else {
            prepared.bytes = std::vector<uint8_t>();
          }
        } else if (!part.value.has_value() && !part.fileUri.has_value()) {
          throw std::runtime_error("Missing FormData file URI or bytes.");
        }
        parts.push_back(std::move(prepared));
      }
      request.parts = std::move(parts);
    } else if (options && options->body.has_value()) {
      if (const auto* buffer = std::get_if<::margelo::nitro::ArrayBuffer>(&*options->body)) {
        const size_t size = buffer->size();
        std::vector<uint8_t> copy;
        if (size > 0) {
          const auto* data = buffer->data();
          if (data == nullptr) throw std::runtime_error("The request body buffer is unavailable.");
          copy.assign(data, data + size);
        }
        request.body = std::move(copy);
        if (!hasHeaderIgnoreCase(request.headers, "content-type")) {
          request.headers.emplace("Content-Type", "application/octet-stream");
        }
      } else {
        const auto& text = std::get<std::string>(*options->body);
        request.body = std::vector<uint8_t>(text.begin(), text.end());
        if (!hasHeaderIgnoreCase(request.headers, "content-type")) {
          request.headers.emplace("Content-Type", "text/plain;charset=UTF-8");
        }
      }
    }

    std::shared_ptr<HybridFetchCancellation> nativeCancellation;
    if (cancellation.has_value()) {
      nativeCancellation = std::dynamic_pointer_cast<HybridFetchCancellation>(*cancellation);
      if (!nativeCancellation) throw std::runtime_error("Invalid fetch cancellation object.");
    }

    auto state = std::make_shared<FetchState>();
    if (nativeCancellation && !nativeCancellation->attach(state)) {
      return ::margelo::nitro::Promise<Result>::rejected(
          ::margelo::nitro::makeException("The request was cancelled."));
    }
    auto promise = state->promise();
    try {
      std::thread worker([state, prepared = std::move(request)]() mutable {
        runFetch(state, std::move(prepared));
      });
      worker.detach();
    } catch (...) {
      state->failBody(std::current_exception());
    }
    return promise;
  } catch (...) {
    return ::margelo::nitro::Promise<Result>::rejected(std::current_exception());
  }
}

} // namespace margelo::nitro::networking::harmony
