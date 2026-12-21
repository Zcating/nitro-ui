# NitroUIRuntime for HarmonyOS

HarmonyOS (OpenHarmony) runtime host for `nitro-ui-runtime`. It builds `libnitroui.so`
from the runtime, renderer, core, navigation, glass, layout, Yoga, storage, networking
and dev sources, packages it with `libhermes.so` and `libc++_shared.so` into the
`nitro-ui-ohos` HAR, and exposes the Node-API module `nitroui` consumed by ArkTS.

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

Third-party sources are submodules: `packages/nitro-mmkv/third-party/mmkv` (Tencent/MMKV
v2.4.2), `packages/nitro-networking/third-party/mbedtls` (v3.6.5, with its `framework`
submodule) and `packages/nitro-networking/third-party/libwebsockets`. Initialize them
with `git submodule update --init --recursive`. The runtime build compiles MMKV core,
mbedTLS and libwebsockets for OHOS and generates `cacert_pem.cpp` from
`third-party/nitro-fetch/cacert.pem`.

The generated Harmony JSI sources and the `Compat.hpp` force-include need the `nitro-core`
native headers and generated output from `Zcating/nitro` PR #3 (`feat/nitrogen-harmony` at
`93bbc7e37`). The workspace catalog still pins `nitro-core` and `nitrogen` at nightly.137,
which predates those changes; `config/nitro-fork.json` records the fork checkout and the
exact `node_modules` overlay, including the fork's JS version files so the native
`NITRO_VERSION` (`1.0.0-alpha.0`) matches the JS version and `NitroModules` does not warn.
Bump both pins together once the fork is published and drop the overlay.

`package-har.sh` creates `nitro-ui-ohos.har` from the built libraries, `har/index.ets`,
`har/oh-package.json5`, and a minimal `module.json5`/`build-profile.json5`.

## Sources

- `src/main/cpp/HarmonyRuntimeHost.{hpp,cpp}` owns the active `RuntimeHolder` (Hermes
  runtime, `HarmonyDispatcher`, renderer window and Node-API env) and exports
  `evaluateJavaScriptSource(source, sourceURL)` for evaluating scripts in that runtime's
  JS entry, `hasRuntime()`, and a reload handler that `Application.reloadRuntime()` invokes.
- `src/main/cpp/NitroUIHarmonyNapi.cpp` registers `start`, `stop`, `reload` and the host
  bridge exports (`setKeyboardHeight`, `setSafeArea`, `setViewport`, `setColorScheme`,
  `dispatchBackPress`), creates the Hermes runtime, installs a hilog-backed `console`
  global (Hermes has none before the bundle's `installGlobals` runs), installs nitro-core,
  calls the generated `registerHarmonyClasses()` functions for the core, renderer,
  navigation, glass, storage, networking and dev packages, installs `WebSocketRuntime`,
  evaluates the Static Hermes unit (or a rawfile bundle when built without
  `NITRO_UI_HARMONY_FRAMEWORK_SOURCE`), and attaches the root ArkUI node to the
  `NodeContent`. It parses the optional `NitroUIOptions` callbacks (`window`,
  `colorScheme`, `registerFont`, `openURL`, `dismissKeyboard`, `onSplashScreenChange`),
  installs the dispatcher-backed JS entry runner (`setHostJSEntry`) so host metric and
  completion callbacks drain Hermes microtasks, and clears it on stop. When
  `NitroUIOptions.devServerURL` is set, `start` skips the Static Hermes/rawfile evaluation
  and window creation and hands the URL to the dev session (`nitro-ui-dev`'s
  `startDevMode`), which shows the launcher and evaluates the downloaded dev scripts. On
  stop it calls `shutdownDev()` to invalidate in-flight dev loads, clear dev callbacks and
  native overlays before clearing the dispatcher.
- `HarmonyPlatform.cpp` owns the viewport, safe-area insets, keyboard height, system
  color scheme, back-press handler, listener lists, frame/timer scheduling, Node-API node
  API access, and rawfile reads. Host metric/appearance setters (`hostSetKeyboardHeightPx`,
  `hostSetSafeArea`, `hostSetViewport`, `hostSetSystemDark`) notify native listeners and
  call `drainMainThreadWork()`; host completions (`hostOpenURL`, `hostDismissKeyboard`,
  `hostSetSplashVisible`, `notifyFontRegistered`) call ArkTS through Node-API callbacks,
  with URL and keyboard completions delivered through a Node-API function whose native
  trampoline enters the JS entry so promise reactions run. `dispatchBackPress()` reports
  whether the active navigator handled the system Back key/gesture.
- `HarmonyDispatcher.cpp` and `HarmonyThreadUtils.cpp` marshal JavaScript calls to the
  ArkUI main thread.
- `CMakeLists.txt` builds the runtime against the Nitrogen-generated harmony sources
  (`Hybrid<Name>SpecClass.cpp` and `<Module>HarmonyAutolinking.cpp`) from the core,
  renderer, navigation, glass, storage, networking and dev packages. Their HybridObject
  implementations live in the packed `Harmony*Classes.hpp` headers or package
  `harmony/src/main/cpp` directories, with thin `Hybrid<Name>.hpp` forwarding headers for
  Nitrogen's generated implementation includes.
- OpenHarmony libc++ 15 (15004) compatibility lives in nitro-core's
  `NitroModules/Compat.hpp` (included from `NitroDefines.hpp`). `CMakeLists.txt` still
  force-includes that header while compiling because third-party ADA
  (`third-party/ada/src/ada.cpp`, plus the headers it pulls in) calls
  `std::ranges::{any_of,all_of,find_if,find_if_not,replace,stable_sort,lower_bound}`
  and `std::make_unique_for_overwrite` without including nitro-core headers; remove the
  force-include once the OpenHarmony SDK ships libc++ 16
  (https://github.com/Zcating/nitro/issues/2,
  https://github.com/Zcating/nitro/pull/3).

`har/index.ets` is the hand-written ArkTS surface around the Node-API module.
`NitroUI.start(options)` reads the initial color scheme from `resourceManager` when
`colorScheme` is omitted, resolves the host callbacks from options or defaults, forwards
the runtime configuration, and installs window observers (`window.on('avoidAreaChange')`,
`window.on('windowSizeChange')`, `window.on('keyboardHeightChange')`) and the
`ApplicationContext.on('environment')` color-mode observer; `NitroUI.stop()` removes them.
Default `openURL` starts an `ohos.want.action.viewData` Want with
`entity.system.browsable` through the host UIAbility context and completes the native
promise (resolving in JS, or rejecting with `No app could open <url>.`). Default
`dismissKeyboard` stops the input session, optionally clears focus, and completes when the
IME stops (the native promise also settles when the keyboard inset reaches 0). Optional
`openURL`, `dismissKeyboard`, `registerFont` and `onSplashScreenChange` callbacks can be
supplied by the host; `onSplashScreenChange` pairs with the ArkTS splash overlay in
`Index.ets`. `NitroUI.dispatchBackPress()` forwards to `nitroui.dispatchBackPress()` and
the `@Entry` page `Index.ets` returns it from `onBackPress()` so system Back reaches
navigation and `onAndroidBackPress` handlers. `NitroUIOptions` also has optional
`devServerURL` for dev mode. HybridObject bindings come from Nitrogen.

Splash visibility has no ArkUI window API that displays the app logo, so the example and
CLI template `Index.ets` host an ArkTS `Stack` overlay (app icon on
`$r('app.color.start_window_background')`) driven by `onSplashScreenChange`; screen
brightness stays fixed at 0.5 because the ArkUI NDK exposes no brightness accessor.

Remaining gaps: shared-element transitions and interactive navigation gestures
(edge-swipe back, drag-to-dismiss sheets, draggable detents) are not implemented; see
`packages/nitro-ui-navigation/harmony/README.md` and `docs/harmony-coverage.md`.

## Dev mode and Static Hermes AOT

Without `devServerURL`, startup is unchanged: a build with
`NITRO_UI_HARMONY_FRAMEWORK_SOURCE` evaluates the compiled Static Hermes unit, and a build
without it evaluates `rawfile/nitro-ui-harmony.js`. Both paths finish by creating the
window and calling `markDevAppLoaded()`.

With `devServerURL`, the runtime enters dev mode and does not evaluate the compiled unit.
The dev session downloads `client.js` and `app.js?platform=harmony` from the dev server,
or falls back to a saved copy when the server is unreachable, and evaluates them with
`evaluateJavaScriptSource`. The AOT code stays linked in `libnitroui.so` but is dormant
in that startup; dev mode does not replace or patch the compiled AOT unit. HMR patches
apply to the downloaded JS client and app, and `Application.reloadRuntime()` invokes the
dev reload handler, which consumes the `DevBundles.openAfterRestart()` server queued by
the dev client and re-evaluates the dev bundle in the same Hermes runtime rather than
creating a fresh runtime (with no queued server it shows the launcher). Module state and
native callbacks survive reloads. Release builds that omit `devServerURL` are unaffected.

See `docs/harmony-coverage.md` for the verified capability matrix and known gaps.
