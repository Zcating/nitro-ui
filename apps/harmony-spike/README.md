# Nitro UI HarmonyOS spike

A minimal HarmonyOS application that proves the OpenHarmony port of nitro-ui's
JavaScript runtime works.

It shows three things at once:

1. **Static Hermes AOT.** The JavaScript bundle is compiled ahead of time with
   `shermes -emit-c` and linked into the native module. The device starts the compiled
   unit, so it never needs a JavaScript compiler.
2. **A JSI round trip.** The JavaScript calls C++ functions (`__nitroHost.add`,
   `__nitroHost.multiply`) that the Node-API glue installs with
   `jsi::Function::createFromHostFunction`, and reads the return values.
3. **A React reconciler.** A real `react-reconciler` runs inside Hermes with a minimal
   host config. Every host operation crosses the JSI boundary into C++. The view tree it
   produces is turned into ArkUI components, so the text on the screen comes from
   JavaScript.

## Layout

| Path | Description |
| --- | --- |
| `src/app.ts` | The React reconciler and its host config. |
| `src/globals.ts` | The runtime shims Hermes needs (`console`, timers, `queueMicrotask`). |
| `src/entry.ts` | The bundle entry point. |
| `src/host-harness.ts` | Runs the same JavaScript on the build machine with a stub for the native side. |
| `scripts/build-js.ts` | Bundles the JavaScript into an IIFE that Hermes can evaluate. |
| `harmony/` | The ArkTS application (hvigor project). |

## Building and running

```sh
# The engine, the HAR and the HAP.
apps/harmony-spike/harmony/build.sh

# Install and start.
hdc install apps/harmony-spike/harmony/entry/build/default/outputs/default/entry-default-signed.hap
hdc shell aa start -a EntryAbility -b com.actions.utils

# The log.
hdc shell hilog | grep NITRO_UI_HARMONY_SPIKE
```

The engine itself is built by `packages/nitro-hermes/harmony/build-ohos.sh`, which
`harmony/build.sh` calls.

## Checking the JavaScript without a device

```sh
bun run apps/harmony-spike/src/host-harness.ts
```

The harness replaces the native host object with a stub, so the reconciler wiring can be
verified on the build machine.

## The bundle name

The spike uses the bundle name `com.actions.utils`, because the debug signing material
in `~/.ohos/config` is bound to that bundle name. Any other bundle name needs its own
signing profile.
