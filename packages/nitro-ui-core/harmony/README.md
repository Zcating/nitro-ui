# NitroUICore for HarmonyOS

HarmonyOS (OpenHarmony) implementation of `nitro-ui-core` HybridObjects in C++. Nitrogen's
`harmony` target generates the specification types and Node-API glue under
`../nitrogen/generated/harmony/`; the JSI adapter in `nitro-ui-runtime` connects them to
the standalone Hermes runtime.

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

`src/main/cpp/HarmonyCoreClasses.{hpp,cpp}` contains the implementations. The older
`HybridPlatform.hpp` stub is left in place but is not compiled.

Harmony `nitro-core` headers require the libc++ compatibility shims in
`packages/nitro-ui-runtime/harmony/src/main/cpp/` (`NitroCoreCompat.hpp` and
`compat/NitroModules/AnyJSON.hpp`) because the OpenHarmony libc++ 15 toolchain lacks
`std::make_unique_for_overwrite` and some C++20 range algorithms.

See `docs/harmony-coverage.md` for the full module status.
