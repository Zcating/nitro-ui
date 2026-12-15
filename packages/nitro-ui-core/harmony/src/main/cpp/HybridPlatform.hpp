#pragma once

#include <string_view>

namespace margelo::nitro::core::harmony {

/**
 * The HarmonyOS implementation of the `Platform` HybridObject.
 *
 * The Swift implementation is in `Sources/NitroUICore/HybridPlatform.swift` and the
 * Android one in `android/src/main/java/com/margelo/nitro/core/HybridPlatform.kt`.
 * HarmonyOS HybridObjects are implemented in C++ and exposed to ArkTS through
 * Node-API, so this class is the third implementation.
 *
 * TODO(Zcating/nitro#2): inherit from the generated `HybridPlatformSpec` and expose the
 * value through Node-API once nitrogen can generate harmony bindings for specs with
 * static properties. Until then this header is a narrow stub and is not compiled.
 */
class HybridPlatform final {
public:
  /** The value of `Platform.OS` on HarmonyOS. */
  static constexpr std::string_view OS = "harmony";
};

} // namespace margelo::nitro::core::harmony
