# NitroUIRuntime for HarmonyOS

HarmonyOS (OpenHarmony) runtime host for `nitro-ui-runtime`. It builds `libnitroui.so`
from the runtime, renderer, core, navigation, glass, layout, and Yoga sources, packages
it with `libhermes.so` and `libc++_shared.so` into the `nitro-ui-ohos` HAR, and exposes the
Node-API module `nitroui` consumed by ArkTS.

## Build

Run `packages/nitro-ui-runtime/harmony/build-ohos.sh` with the OpenHarmony NDK toolchain
file at `$HOME/Library/OpenHarmony/Sdk/26.0.0/native/build/cmake/ohos.toolchain.cmake`
(override with `OHOS_SDK_NATIVE`). Useful environment variables:

- `NITRO_UI_HARMONY_BUILD_DIR`, default `packages/nitro-ui-runtime/.build`
- `NITRO_UI_HARMONY_OUTPUT_DIR`, default `<build>/output`
- `NITRO_UI_HARMONY_FRAMEWORK_SOURCE`, path to the Static Hermes `framework.c` to compile
  into the library
- `NITRO_UI_HARMONY_JOBS`, default `2`

`packages/nitro-hermes/.build/output/libhermes.so` must exist; build it with
`packages/nitro-hermes/harmony/build-ohos.sh host` and `ohos` if needed.

The generated Harmony JSI sources and the `Compat.hpp` force-include need the `nitro-core`
native headers and generated output from `Zcating/nitro` PR #3 (`feat/nitrogen-harmony` at
`93bbc7e37`). The workspace catalog still pins `nitro-core` and `nitrogen` at nightly.137,
which predates those changes; bump both pins together once the fork is published.

`package-har.sh` creates `nitro-ui-ohos.har` from the built libraries, `har/index.ets`,
`har/oh-package.json5`, and a minimal `module.json5`/`build-profile.json5`.

## Sources

- `src/main/cpp/NitroUIHarmonyNapi.cpp` registers `start`, `stop`, and `reload`, creates
  the Hermes runtime, calls the generated `registerHarmonyClasses()` functions for the
  core, renderer, navigation, and glass packages after installing nitro-core, evaluates the
  Static Hermes unit (or a rawfile bundle when built without
  `NITRO_UI_HARMONY_FRAMEWORK_SOURCE`), and attaches the root ArkUI node to the
  `NodeContent`.
- `HarmonyPlatform.cpp` owns the viewport, safe-area insets, frame/timer scheduling, Node-API
  node API access, and rawfile reads.
- `HarmonyDispatcher.cpp` and `HarmonyThreadUtils.cpp` marshal JavaScript calls to the
  ArkUI main thread.
- `CMakeLists.txt` builds the runtime against the Nitrogen-generated harmony sources
  (`Hybrid<Name>SpecClass.cpp` and `<Module>HarmonyAutolinking.cpp`) from the core,
  renderer, navigation, and glass packages. Their HybridObject implementations live in the
  packed `Harmony*Classes.hpp` headers, with thin `Hybrid<Name>.hpp` forwarding headers for
  Nitrogen's generated implementation includes.
- OpenHarmony libc++ 15 compatibility lives in nitro-core's
  `NitroModules/Compat.hpp` (included from `NitroDefines.hpp`). `CMakeLists.txt` still
  force-includes that header while compiling because third-party `ada.cpp` uses the
  libc++ 20 range helpers without including nitro-core headers; remove the force-include
  once the OpenHarmony SDK ships libc++ 16
  (https://github.com/Zcating/nitro/issues/2,
  https://github.com/Zcating/nitro/pull/3).

`har/index.ets` is the only hand-written ArkTS surface, and it only forwards
`NitroUI.start` and `NitroUI.stop` to the generated Node-API module. HybridObject bindings
come from Nitrogen.

See `docs/harmony-coverage.md` for the verified capability matrix and known gaps.
