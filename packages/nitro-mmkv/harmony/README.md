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
- Store files live in the app files directory. Multi-process OHOS integration is not
  implemented: the shared wrapper opens every store with the default single-process
  `MMKVStore::mmkvWithID(identifier)`. Tencent MMKV v2.4.2 still ships
  `MMKV_MULTI_PROCESS` and the OHOS build compiles `InterProcessLock_Android.cpp` (fcntl
  open-file-description locks), and the OpenHarmony MMKV README documents
  `MMKV.MULTI_PROCESS_MODE`, but this app cannot opt into a second process: the example
  HAP runs its single UIAbility in the default process with `allowMultiProcess: false`
  (`bm dump` on device), and HarmonyOS only offers per-ability `process` names on
  PC/2in1/tablet and module-level custom processes for system apps. Opening one store from
  two processes without `MMKV_MULTI_PROCESS` can return stale values or corrupt the store
  file, so apps must keep one runtime process per store. A two-process device probe could
  not run because `hdc shell` is `uid=2000(shell)` in SELinux domain `u:r:sh:s0`, which
  cannot execute binaries in `/data/local/tmp` and cannot write the app's `files/mmkv`
  directory.
- Logging uses MMKV's `MMKVLogInfo` level; MMKV core logs appear in hilog under the
  `MMKV` tag.
- Verified on device: `set`, `getString`, `getNumber`, `contains` and `remove`
  round-tripped on a temporary JS probe, with store files under `filesDirectory()/mmkv`.

`nitro.json` names the module `NitroStorage` through `harmony.harmonyModuleName`.
