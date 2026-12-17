# Nitro UI HarmonyOS spike

A minimal HarmonyOS application that proves the OpenHarmony port of nitro-ui's
JavaScript runtime works.

It shows three things at once:

1. **Static Hermes AOT.** The JavaScript bundle is compiled ahead of time on the host
   with `shermes -emit-c` and linked into the native module, so starting the compiled
   unit on the device does not compile the bundle again. The runtime still carries the
   Hermes compiler, though, and its `evaluate()` path uses it for source evaluation.
2. **A JSI round trip.** The JavaScript calls C++ functions (`__nitroHost.add`,
   `__nitroHost.multiply`) that the Node-API glue installs with
   `jsi::Function::createFromHostFunction`, and reads the return values.
3. **A React reconciler.** A real `react-reconciler` runs inside Hermes with a minimal
   host config. Every host operation crosses the JSI boundary into C++. The view tree it
   produces is echoed as a text dump into ArkUI `Text` components, so the text on the
   screen comes from JavaScript. Mapping each React node type to a real ArkUI component
   is not done here; that belongs to the nitrogen harmony target.

## Layout

| Path | Description |
| --- | --- |
| `src/app.ts` | The React reconciler and its host config. |
| `src/globals.ts` | The runtime shims Hermes needs (`console`, timers, `queueMicrotask`). |
| `src/entry.ts` | The bundle entry point. |
| `src/host-harness.ts` | Runs the same JavaScript on the build machine with a stub for the native side. |
| `scripts/build-js.ts` | Bundles the JavaScript into an IIFE that Hermes can evaluate. |
| `harmony/` | The ArkTS application (hvigor project). |

## Prerequisites

The spike build drives the engine build, the ohpm package manager and hvigor, so it
needs the whole toolchain, not just Bun:

* **Bun 1.4 or newer** (`bun --version`; this branch was built with `1.4.5`), to bundle
  the JavaScript.
* **DevEco Studio**, which ships `node`, `ohpm` and `hvigor`. Set `DEVECO_HOME` to your
  installation - there is no built-in default, but `/Applications/DevEco-Studio.app` and
  `~/Applications/DevEco-Studio.app` are probed when the variable is not set. `ohpm`
  lives at `Contents/tools/ohpm/bin/ohpm` and hvigor at
  `Contents/tools/hvigor/bin/hvigorw.js` inside it.
* **The OpenHarmony SDK** that hvigor links against. `DEVECO_SDK_HOME` defaults to
  `${DEVECO_HOME}/Contents/sdk`.
* **The native toolchain** for the engine cross compile. `OHOS_NATIVE_SDK` defaults to
  `~/Library/OpenHarmony/Sdk/26.0.0/native`.
* **`hdc`** on `PATH` (or point `HDC` at it), to install and start the HAP.
* **The Hermes submodule**:
  `git submodule update --init --recursive packages/nitro-hermes/hermes`.

The build output locations can be moved with `NITRO_UI_HARMONY_BUILD_DIR` (default
`packages/nitro-hermes/.build`) and `NITRO_UI_HARMONY_OUTPUT_DIR` (default
`packages/nitro-hermes/.build/output`). `build.sh` reads both, and so does
`packages/nitro-hermes/harmony/build-ohos.sh`.

The app is built with the bundle name in `AppScope/app.json5`, which the scripts read
instead of hardcoding it. HarmonyOS binds a signing profile to exactly one bundle name, so a
machine whose profile was issued for a different name has to override it with
`NITRO_UI_HARMONY_BUNDLE_NAME`; see [The bundle name](#the-bundle-name).

The device also has to be unlocked before the ability can be started; see below.

## Building and running

```sh
# The engine, the HAR and the HAP.
apps/harmony-spike/harmony/build.sh

# Install, start and print the log lines of this app.
apps/harmony-spike/harmony/run.sh
```

Or do it by hand:

```sh
hdc install apps/harmony-spike/harmony/entry/build/default/outputs/default/entry-default-signed.hap
hdc shell aa start -a EntryAbility -b com.margelo.nitro-ui.harmonydemo
hdc shell hilog | grep NITRO_UI_HARMONY_SPIKE
```

The device has to be unlocked before the ability can be started. HarmonyOS refuses to
start an ability while the screen is locked (error 10106102), and some builds lock the
screen after a very short timeout. Wake it up with `hdc shell power-shell wakeup` and
unlock it first.

The engine itself is built by `packages/nitro-hermes/harmony/build-ohos.sh`, which
`harmony/build.sh` calls.

## Checking the JavaScript without a device

```sh
bun run apps/harmony-spike/src/host-harness.ts
```

The harness replaces the native host object with a stub, so the reconciler wiring can be
verified on the build machine.

## Signing material

The repository carries no signing material. `build-profile.json5` has an empty
`signingConfigs` array and no product selects one, so a checkout without local material
assembles an unsigned HAP.

Put your own material in `harmony/signing.local.json`, next to `build.sh`. It is ignored
by git, and `signing.local.example.json` shows the shape:

```json
[
  {
    "name": "default",
    "type": "HarmonyOS",
    "material": {
      "certpath": "/path/to/debug.cer",
      "keyAlias": "debugKey",
      "keyPassword": "<DevEco-encrypted password>",
      "profile": "/path/to/debug.p7b",
      "signAlg": "SHA256withECDSA",
      "storeFile": "/path/to/debug.p12",
      "storePassword": "<DevEco-encrypted password>"
    }
  }
]
```

`build.sh` merges that file into `build-profile.json5` and restores the committed file
when the script exits, whether the build succeeded, failed or was interrupted, so the
working tree stays clean. `NITRO_UI_HARMONY_SIGNING_PROFILE` overrides the `profile` path
in that file, which is useful when the profile lives somewhere else than the other
material.

## The bundle name

The bundle name of the app is `com.margelo.nitro-ui.harmonydemo`, and it lives in
`app.json5`. Upstream nitro-ui has no HarmonyOS application and therefore no bundle id to
copy; the name follows the sibling nitro repository's `com.margelo.nitro.harmonydemo` so
the two forks stay symmetric. It is committed as is so that the repository does not carry
one machine's signing setup.

HarmonyOS binds a signing profile to exactly one bundle name: the `"bundle-name"` in the
profile (`.p7b`) has to match the bundle name of the app, or the build cannot be signed and
the HAP cannot be installed. The debug profile in `~/.ohos/config` on this machine is bound
to `com.actions.utils`, which is why a build with the committed name fails at the signing
step. Point `NITRO_UI_HARMONY_BUNDLE_NAME` at the name your profile was issued for:

```sh
NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils apps/harmony-spike/harmony/build.sh
NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils apps/harmony-spike/harmony/run.sh
```

`build.sh` only replaces the bundle name for the duration of the build and restores
`AppScope/app.json5` when it exits, also when a step fails or the build is interrupted, so
the working tree stays clean. Without the variable the script warns up front when the
signing profile is bound to another name, and explains the mismatch if hvigor fails.
`run.sh` reads the bundle name from `app.json5` by default and accepts the same variable,
so it can start a HAP that was built with an override.
