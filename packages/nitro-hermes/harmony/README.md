# Hermes for OpenHarmony

This folder builds the Hermes engine that nitro-ui uses for its JavaScript, for
OpenHarmony (HarmonyOS NEXT) `arm64-v8a`, and packages it as a `.har` that ohpm can
consume.

The Apple side of nitro-ui builds Hermes through SwiftPM (see `../Package.swift`), which
requires Xcode 27 / Swift 6.4 and only runs on Apple platforms. Nothing in this folder
uses SwiftPM: the very same pinned Hermes sources in `../hermes` are cross compiled with
the OpenHarmony NDK and CMake.

## What is built

| Artifact | Description |
| --- | --- |
| `libhermes.so` | The Hermes engine (VM + JSI), cross compiled for OpenHarmony arm64. |
| `libnitrohermes.so` | The Node-API glue. It creates the runtime, evaluates JavaScript and exposes the JSI host functions. |
| `nitro-hermes-ohos.har` | A HAR that ships both libraries in `libs/arm64-v8a/` plus the ArkTS API (`index.ets`). |

## Prerequisites

* The OpenHarmony SDK with the native toolchain. The default location on this machine is
  `~/Library/OpenHarmony/Sdk/26.0.0/native`, which contains `aarch64-unknown-linux-ohos-clang`
  and `build/cmake/ohos.toolchain.cmake`.
* CMake 3.21 or newer and Ninja.
* Python 3 (Hermes uses it for a few build steps).
* A checkout with the Hermes submodule initialized:
  `git submodule update --init --recursive packages/nitro-hermes/hermes`

Everything is built under `packages/nitro-hermes/.build`, which you can move with
`NITRO_UI_HARMONY_BUILD_DIR`.

## Production compiler flags

The production Static Hermes flags are defined once in `../src/shermes-flags.txt`
(`-O -g0 -Xes6-block-scoping -Xasync-generators`). Both `build-ohos.sh framework` and
the iOS/Android release bundler (`packages/bundler/src/release.ts`, through
`nitro-hermes/flags`) read that file. The `-Xes6-block-scoping` and `-Xasync-generators`
switches must match the runtime configuration in `NitroUIHarmonyNapi.cpp`
(`withES6BlockScoping(true)`, `withEnableAsyncGenerators(true)`); without them the AOT
unit starts but throws `TypeError: '19.3.0' is not a function`.

## Building

```sh
# 1. Build the host compilers (shermes + hermesc) and cross compile the engine,
#    then package the HAR.
packages/nitro-hermes/harmony/build-ohos.sh

# The individual steps are also available:
packages/nitro-hermes/harmony/build-ohos.sh host   # host compilers only
packages/nitro-hermes/harmony/build-ohos.sh ohos   # cross compile only
packages/nitro-hermes/harmony/build-ohos.sh har    # package the HAR only
```

The script cross compiles with `-j2` by default, because a full Hermes build needs a lot
of memory. Change it with `NITRO_UI_HARMONY_JOBS`.

Useful environment variables:

| Variable | Default | Description |
| --- | --- | --- |
| `OHOS_NATIVE_SDK` | `~/Library/OpenHarmony/Sdk/26.0.0/native` | The native SDK that holds the toolchain. |
| `OHOS_ARCH` | `arm64-v8a` | The target ABI. |
| `NITRO_UI_HARMONY_BUILD_DIR` | `packages/nitro-hermes/.build` | Where the build directories live. |
| `NITRO_UI_HARMONY_OUTPUT_DIR` | `packages/nitro-hermes/.build/output` | Where the artifacts are written. |
| `NITRO_UI_HARMONY_JOBS` | `2` | How many compiler processes the build uses. |
| `NITRO_UI_HARMONY_BUNDLE_NAME` | the name in `apps/harmony-spike/harmony/AppScope/app.json5` | The bundle name the spike is built and run with. Read by the spike's `build.sh` and `run.sh`, not by this engine build. |

## Running the spike

The spike application in `apps/harmony-spike` loads the bundle from the `rawfile`
resources, runs it inside Hermes, and turns the view tree that the React reconciler
produced into a text dump shown in ArkUI `Text` components.

The engine build only needs the prerequisites above. The spike build on top of it also
needs:

* **Bun 1.4 or newer** (this branch was built with `1.4.5`), to bundle the JavaScript.
* **DevEco Studio**, for `node`, `ohpm` and `hvigor`. Set `DEVECO_HOME` to your
  installation - there is no built-in default, but `/Applications/DevEco-Studio.app` and
  `~/Applications/DevEco-Studio.app` are probed when the variable is not set. `ohpm` is at
  `Contents/tools/ohpm/bin/ohpm` and hvigor at `Contents/tools/hvigor/bin/hvigorw.js`
  inside it. `DEVECO_SDK_HOME` defaults to `${DEVECO_HOME}/Contents/sdk`.
* **`hdc`** on `PATH` (or point `HDC` at it), to install and start the HAP.
* The Hermes submodule, the OpenHarmony SDK and the native toolchain listed above. The
  spike passes `NITRO_UI_HARMONY_BUILD_DIR` and `NITRO_UI_HARMONY_OUTPUT_DIR` through to
  the engine build, so it reads the unit and the HAR from wherever those point.

```sh
# Build the engine, the HAR and the HAP.
packages/nitro-hermes/harmony/build-ohos.sh
apps/harmony-spike/harmony/build.sh

# Install and start it on a device.
apps/harmony-spike/harmony/run.sh
```

The HAP is built with the bundle name committed in
`apps/harmony-spike/harmony/AppScope/app.json5` (`com.margelo.nitro-ui.harmonydemo`).
HarmonyOS binds a signing profile to exactly one bundle name, so a machine whose profile
was issued for another name has to override it, or hvigor cannot sign the HAP and the
device refuses to install it:

```sh
NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils apps/harmony-spike/harmony/build.sh
NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils apps/harmony-spike/harmony/run.sh
```

`build.sh` replaces the name in `AppScope/app.json5` only while it builds and restores the
file when it exits, also on failure, so `git status` stays clean. `run.sh` reads the name
from `app.json5` and accepts the same variable, which it needs for a HAP that was built
with an override.

The device has to be unlocked before the ability can be started. HarmonyOS refuses to
start an ability while the screen is locked (error 10106102), so wake it up with
`hdc shell power-shell wakeup` and unlock it first.

## Differences to the Apple build

* **No Intl.** Hermes only ships Intl backends for Apple and Android. Its ICU backed
  implementation was removed upstream, so `HERMES_ENABLE_INTL` is off and the runtime is
  created with `withIntl(false)`.
* **No JIT.** `HERMESVM_ALLOW_JIT` is `0`, exactly like the Android build.
* **No Boost.Context fibers.** `HERMES_ALLOW_BOOST_CONTEXT` is `0`, like Android.
* **The internal JavaScript is compiled natively.**
  `HERMESVM_INTERNAL_JAVASCRIPT_NATIVE` is on, so the build needs a host `shermes`
  binary. `build-ohos.sh host` builds it, and the cross build imports it through
  `cmake/ImportHostCompilers.cmake`.
* **The C++ standard library is shared.** `OHOS_STL=c++_shared`, so the HAP has to ship
  `libc++_shared.so`. DevEco adds it automatically.
* **Debug symbols and the debugger are off.** `HERMES_ENABLE_DEBUGGER` is `0`.
