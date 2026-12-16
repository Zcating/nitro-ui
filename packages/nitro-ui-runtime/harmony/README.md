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

`package-har.sh` creates `nitro-ui-ohos.har` from the built libraries, `har/index.ets`,
`har/oh-package.json5`, and a minimal `module.json5`/`build-profile.json5`.

## Sources

- `src/main/cpp/NitroUIHarmonyNapi.cpp` registers `start`, `stop`, and `reload`, creates
  the Hermes runtime, evaluates the Static Hermes unit (or a rawfile bundle when built
  without `NITRO_UI_HARMONY_FRAMEWORK_SOURCE`), and attaches the root ArkUI node to the
  `NodeContent`.
- `HarmonyPlatform.cpp` owns the viewport, safe-area insets, frame/timer scheduling, Node-API
  node API access, and rawfile reads.
- `HarmonyDispatcher.cpp` and `HarmonyThreadUtils.cpp` marshal JavaScript calls to the
  ArkUI main thread.
- `NitroHarmonyJsiBridge.hpp` and `scripts/generate-jsi.ts` adapt Nitrogen's Harmony
  Node-API specs and types to nitro-core JSI. This bridge exists because Nitrogen's Harmony
  target does not emit JSI bindings yet.
- `NitroCoreCompat.hpp` and `compat/NitroModules/AnyJSON.hpp` provide missing OpenHarmony
  libc++ 15 APIs (`std::make_unique_for_overwrite`, `std::ranges` helpers) and isolate the
  included nitro-core JSON header.

`har/index.ets` is the only hand-written ArkTS surface, and it only forwards
`NitroUI.start` and `NitroUI.stop` to the generated Node-API module. HybridObject bindings
come from Nitrogen.

See `docs/harmony-coverage.md` for the verified capability matrix and known gaps.
