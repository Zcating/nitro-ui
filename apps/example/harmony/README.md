# NitroUI HarmonyOS example

Stage-model OpenHarmony application that hosts the NitroUI runtime through a
`ContentSlot` and `NodeContent`.

## Build

Prerequisites:

- DevEco Studio with the OpenHarmony SDK 26.0.0 toolchain
- `hdc` from the same SDK
- Hermes host compilers and OHOS libraries in `packages/nitro-hermes/.build` (build them
  with `packages/nitro-hermes/harmony/build-ohos.sh host` and `ohos` if missing)
- Optional local signing material in the untracked `signing.local.json`; see
  `signing.local.example.json`

Build the signed HAP with the default Static Hermes AOT pipeline:

```sh
NITRO_UI_HARMONY_BUNDLE_NAME="<bundle name in your signing profile>" \
  apps/example/harmony/build.sh
```

`build.sh` bundles the app for `harmony` into `entry/src/main/resources/rawfile/`, compiles
it to a Static Hermes C unit with `shermes`, builds `libnitroui.so` with Yoga and the
Harmony sources, packages `nitro-ui-ohos.har`, resolves ohpm dependencies, and assembles and
signs the HAP. The signing profile path comes from `signing.local.json`; if your profile is
bound to another bundle name, set `NITRO_UI_HARMONY_BUNDLE_NAME` to that name or the HAP is
left unsigned with a warning. The script restores `AppScope/app.json5` and
`build-profile.json5` when it exits.

The output is
`entry/build/default/outputs/default/entry-default-signed.hap` when signing material is
present, otherwise `entry-default-unsigned.hap`.

## Install and run

```sh
hdc -t <serial> install -r entry/build/default/outputs/default/entry-default-signed.hap
hdc -t <serial> shell aa start -a EntryAbility -b <bundle name>
```

`EntryAbility` requests a full-screen layout. `Index.ets` reads the display size, window
rect, and system/cutout avoid areas, then calls `NitroUI.start(...)` with the page's
`NodeContent` and `ResourceManager`.

See `docs/screenshots/harmony/` and `docs/harmony-coverage.md` for device screenshots and
the capability checklist.
