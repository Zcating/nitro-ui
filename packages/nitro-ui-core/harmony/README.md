# NitroUICore for HarmonyOS

HarmonyOS (OpenHarmony) implementation of `nitro-ui-core` HybridObjects in C++. Nitrogen's
`harmony` target generates the nitro-core JSI specs, `HybridClass` metadata, value
converters, Node-API glue, ArkTS wrappers, and `HarmonyAutolinking` under
`../nitrogen/generated/harmony/`; `nitro-ui-runtime` links the generated sources and
registers the classes in the standalone Hermes runtime.

## Implemented objects

| HybridObject | Status |
| --- | --- |
| `Platform` | Returns `harmony` for `Platform.OS`; `Platform.select` is resolved at bundle time. |
| `Logger` | Writes through `OH_LOG_Print` / hilog. |
| `Performance` | Uses steady and system clocks for time origin and now. |
| `AnimationFrameScheduler` | Schedules callbacks on the Harmony platform frame loop. |
| `Timers` | Timer primitives backed by the platform timer loop. |
| `NativeURL`, `NativeURLSearchParams` | ADA URL parser implementation. |
| `Linking` | `openURL` currently resolves without opening a URL. |

`src/main/cpp/HarmonyCoreClasses.{hpp,cpp}` contains the implementations. The
`src/main/cpp/Hybrid*.hpp` files are one-line forwarding headers to `HarmonyCoreClasses.hpp`
for Nitrogen's generated `Hybrid<Name>SpecClass.cpp` implementation includes; this
includes `HybridPlatform.hpp`, which now forwards to the real `HybridPlatform`
implementation.

OpenHarmony libc++ 15 compatibility lives in nitro-core's `NitroModules/Compat.hpp`
(included from `NitroDefines.hpp`). `nitro-ui-runtime` force-includes that header because
third-party `ada.cpp` still needs the libc++ 20 range helpers; the force-include can be
removed once the OpenHarmony SDK ships libc++ 16
(https://github.com/Zcating/nitro/issues/2,
https://github.com/Zcating/nitro/pull/3).

See `docs/harmony-coverage.md` for the full module status.
