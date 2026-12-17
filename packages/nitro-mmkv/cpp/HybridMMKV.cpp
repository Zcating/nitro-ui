#include "MMKVCore.hpp"
#include <NitroStorage/HybridMMKV.hpp>

#include <stdexcept>
#include <string_view>
#include <type_traits>

#if defined(__OHOS__)
namespace margelo::nitro::storage::harmony {
#else
namespace margelo::nitro::storage {
#endif
namespace {

  MMKVStore& openStore(const std::string& id) {
    if (id.empty()) {
      throw std::invalid_argument("MMKV ID must be a nonempty string.");
    }
    initializeMMKVPlatform();

    const auto digest = digestMMKVId(id);
    constexpr std::string_view hex = "0123456789abcdef";
    std::string identifier = "nitro-ui-storage-";
    identifier.reserve(identifier.size() + digest.size() * 2);
    for (const auto byte : digest) {
      identifier.push_back(hex[byte >> 4]);
      identifier.push_back(hex[byte & 0x0f]);
    }

    auto* store = MMKVStore::mmkvWithID(identifier);
    if (store == nullptr) {
      throw std::runtime_error("Could not open MMKV.");
    }
    return *store;
  }

} // namespace

HybridMMKV::HybridMMKV(const std::optional<Configuration>& configuration)
    : _id(configuration && configuration->id ? *configuration->id : "mmkv.default"), _store(openStore(_id)) {}

std::string HybridMMKV::getId() {
  return _id;
}

double HybridMMKV::getLength() {
  return static_cast<double>(_store.count());
}

double HybridMMKV::getByteSize() {
  return static_cast<double>(_store.actualSize());
}

void HybridMMKV::set(const std::string& key, const std::variant<bool, ArrayBuffer, std::string, double>& value) {
  if (key.empty()) {
    throw std::invalid_argument("MMKV key must be a nonempty string.");
  }

  std::string encodedKey;
  const auto nativeKey = encodeMMKVString(key, encodedKey);
  const bool saved = std::visit([&](const auto& payload) {
    using Payload = std::decay_t<decltype(payload)>;
    if constexpr (std::is_same_v<Payload, ArrayBuffer>) {
      const size_t size = payload.size();
      if (size == 0) {
        const mmkv::MMBuffer empty;
        return _store.set(empty, nativeKey);
      }
      auto* data = payload.data();
      if (data == nullptr) {
        throw std::invalid_argument("MMKV buffer is unavailable.");
      }
      mmkv::MMBuffer bytes(data, size, mmkv::MMBufferNoCopy);
      return _store.set(bytes, nativeKey);
    } else if constexpr (std::is_same_v<Payload, std::string>) {
      std::string encodedValue;
      const auto nativeValue = encodeMMKVString(payload, encodedValue);
      return _store.set(nativeValue, nativeKey);
    } else {
      return _store.set(payload, nativeKey);
    }
  }, value);

  if (saved == false) {
    throw std::runtime_error("Could not write to MMKV.");
  }
}

std::optional<std::string> HybridMMKV::getString(const std::string& key) {
  std::string encodedKey;
  const auto nativeKey = encodeMMKVString(key, encodedKey);
  std::string value;
  const bool found = _store.getString(nativeKey, value);
  if (found == false) return std::nullopt;
  decodeMMKVString(value);
  return value;
}

std::optional<double> HybridMMKV::getNumber(const std::string& key) {
  std::string encodedKey;
  const auto nativeKey = encodeMMKVString(key, encodedKey);
  bool found = false;
  const double value = _store.getDouble(nativeKey, 0, &found);
  if (found == false) return std::nullopt;
  return value;
}

std::optional<bool> HybridMMKV::getBoolean(const std::string& key) {
  std::string encodedKey;
  const auto nativeKey = encodeMMKVString(key, encodedKey);
  bool found = false;
  const bool value = _store.getBool(nativeKey, false, &found);
  if (found == false) return std::nullopt;
  return value;
}

std::optional<ArrayBuffer> HybridMMKV::getBuffer(const std::string& key) {
  std::string encodedKey;
  const auto nativeKey = encodeMMKVString(key, encodedKey);
  mmkv::MMBuffer bytes;
  const bool found = _store.getBytes(nativeKey, bytes);
  if (found == false) return std::nullopt;
  const auto* data = static_cast<const std::uint8_t*>(bytes.getPtr());
  const size_t size = bytes.length();
  return ArrayBuffer::copy(data, size);
}

bool HybridMMKV::contains(const std::string& key) {
  std::string encodedKey;
  const auto nativeKey = encodeMMKVString(key, encodedKey);
  return _store.containsKey(nativeKey);
}

bool HybridMMKV::remove(const std::string& key) {
  std::string encodedKey;
  const auto nativeKey = encodeMMKVString(key, encodedKey);
  return _store.removeValueForKey(nativeKey);
}

std::vector<std::string> HybridMMKV::getAllKeys() {
#if defined(__APPLE__)
  return getMMKVPlatformKeys(_store);
#else
  auto keys = _store.allKeys();
  for (auto& key : keys) {
    decodeMMKVString(key);
  }
  return keys;
#endif
}

void HybridMMKV::clearAll() {
  _store.clearAll();
}

void HybridMMKV::trim() {
  _store.trim();
  _store.clearMemoryCache();
}

} // namespace margelo::nitro::storage
