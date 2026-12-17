# NitroUINetworking for HarmonyOS

HarmonyOS sources for `nitro-networking`. The networking stack is C++ (libwebsockets
and mbedTLS) and can be shared with the other platforms, but the OHOS socket, TLS and
certificate integration has to be validated before the module builds for HarmonyOS.
Do not hand-write ArkTS bindings here; nitrogen generates them from the specs (committed
under `nitrogen/generated/harmony/`), but this package has no Harmony implementation or
CMake host target yet. `nitro.json` names the module `NitroUINetworking` through
`harmony.harmonyModuleName`.
