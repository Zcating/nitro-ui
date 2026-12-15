# NitroUIRuntime for HarmonyOS

HarmonyOS sources for `nitro-ui-runtime`. The runtime owns the JavaScript runtime, the
bundle loader and the Node-API host. The Static Hermes cross compile and the Node-API
relay are proven by `packages/nitro-hermes/harmony` and `apps/harmony-spike`; the hap
host integration belongs to `Zcating/nitro-ui#4`. Do not hand-write ArkTS bindings
here.
