#pragma once

#include <NitroModules/Dispatcher.hpp>
#include <memory>

namespace margelo::nitro::harmony_runtime {

class HarmonyDispatcher final : public nitro::Dispatcher, public std::enable_shared_from_this<HarmonyDispatcher> {
public:
  explicit HarmonyDispatcher(facebook::jsi::Runtime& runtime);

  void runSync(std::function<void()>&& function) override;
  void runAsync(std::function<void()>&& function) override;
  bool isOnDispatcher() override;
  void enterJS(facebook::jsi::Runtime& runtime) override;
  void leaveJS(facebook::jsi::Runtime& runtime) noexcept override;

  void invalidate() noexcept;

private:
  void drainMicrotasks(facebook::jsi::Runtime& runtime) noexcept;

  facebook::jsi::Runtime* _runtime;
  size_t _entryDepth = 0;
  bool _active = true;
};

} // namespace margelo::nitro::harmony_runtime
