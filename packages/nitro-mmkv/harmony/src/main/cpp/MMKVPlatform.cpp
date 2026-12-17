#include <NitroStorage/MMKVPlatform.hpp>

#include "HarmonyPlatform.hpp"

#include <MMKV/MMKV.h>
#include <MMKV/MemoryFile.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>

namespace margelo::nitro::storage {
namespace {

  constexpr std::array<std::uint32_t, 64> kSha256RoundConstants = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
      0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
      0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
      0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
      0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
      0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
      0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
      0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
  };

  std::uint32_t rotateRight(std::uint32_t value, std::uint32_t bits) {
    return (value >> bits) | (value << (32 - bits));
  }

  void sha256Block(std::array<std::uint32_t, 8>& state, const std::uint8_t* block) {
    std::array<std::uint32_t, 64> words{};
    for (std::size_t index = 0; index < 16; ++index) {
      const auto offset = index * 4;
      words[index] = (static_cast<std::uint32_t>(block[offset]) << 24) |
                     (static_cast<std::uint32_t>(block[offset + 1]) << 16) |
                     (static_cast<std::uint32_t>(block[offset + 2]) << 8) |
                     static_cast<std::uint32_t>(block[offset + 3]);
    }
    for (std::size_t index = 16; index < 64; ++index) {
      const auto s0 = rotateRight(words[index - 15], 7) ^ rotateRight(words[index - 15], 18) ^ (words[index - 15] >> 3);
      const auto s1 = rotateRight(words[index - 2], 17) ^ rotateRight(words[index - 2], 19) ^ (words[index - 2] >> 10);
      words[index] = words[index - 16] + s0 + words[index - 7] + s1;
    }

    auto a = state[0];
    auto b = state[1];
    auto c = state[2];
    auto d = state[3];
    auto e = state[4];
    auto f = state[5];
    auto g = state[6];
    auto h = state[7];
    for (std::size_t index = 0; index < 64; ++index) {
      const auto s1 = rotateRight(e, 6) ^ rotateRight(e, 11) ^ rotateRight(e, 25);
      const auto choose = (e & f) ^ (~e & g);
      const auto temp1 = h + s1 + choose + kSha256RoundConstants[index] + words[index];
      const auto s0 = rotateRight(a, 2) ^ rotateRight(a, 13) ^ rotateRight(a, 22);
      const auto majority = (a & b) ^ (a & c) ^ (b & c);
      const auto temp2 = s0 + majority;
      h = g;
      g = f;
      f = e;
      e = d + temp1;
      d = c;
      c = b;
      b = a;
      a = temp1 + temp2;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
  }

  std::array<std::uint8_t, 32> sha256(std::string_view value) {
    std::array<std::uint32_t, 8> state = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    };

    const auto* bytes = reinterpret_cast<const std::uint8_t*>(value.data());
    size_t offset = 0;
    for (; offset + 64 <= value.size(); offset += 64) {
      sha256Block(state, bytes + offset);
    }

    std::array<std::uint8_t, 128> tail{};
    const auto remaining = value.size() - offset;
    if (remaining > 0) {
      std::memcpy(tail.data(), bytes + offset, remaining);
    }
    tail[remaining] = 0x80;
    const auto paddedBlocks = remaining + 1 + 8 <= 64 ? 1 : 2;
    const auto lengthOffset = paddedBlocks * 64 - 8;
    const auto bitLength = static_cast<std::uint64_t>(value.size()) * 8;
    for (std::size_t index = 0; index < 8; ++index) {
      tail[lengthOffset + index] = static_cast<std::uint8_t>(bitLength >> (56 - index * 8));
    }
    for (std::size_t block = 0; block < paddedBlocks; ++block) {
      sha256Block(state, tail.data() + block * 64);
    }

    std::array<std::uint8_t, 32> digest{};
    for (std::size_t index = 0; index < state.size(); ++index) {
      digest[index * 4] = static_cast<std::uint8_t>(state[index] >> 24);
      digest[index * 4 + 1] = static_cast<std::uint8_t>(state[index] >> 16);
      digest[index * 4 + 2] = static_cast<std::uint8_t>(state[index] >> 8);
      digest[index * 4 + 3] = static_cast<std::uint8_t>(state[index]);
    }
    return digest;
  }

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
  return sha256(id);
}

} // namespace margelo::nitro::storage
