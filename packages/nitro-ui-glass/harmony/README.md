# NitroGlass for HarmonyOS

HarmonyOS sources for `nitro-ui-glass`. ArkUI has no glass effect that matches
`LiquidGlassView` yet, so this directory is the placeholder for the native view
implementation. It belongs to the ArkUI renderer work (`Zcating/nitro-ui#3`).
Do not hand-write ArkTS bindings here; nitrogen generates them from the spec.
`nitro.json` names the module `NitroGlass` through `harmony.harmonyModuleName`.
