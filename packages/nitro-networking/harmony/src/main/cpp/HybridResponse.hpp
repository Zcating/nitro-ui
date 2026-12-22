#pragma once

#include "HybridResponseSpec.hpp"

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace margelo::nitro::networking::harmony {

class FetchState;

struct ResponseMetadata {
  double status = 0;
  std::unordered_map<std::string, std::string> headers;
  std::vector<ResponseHeader> headerEntries;
  std::string url;
  bool redirected = false;
  std::string contentType;
};

class HybridResponse final : public virtual HybridResponseSpec {
public:
  HybridResponse(ResponseMetadata metadata, std::shared_ptr<FetchState> state);
  ~HybridResponse() override;

  std::unordered_map<std::string, std::string> getHeaders() override;
  std::vector<ResponseHeader> getHeaderEntries() override;
  double getStatus() override;
  bool getOk() override;
  std::string getStatusText() override;
  std::string getUrl() override;
  bool getRedirected() override;
  ResponseType getType() override;
  bool getBodyUsed() override;

  ::margelo::nitro::Promise<::margelo::nitro::ArrayBuffer> arrayBuffer() override;
  ::margelo::nitro::Promise<::margelo::nitro::AnyJSON> json() override;
  ::margelo::nitro::Promise<std::string> text() override;
  ::margelo::nitro::Promise<std::optional<::margelo::nitro::ArrayBuffer>> readBodyChunk() override;
  void cancelBody() override;

private:
  double _status;
  std::unordered_map<std::string, std::string> _headers;
  std::vector<ResponseHeader> _headerEntries;
  std::string _url;
  bool _redirected;
  std::string _contentType;
  std::shared_ptr<FetchState> _state;
};

} // namespace margelo::nitro::networking::harmony
