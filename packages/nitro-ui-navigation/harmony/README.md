# NitroUINavigation for HarmonyOS

HarmonyOS sources for `nitro-ui-navigation`. The navigation screens need ArkUI
counterparts for stack, tab and split navigation, including the app-owned
`NavigationContainer` and gesture handling. That work belongs to the ArkUI renderer
(`Zcating/nitro-ui#3`). Do not hand-write ArkTS bindings here; nitrogen generates them
from the specs. `nitro.json` names the module `NitroUINavigation` through
`harmony.harmonyModuleName`.
