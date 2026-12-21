# HarmonyOS project template

`project/` is the hvigor project that `initializeHarmony` copies into an app's
`harmony/` directory. It is an app-owned native project after creation, like `ios/`
and `android/`.

The template uses these placeholders, which `initializeHarmony` replaces:

| Placeholder | Value |
| --- | --- |
| `__BUNDLE_NAME__` | The HarmonyOS bundle name, for example `com.example.myapp`. |
| `__APP_NAME__` | The app's display name. |
| `__PACKAGE_NAME__` | The app's display name, lowercased, for `oh-package.json5`. |
| `__VERSION_NAME__` | The `nitro-ui-cli` package version. |

The entry page hosts the NitroUI runtime through `NodeContent` and imports `nitro-ui-ohos`.
The template ability forwards the `NitroUIDevServerURL` want string parameter to the page,
which passes it as `devServerURL` to `NitroUI.start` for dev mode. Both `oh-package.json5`
files depend on `nitro-ui-ohos` from `libs/nitro-ui-ohos.har`, which `nitro-ui harmony build`
builds from the runtime package and copies into the app's `harmony/libs/` directory. No
native sources are copied into the app project.

`entry/src/main/module.json5` requests `ohos.permission.INTERNET` so `fetch` can open
network connections in generated apps.

`build-profile.json5` ships an empty `signingConfigs` array and no product selects a
signing configuration, so the template builds an unsigned HAP. Signing material stays out
of the repository. Put local signing material in the untracked `harmony/signing.local.json`
following `signing.local.example.json`; `nitro-ui harmony build` merges it into
`build-profile.json5` only while hvigor runs and restores the file afterwards. If the
signing profile's `.p7b` is bound to another bundle name, the CLI builds with that name for
the local build unless `NITRO_UI_HARMONY_BUNDLE_NAME` is set.
