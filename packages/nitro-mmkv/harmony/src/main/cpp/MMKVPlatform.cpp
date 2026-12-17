#include <NitroStorage/MMKVPlatform.hpp>

#include "HarmonyPlatform.hpp"

#include <MMKV/MMKV.h>
#include <MMKV/MemoryFile.h>
#include <mbedtls/sha256.h>

#include <array>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>

namespace margelo::nitro::storage {
namespace {

  std::once_flag gInitialized;

} // namespace

void initializeMMKVPlatform() {
  std::call_once(gInitialized, [] {
    const std::string filesDirectory = ::margelo::nitro::harmony_runtime::filesDirectory();
    if (filesDirectory.empty()) {
      throw std::runtime_error("NitroUI filesDirectory is required before opening MMKV stores.");
    }
    const std::string rootDirectory = filesDirectory + "/mmkv";
    const std::string temporaryDirectory = filesDirectory + "/mmkv-tmp";
    mmkv::mkPath(temporaryDirectory);
    mmkv::g_android_tmpDir = temporaryDirectory;
    ::MMKV::initializeMMKV(rootDirectory, MMKVLogInfo);
  });
}

std::array<std::uint8_t, 32> digestMMKVId(std::string_view id) {
  std::array<std::uint8_t, 32> digest{};
  if (mbedtls_sha256(reinterpret_cast<const unsigned char*>(id.data()), id.size(), digest.data(), 0) != 0) {
    throw std::runtime_error("Could not hash the MMKV store ID.");
  }
  return digest;
}

} // namespace margelo::nitro::storage
