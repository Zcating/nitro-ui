#include "HybridFetchCancellation.hpp"

#include "FetchState.hpp"

#include <algorithm>

namespace margelo::nitro::networking::harmony {

bool HybridFetchCancellation::getCancelled() {
  std::lock_guard<std::mutex> lock(_mutex);
  return _cancelled;
}

void HybridFetchCancellation::cancel() {
  std::vector<std::shared_ptr<FetchState>> states;
  {
    std::lock_guard<std::mutex> lock(_mutex);
    if (_cancelled) return;
    _cancelled = true;
    states.reserve(_states.size());
    for (const auto& weak : _states) {
      if (auto state = weak.lock()) states.push_back(std::move(state));
    }
    _states.clear();
  }
  for (const auto& state : states) {
    state->cancel("The request was cancelled.");
  }
}

bool HybridFetchCancellation::attach(const std::shared_ptr<FetchState>& state) {
  std::lock_guard<std::mutex> lock(_mutex);
  if (_cancelled) return false;
  _states.erase(std::remove_if(_states.begin(), _states.end(),
                               [](const std::weak_ptr<FetchState>& weak) { return weak.expired(); }),
                _states.end());
  _states.push_back(state);
  return true;
}

} // namespace margelo::nitro::networking::harmony
