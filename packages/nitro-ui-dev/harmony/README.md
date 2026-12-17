# NitroUIDev for HarmonyOS

HarmonyOS sources for `nitro-ui-dev`. The dev launcher, loading view, error overlay
and dev menu need ArkUI implementations and a host connection to the NitroUI dev
server. That belongs to the standalone hap host work (`Zcating/nitro-ui#4`). Do not
hand-write ArkTS bindings here; nitrogen generates them from the specs (committed under
`nitrogen/generated/harmony/`), but this package has no Harmony implementation or CMake
host target yet. `nitro.json` names the module `NitroUIDev` through
`harmony.harmonyModuleName`.
