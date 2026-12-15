# NitroUIRenderer for HarmonyOS

HarmonyOS sources for `nitro-ui-renderer`. This is where the ArkUI backend lives:
mapping React host nodes to ArkUI components, the layout bridge and the event and
gesture plumbing. The full component set is the job of `Zcating/nitro-ui#3`; this
directory only reserves its place in the platform convention. Do not hand-write ArkTS
bindings here; nitrogen generates them from the specs. `nitro.json` names the module
`NitroUIRenderer` through `harmony.harmonyModuleName`.
