# NitroStorage for HarmonyOS

HarmonyOS sources for `nitro-mmkv`. MMKV's core is C++ and can be reused, but the file
and process integration has to be ported to OHOS. Do not hand-write ArkTS bindings
here; nitrogen generates them from the spec. `nitro.json` names the module
`NitroStorage` through `harmony.harmonyModuleName`.
