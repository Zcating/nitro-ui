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

`build-profile.json5` ships an empty `signingConfigs` array and no product selects a
signing configuration, so the template builds an unsigned HAP. Signing material stays
out of the repository; an app adds its own configuration to its `harmony/` project.
