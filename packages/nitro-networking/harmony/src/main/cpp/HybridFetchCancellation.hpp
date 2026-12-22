#pragma once

#include "HybridFetchCancellationSpec.hpp"

#include <memory>
#include <mutex>
#include <vector>

namespace margelo::nitro::networking::harmony {

class FetchState;

class HybridFetchCancellation final : public virtual HybridFetchCancellationSpec {
public:
  HybridFetchCancellation() = default;
  ~HybridFetchCancellation() override = default;

  bool getCancelled() override;
  void cancel() override;

  bool attach(const std::shared_ptr<FetchState>& state);

private:
  std::mutex _mutex;
  bool _cancelled = false;
  std::vector<std::weak_ptr<FetchState>> _states;
};

} // namespace margelo::nitro::networking::harmony
