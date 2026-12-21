# NitroStorage for HarmonyOS

HarmonyOS (OpenHarmony) implementation of `nitro-mmkv`. The shared C++ `HybridMMKV`
wrapper and Tencent's MMKV core (pinned submodule `third-party/mmkv` at `v2.4.2`) are
cross compiled for OHOS and linked into `libnitroui.so`.

## Sources

- `src/main/cpp/HybridMMKV.hpp` forwards the shared
  `packages/nitro-mmkv/cpp/include/NitroStorage/HybridMMKV.hpp`. Under `__OHOS__` the
  shared header includes the Nitrogen-generated `HybridMMKVSpec.hpp` and uses
  `margelo::nitro::storage::harmony`; `cpp/HybridMMKV.cpp` switches the matching
  namespace.
- `src/main/cpp/MMKVPlatform.cpp` implements `initializeMMKVPlatform()` and
  `digestMMKVId()`. It opens MMKV under `filesDirectory()/mmkv`, creates
  `filesDirectory()/mmkv-tmp` and assigns `mmkv::g_android_tmpDir`, and hashes store IDs
  with mbedTLS SHA-256 from the runtime's existing networking TLS dependency.
- The CMake wiring is in `packages/nitro-ui-runtime/harmony/CMakeLists.txt`, which adds
  `packages/nitro-mmkv/third-party/mmkv/Core`, compiles the generated
  `HybridMMKVSpecClass.cpp` and `NitroStorageHarmonyAutolinking.cpp`, and links `core`.
- `NitroUIHarmonyNapi.cpp` calls `margelo::nitro::storage::harmony::registerHarmonyClasses()`.

## Coverage and gaps

- Supported by the shared wrapper: `id`, `length`, `byteSize`, typed `set`/`get` for
  strings, numbers, booleans and `ArrayBuffer`, `contains`, `remove`, `getAllKeys`,
  `clearAll`, and `trim` for every configured store ID.
- Store files live in the app files directory. There is no Android `MMKVPlatform`
  multi-process or external storage handling; OHOS process integration is limited to the
  single runtime process.
- Logging uses MMKV's `MMKVLogInfo` level; MMKV core logs appear in hilog under the
  `MMKV` tag.
- Verified on device: `set`, `getString`, `getNumber`, `contains` and `remove`
  round-tripped on a temporary JS probe, with store files under `filesDirectory()/mmkv`.

`nitro.json` names the module `NitroStorage` through `harmony.harmonyModuleName`.
