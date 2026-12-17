#pragma once

#if defined(__OHOS__)
#include "HybridMMKVSpec.hpp"
#else
#include <NitroStorage/HybridMMKVSpec.hpp>
#endif
#include <NitroStorage/MMKVPlatform.hpp>

#if defined(__OHOS__)
namespace margelo::nitro::storage::harmony {
#else
namespace margelo::nitro::storage {
#endif

class HybridMMKV final : public HybridMMKVSpec {
public:
  explicit HybridMMKV(const std::optional<Configuration>& configuration);

  std::string getId() override;
  double getLength() override;
  double getByteSize() override;
  void set(const std::string& key, const std::variant<bool, ArrayBuffer, std::string, double>& value) override;
  std::optional<std::string> getString(const std::string& key) override;
  std::optional<double> getNumber(const std::string& key) override;
  std::optional<bool> getBoolean(const std::string& key) override;
  std::optional<ArrayBuffer> getBuffer(const std::string& key) override;
  bool contains(const std::string& key) override;
  bool remove(const std::string& key) override;
  std::vector<std::string> getAllKeys() override;
  void clearAll() override;
  void trim() override;

private:
  const std::string _id;
  // MMKV owns the process-wide store. Closing it would invalidate other handles for this ID.
  MMKVStore& _store;
};

} // namespace margelo::nitro::storage
