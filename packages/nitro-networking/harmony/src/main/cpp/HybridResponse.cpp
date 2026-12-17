#include "HybridResponse.hpp"

#include "FetchState.hpp"

namespace margelo::nitro::networking::harmony {

HybridResponse::HybridResponse(double status, std::unordered_map<std::string, std::string> headers,
                               std::vector<ResponseHeader> headerEntries, std::string url,
                               bool redirected, std::string contentType, std::shared_ptr<FetchState> state)
    : _status(status),
      _headers(std::move(headers)),
      _headerEntries(std::move(headerEntries)),
      _url(std::move(url)),
      _redirected(redirected),
      _contentType(std::move(contentType)),
      _state(std::move(state)) {}

HybridResponse::~HybridResponse() {
  if (_state) _state->cancelBody();
}

std::unordered_map<std::string, std::string> HybridResponse::getHeaders() {
  return _headers;
}

std::vector<ResponseHeader> HybridResponse::getHeaderEntries() {
  return _headerEntries;
}

double HybridResponse::getStatus() {
  return _status;
}

bool HybridResponse::getOk() {
  return _status >= 200 && _status < 300;
}

std::string HybridResponse::getStatusText() {
  return {};
}

std::string HybridResponse::getUrl() {
  return _url;
}

bool HybridResponse::getRedirected() {
  return _redirected;
}

ResponseType HybridResponse::getType() {
  return ResponseType::BASIC;
}

bool HybridResponse::getBodyUsed() {
  return _state ? _state->isBodyUsed() : false;
}

::margelo::nitro::Promise<::margelo::nitro::ArrayBuffer> HybridResponse::arrayBuffer() {
  return _state->arrayBuffer();
}

::margelo::nitro::Promise<::margelo::nitro::AnyJSON> HybridResponse::json() {
  return _state->json();
}

::margelo::nitro::Promise<std::string> HybridResponse::text() {
  return _state->text(_contentType);
}

::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>> HybridResponse::readBodyChunk() {
  return _state->readBodyChunk();
}

void HybridResponse::cancelBody() {
  if (_state) _state->cancelBody();
}

} // namespace margelo::nitro::networking::harmony
