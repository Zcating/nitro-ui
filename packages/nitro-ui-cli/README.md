# NitroUI CLI

Prepare, build, and run NitroUI apps. Application components and `registerApp` come from `nitro-ui-renderer`. Install Bun on an Apple Silicon Mac or an x86-64 Linux or Windows host. Linux and Windows support Android builds. iOS builds use Xcode 27 and target iOS 16 or newer. Android builds use JDK 17, SDK 36, NDK 29.0.14206865 and CMake 3.22.1 and Python 3, and target Android API 26 or newer. Set `ANDROID_HOME` and add the SDK platform-tools to `PATH` for CLI device builds.

```sh
bunx create-nitro-ui@latest MyApp
cd MyApp
bun run start
```

`bun run start` starts the dev server that Debug builds load JavaScript from. Press `i` or `a` in it to build and open the app on iOS or Android, or `shift+i` or `shift+a` to open the last build without building. To build without the dev server:

```sh
bun run ios --device <simulator-UDID>
bun run android --device <adb-serial>
```

Use `xcrun simctl list devices booted` to find a running simulator. You can also open `ios/NitroUI.xcodeproj` in Xcode, select a simulator, and run the app after installing dependencies. For Android, use `adb devices` to find a connected device or running emulator, or open `android/` in Android Studio.

## App files

- `src/App.tsx` contains your UI. `src/index.tsx` calls `registerApp(App)`.
- `ios/` is your permanent Xcode project. Check it into Git. Edit delegates, signing, capabilities, bundle identifiers, versions and targets here. Ordinary app-native Swift code can live alongside `AppDelegate.swift`.
- `android/` is your permanent Gradle project. Its Activity, manifest, application ID, signing, variants and dependencies belong to the app. It applies the SDK-owned `com.margelo.nitroui` Gradle plugin.
- `harmony/` is your permanent HarmonyOS hvigor project. `AppScope/app.json5` owns the bundle name and `build-profile.json5` owns products, signing and SDK versions. The entry page hosts the NitroUI runtime and its ohpm dependency consumes the `nitro-ui-ohos` HAR built by the CLI.
- `Modules/` contains local Nitro modules with TypeScript specs, Swift implementations and Kotlin implementations.
- `app.json` selects the JavaScript entry, native build target, module locations and optional native layout provider. Set `layoutEngine` to an installed provider’s package name and rebuild to switch engines. [Layout provider contract](../nitro-ui-layout/README.md) The [React Compiler](https://react.dev/learn/react-compiler) runs on the app's own code in every build and in `nitro-ui test`. Set `reactCompiler` to `false` to turn it off.
- `tsconfig.json` extends this package's application configuration.

The CLI creates the initial native projects once through the starter. Preparation never rewrites `ios/`, `android/` or your module implementations. `.nitro/` contains disposable build settings, Swift package wrapper manifests, registration glue and directory links. Keep it out of version control.

Node package resolution locates the framework's exact npm dependencies, including the pinned upstream `nitro-core`. Each wrapper links its source directories to the installed package and supplies a regular `Package.swift` so SwiftPM can resolve sibling dependencies. There are no mirrored native source trees. Unchanged links and manifests stay in place across preparation, including while Xcode is open. Android Gradle and CMake consume the resolved package paths directly; their generated configuration, registration glue and runtime build output live in `.nitro/android/`. Native source trees are not copied.

## Native modules

`nitro-ui prepare` links packages declared in the app's `dependencies` and installed `optionalDependencies` when their `nitro.json` specifies `"environment": "bare"`. To use a published module, add it as an app dependency and rebuild. The CLI also discovers local modules under `Modules/*` by default. A workspace module found both ways is linked once.

Generated apps include a `nitro-ui-native-code` agent skill for adding native capabilities and custom views. It routes agents to the [instructions shipped with the CLI](skills/nitro-ui-native-code/SKILL.md), including how to adapt a module scaffold into a renderer-native view.

```sh
bun run nitro-ui module Greeter
```

This creates a private workspace package in `Modules/Greeter` and installs it as an app dependency:

- `src/Greeter.nitro.ts` declares the JavaScript API and its platform implementations.
- `ios/HybridGreeter.swift` and `android/src/main/java/…/HybridGreeter.kt` implement it.
- `Package.swift` owns its native targets and dependencies.
- `nitro.json` configures Nitrogen. The scaffold includes iOS and Android implementations.

Use it from your app:

```ts
import { Greeter } from 'app-greeter'

const greeter = new Greeter()
const message = greeter.getMessage()
```

`bun install`, `bun run ios` and `bun run android` prepare the app. After changing specs or module configuration, run `bun run nitro-ui prepare` before building directly in Xcode or Android Studio. The CLI runs the pinned Nitrogen generator when inputs change, links the module's source directories, and generates startup registration. Swift and Kotlin edits compile directly from the module folder. Generated bindings stay in the module's ignored `nitrogen/generated/` directory.

For Android, optional `Modules/Greeter/android/build.gradle` dependencies are applied to the runtime library, where module Kotlin sources compile. A module that also ships a React Native library can put them in `android/nitro-ui.gradle` instead, which takes precedence and leaves its `build.gradle` to React Native. C++ implementations under `cpp/`, shared with iOS, and under `android/src/main/cpp/` are compiled into the generated module target. Headers go next to the shared sources in `cpp/`, and in `android/src/main/cpp/include/` for Android-only code. A module can also provide `android/nitro-ui.cmake` to add sources or link native dependencies to its declared `android.cxxLibName` target.

To run code when a `NitroActivity` is created, implement `com.margelo.nitroui.runtime.NitroActivityInitializer` on a Kotlin `object`. Set `nitroUI.android.activityInitializer` in the module's `package.json` to its fully qualified name, for example `com.margelo.nitro.storage.StorageModule`. The runtime calls `onCreate(activity: NitroActivity)` on the main thread for each Activity instance, before starting JavaScript or reattaching a retained session. Activity recreation can call the initializer again in the same process.

On iOS, the scaffolded `Package.swift` compiles `cpp/` with the generated C++ when the folder exists.

Swift module manifests are evaluated from `.nitro/native/app-<module-name>`. Their source paths are relative to the module root; SDK dependencies use sibling paths such as `../nitro-core`. Keep native sources and resources inside directories, as in the scaffold. Other local module dependencies can reference the sibling wrapper name. If you move a workspace dependency, update the app's workspace pattern and run `bun install`. To include local modules by path, set `modules` in `app.json`. Keep module Swift sources outside the app target's synchronized source folder to avoid compiling them twice.

```json
{
  "name": "MyApp",
  "entry": "src/index.tsx",
  "modules": ["ios/Modules/*"],
  "ios": {
    "project": "ios/MyApp.xcodeproj",
    "scheme": "MyApp",
    "target": "MyApp"
  }
}
```

All fields except `name` are optional. The defaults are `src/index.tsx`, `Modules/*`, `ios/NitroUI.xcodeproj` and scheme `NitroUI`. Set `ios.target` when the scheme builds multiple apps. Launching uses the native target's actual product path and bundle identifier.

## Upgrade

For an app upgrading from React Nitro, follow the [NitroUI migration guide](upgrades/2-nitro-ui.md).

```sh
bun add nitro-ui-cli@latest nitro-ui-renderer@latest
bun run nitro-ui upgrade
```

Update the CLI and renderer together. Postinstall refreshes the package graph and reports pending native migrations. It never replaces the native project. Committed `ios/nitro-ui.json` and `android/nitro-ui.json` files record each platform's adopted native revision; a package version change needs native edits only when that revision changes.

The starter includes project instructions and a `nitro-ui-upgrade` agent skill. Agents that read them check `nitro-ui upgrade --json` and follow versioned guides shipped with the installed SDK. This check happens when the agent works on the project, not as a background notification. Apply the native changes, validate the app, then run `bun run nitro-ui upgrade --complete --platform <ios|android>` and commit the updated revision record. You can follow the same guides manually.

Each native platform tracks revisions independently; an absent platform does not block upgrades.

Apps created before alpha.8 need the [permanent iOS project migration](upgrades/1-permanent-ios.md).

## HarmonyOS

`nitro-ui harmony prepare` creates the `harmony/` hvigor project when the app does not have one yet and records the resolved paths in `.nitro/harmony/project.json`. Keep the project in Git; preparation leaves its files alone.

```sh
bun run nitro-ui harmony prepare
bun run nitro-ui harmony bundle
bun run nitro-ui harmony build
bun run nitro-ui harmony build --device <hdc-serial>
bun run nitro-ui harmony install --device <hdc-serial>
bun run nitro-ui harmony run --device <hdc-serial>
bun run nitro-ui harmony log --device <hdc-serial>
```

`build` bundles the app for the `harmony` platform into `rawfile/nitro-ui-harmony.js` and `rawfile/nitro-assets/`, compiles the bundle into a Static Hermes C unit with the host `shermes`, builds `libnitroui.so` and packages `nitro-ui-ohos.har`, copies the HAR to `harmony/libs/`, runs `ohpm install`, and assembles the HAP with hvigor. It uses the `node`, `ohpm` and `hvigor` tools from DevEco Studio. Set `DEVECO_HOME` when DevEco Studio is not in `/Applications`; `DEVECO_SDK_HOME` defaults to `$DEVECO_HOME/Contents/sdk`. The CLI builds the Hermes host compilers and OpenHarmony engine under `packages/nitro-hermes/.build` when they are missing. `NITRO_UI_HARMONY_JOBS` defaults to `2`.

The runtime HAR contains the Static Hermes unit, `libnitroui.so`, `libhermes.so`, `libc++_shared.so`, the Yoga provider and the Nitrogen Harmony bindings; apps consume it through `ohpm` with `file:../libs/nitro-ui-ohos.har` rather than compiling native sources in the app project. `bundle` writes the JavaScript bundle and assets only; `bundleApp` (`nitro-ui bundle --platform harmony --output <file> [--harmony-assets-dir <directory>]`) also accepts the Harmony platform.

`install` and `run` use `hdc` on `PATH`, in `HDC`, or in `~/Library/OpenHarmony/Sdk/26.0.0/toolchains/hdc`. `run` installs the last signed HAP, clears hilog, starts the ability, and prints lines filtered by the `NITRO_UI_HARMONY` marker, the `NitroUI/Harmony` native tag or the bundle name. `build --device` does the build, install, start and log capture in one command.

The template's `build-profile.json5` has an empty `signingConfigs` array, so a fresh project builds an unsigned HAP. Signing material stays out of the repository: put it in the untracked `harmony/signing.local.json` (see `signing.local.example.json`), pointing at the machine's profile files under `~/.ohos/config/`. The CLI merges the signing configs into `build-profile.json5` only while hvigor runs and restores the file afterwards, including after failures.

A HarmonyOS signing profile is bound to one bundle name in its `.p7b`. If the local profile names another bundle name than `AppScope/app.json5` and `NITRO_UI_HARMONY_BUNDLE_NAME` is unset, the CLI builds and signs with the profile's bundle name for that build and restores `AppScope/app.json5` afterwards. Set `NITRO_UI_HARMONY_BUNDLE_NAME` to make the name explicit. Without signing material the HAP is unsigned and cannot be installed with `install`, `run` or `build --device`.

## Builds

```sh
bun run ios --build-only
bun run android --build-only --abi arm64-v8a
bun run android --device <adb-serial>
bun run android --build-only --release
bun run ios --device <simulator-UDID> --release
bun run typecheck
bun run nitro-ui prepare --clean
```

Debug builds bundle JavaScript source. In Release builds, Static Hermes compiles React, its reconciler, and the NitroUI renderer to native code. On Android, Gradle packages the native framework for each target ABI. Application components load from Hermes bytecode.

Xcode compiles native sources, and SwiftPM resolves SimdUTF. iOS app builds need no CMake, Ninja or framework FFI generation. Android uses the SDK's CMake and NDK to compile the packaged native sources, and the included Hermes host compilers. It does not rebuild host compilers from source. Local module bindings use the Nitrogen dependency included with the CLI.

`prepare --clean` regenerates module bindings and clears build output while preserving the native project and stable package links. Xcode builds generate a native asset catalog for image and font imports. For manual bundles, pass `--asset-catalog <directory>` for iOS, `--android-assets-dir <directory>` for Android or `--harmony-assets-dir <directory>` for HarmonyOS.

Debug builds load JavaScript from the dev server started by `bun run start`, with Fast Refresh. Import navigation from `nitro-ui-navigation`; the CLI exports build tools only.

Android variants default to `debug` and `release`. Set `android.project`, `android.module`, `android.debugVariant` or `android.releaseVariant` in `app.json` when customizing the native project, or pass `--variant <name>` for a build. The CLI reads APK paths and application IDs from Gradle build artifacts, including native application ID suffixes and product flavors. Release signing is configured in the app-owned Gradle project.

### Bundler plugins

List extra [Rolldown plugins](https://rolldown.rs/apis/plugin-api) under `bundler.plugins` in `app.json`. Each entry names a module, resolved from the app folder, with optional JSON options:

```json
{
  "bundler": {
    "plugins": ["./bundler/svg.ts", ["some-library/nitro-ui", { "verbose": true }]]
  }
}
```

[Bundler plugins](https://nitro-ui.com/docs/bundler-plugins) explains how to write a plugin and how a library ships a NitroUI build.

## Tests

```sh
bun add -d nitro-ui-harness
bun run nitro-ui test --platform ios
bun run nitro-ui test --platform android -t 'Storage'
```

`nitro-ui test` builds and installs the Debug app, then runs `*.harness.ts(x)` files inside it on a simulator or emulator. See [nitro-ui-harness](../nitro-ui-harness/README.md).
