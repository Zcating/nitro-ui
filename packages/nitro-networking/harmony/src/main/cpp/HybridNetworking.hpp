#pragma once

#include "HybridFetchCancellationSpec.hpp"
#include "HybridNetworkingSpec.hpp"
#include "HybridResponseSpec.hpp"

#include <memory>
#include <optional>
#include <string>

namespace margelo::nitro::networking::harmony {

class HybridNetworking final {
public:
  static ::margelo::nitro::Promise<std::shared_ptr<HybridResponseSpec>> fetch(
      const std::string& url, const std::optional<RequestOptions>& options,
      const std::optional<std::shared_ptr<HybridFetchCancellationSpec>>& cancellation);
};

} // namespace margelo::nitro::networking::harmony
