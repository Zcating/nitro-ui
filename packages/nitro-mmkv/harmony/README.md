# NitroStorage for HarmonyOS

HarmonyOS sources for `nitro-mmkv`. MMKV's core is C++ and can be reused, but the file
and process integration has to be ported to OHOS. Do not hand-write ArkTS bindings here;
nitrogen generates them from the spec (committed under `nitrogen/generated/harmony/`),
but this package has no Harmony implementation or CMake host target yet. `nitro.json`
names the module `NitroStorage` through `harmony.harmonyModuleName`.
