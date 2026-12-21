# NitroUI HarmonyOS example

Standalone OpenHarmony application that hosts the NitroUI Static Hermes runtime and ArkUI
renderer through a `ContentSlot` and `NodeContent`.

## Build and run on a device

Prerequisites:

- DevEco Studio 26.0.0 with the OpenHarmony SDK 26.0.0 toolchain. Set `DEVECO_HOME` when
  DevEco Studio is not in `/Applications`; `DEVECO_SDK_HOME` defaults to
  `$DEVECO_HOME/Contents/sdk`.
- Bun 1.4 or newer, CMake 3.21 or newer, and Ninja.
- The Hermes and third-party submodules (`git submodule update --init --recursive`).
  The CLI builds the host `shermes` compilers and the OpenHarmony `libhermes.so` under
  `packages/nitro-hermes/.build` when they are missing.
- `hdc` on `PATH`, in `$HDC`, or in `~/Library/OpenHarmony/Sdk/26.0.0/toolchains/hdc`.
- An unlocked device for `--device` (HarmonyOS rejects ability starts while the screen is
  locked with error 10106102).
- Optional local signing material in the untracked `harmony/signing.local.json`; see
  [Signing](#signing).
- A `node_modules` overlay from `Zcating/nitro` `feat/nitrogen-harmony` at `93bbc7e37`
  (PR #3); `config/nitro-fork.json` records the checkout and the exact file list. From
  the repository root run `bun install --frozen-lockfile --ignore-scripts`: the default
  postinstall runs the published `nitrogen`, which predates the Harmony target and
  removes the committed `packages/nitro-mmkv/nitrogen/generated/harmony` files (if that
  happened, restore them with `git checkout -- packages/nitro-mmkv/nitrogen/generated`
  or overlay the fork `nitrogen`). `nitro-ui harmony build` builds the host compilers
  and `libhermes.so` itself. Then copy the fork's `packages/nitro-core/native/cpp` over
  `node_modules/nitro-core/native/cpp`, and copy its JS version files
  (`js/src/version.ts`, `js/lib/{module,commonjs}/version.js{,.map}`,
  `js/lib/typescript/{module,commonjs}/version.d.ts{,.map}`) into
  `node_modules/nitro-core` so the JS version matches the fork's native
  `NITRO_VERSION` (`1.0.0-alpha.0`) and `NitroModules` does not log a version mismatch.
  The fork checkout only contains `js/src/version.ts` (`js/lib` is generated); copy the
  `js/lib` version files from a built fork checkout, or copy `js/src/version.ts` and
  replace the published version string in the `node_modules/nitro-core/js/lib` version
  files with the fork's value. The overlay is local and not committed; drop it once the
  fork is published and the catalog pins are bumped.

From `apps/example`, one command bundles the app, builds and packages the native runtime,
resolves ohpm dependencies, assembles and signs the HAP, installs it, starts `EntryAbility`,
and prints the matching hilog lines:

```sh
DEVECO_HOME=/path/to/DevEco-Studio.app \
  bun run nitro-ui harmony build --device <hdc-serial>
```

Omit `--device` to build the HAP only, or pass `--release` to assemble hvigor's release
build mode. Release mode only changes hvigor's `buildMode`: the JavaScript bundle is
always `production`, the runtime CMake build is always `Release`, and the Static Hermes
unit uses the shared production flags either way. Dev mode is not compiled out; a HAP
launched with the `NitroUIDevServerURL` parameter still skips the AOT unit and enters the
dev server path. Built-in actions:

```sh
cd apps/example
bun run nitro-ui harmony prepare
bun run nitro-ui harmony bundle
bun run nitro-ui harmony build
bun run nitro-ui harmony build --device <hdc-serial>
bun run nitro-ui harmony install --device <hdc-serial>
bun run nitro-ui harmony run --device <hdc-serial>
bun run nitro-ui harmony log --device <hdc-serial>
```

`apps/example/harmony/build.sh` delegates to `nitro-ui harmony build`, so it builds the same
unsigned or signed HAP without changing the project. Its environment overrides
(`NITRO_UI_HARMONY_BUNDLE_NAME`, `NITRO_UI_HARMONY_SIGNING_PROFILE`,
`NITRO_UI_HERMES_BUILD_DIR`, `NITRO_UI_RUNTIME_OUTPUT_DIR`, `NITRO_UI_HARMONY_JOBS`,
`DEVECO_HOME`, `DEVECO_SDK_HOME`) are honored by the CLI.

`NITRO_UI_HARMONY_JOBS` defaults to `2` because a full OpenHarmony Hermes build needs a lot
of memory.

## What the build does

1. `nitro-ui-bundler` bundles `src/index.tsx` for the `harmony` platform into
   `harmony/entry/src/main/resources/rawfile/nitro-ui-harmony.js` and writes bundled
   image and font assets to `rawfile/nitro-assets/`.
2. The host `shermes` compiles that bundle into a Static Hermes C unit
   (`framework.c`) with the production flags from `packages/nitro-hermes/src/shermes-flags.txt`
   (`-O -g0 -w -Xes6-block-scoping -Xasync-generators -emit-c
   -exported-unit=nitro_framework`).
3. `packages/nitro-ui-runtime/harmony/build-ohos.sh` cross compiles `libnitroui.so` for
   OpenHarmony arm64 with the Yoga layout provider and the Nitrogen Harmony bindings, then
   packages `libnitroui.so`, `libhermes.so`, `libc++_shared.so` and the ArkTS API into
   `nitro-ui-ohos.har`. The CLI copies that HAR to `harmony/libs/nitro-ui-ohos.har`.
4. `ohpm install` resolves `nitro-ui-ohos` from the `harmony/libs/` HAR in `oh-package.json5`.
   The example project carries no native sources; all native artifacts arrive through this
   ohpm dependency.
5. hvigor runs `assembleHap` with the DevEco Studio `node` and `hvigorw.js`. With local
   signing material the CLI temporarily merges the signing configuration into
   `harmony/build-profile.json5` and restores the committed file when hvigor exits.
6. With `--device`, `hdc` installs the signed HAP with `install -r`, clears hilog, starts
   `EntryAbility` with `aa start -a EntryAbility -b <bundle-name>`, and prints hilog lines
   matching the marker or bundle name.

Outputs are
`harmony/entry/build/default/outputs/default/entry-default-signed.hap` with signing material,
otherwise `entry-default-unsigned.hap`.

## JavaScript bundle loading

Standalone launches use the AOT bundle: `nitro-ui harmony build` bundles the app with the
nitro-ui bundler, compiles the bundle ahead of time into the Static Hermes unit linked
into `libnitroui.so`, and `NitroUI.start(...)` evaluates that unit inside the Hermes
runtime created by the Node-API module `nitroui`. Because the JavaScript is compiled into
the native library, a standalone JavaScript change needs a new build, signature and HAP
install.

Dev mode is a separate launch path. It is enabled by passing the `NitroUIDevServerURL`
launch parameter, which `EntryAbility.onCreate` stores in `AppStorage` and `Index.ets`
passes to `NitroUI.start({ devServerURL })`. The runtime skips the AOT unit, shows the
`Dev Servers` launcher, downloads `client.js` and `app.js?platform=harmony` from the dev
server (or uses the saved bundle when the server is unreachable), and evaluates them in
Hermes. The AOT unit remains compiled into the library but is not evaluated during that
launch, and HMR patches the downloaded JavaScript rather than the AOT unit. Without
`devServerURL` the standalone AOT launch is unchanged.

Start the dev server from the repository root for this app:

```sh
bun run packages/nitro-ui-cli/src/cli.ts start --root apps/example --platform harmony
```

Then forward the device's port to the host before starting the app. SDK 26 `hdc` lists
`rport` under its forward commands:

```sh
hdc rport tcp:8081 tcp:8081
hdc shell "aa start -a EntryAbility -b <bundle-name> --ps NitroUIDevServerURL http://localhost:8081"
```

The device side of `hdc rport` was verified on the ALN-AL80 device
(`23EGL24523000052`, API 26) on 2026-12-21: `hdc rport tcp:8081 tcp:8081` reports
`Forwardport result:OK` and `hdc fport ls` lists the rule as `[Reverse]`. If port
forwarding is unavailable, start the dev server on a LAN address with
`NITRO_DEV_SERVER_URL=http://<host-ip>:8081` and pass that URL as `NitroUIDevServerURL`;
the launcher then offers it as the last server. See
`packages/nitro-ui-dev/harmony/README.md` for the expected hilog lines and overlay
behaviour.

### One-command dev mode device check

`packages/nitro-ui-cli/harmony/scripts/dev-mode-device-check.sh` runs the full dev mode
chain on a connected device and writes an evidence directory. From the repository root:

```sh
DEVECO_HOME=/path/to/DevEco-Studio.app \
  packages/nitro-ui-cli/harmony/scripts/dev-mode-device-check.sh \
  --device <hdc-serial> --bundle <bundle-name>
```

The script fails with a one-line error and a non-zero exit code when the target device is
not listed by `hdc list targets` or `hdc -t <serial> shell` fails. Otherwise it optionally
builds (`NITRO_UI_HARMONY_BUNDLE_NAME=<bundle>`, `NITRO_UI_HARMONY_JOBS=2`) and installs
the signed HAP, runs `hdc rport tcp:<port> tcp:<port>` and records `hdc fport ls`, starts
`bun run packages/nitro-ui-cli/src/cli.ts start --root apps/example --platform harmony` in
the background, launches `EntryAbility` with `--ps NitroUIDevServerURL
http://localhost:<port>`, taps the launcher row for that server through `uitest dumpLayout`
and `uitest uiInput click` (`Last server`, or `This computer` when the port is 8081),
checks the first load hilog markers
(`dev: entering dev mode`, `dev: loading`, `dev: evaluating client.js`,
`dev: evaluating app.js`, `dev: app bundle loaded from ... (cached=0)`), captures a
`snapshot_display` screenshot and `uitest dumpLayout` JSON, stops the dev server,
relaunches the app with the same parameters, and checks the cached fallback markers
(`cached=1`).

Options: `--device <serial>`, `--bundle <name>`, `--port <port>`, `--root <dir>`,
`--evidence-dir <dir>`, `--hdc <path>`, `--deveco-home <path>` and `--skip-build` (skip
the build and install when the app is already installed). Defaults come from `HDC_TARGET`,
`NITRO_UI_HARMONY_BUNDLE_NAME`, `NITRO_UI_HARMONY_DEV_PORT` (or the port in
`NITRO_DEV_SERVER_URL`, then 8081), `HDC` and `DEVECO_HOME`. `NITRO_UI_DEVICE_TAP="x y"`
overrides the launcher tap point when `uitest dumpLayout` cannot locate the row. The
evidence directory defaults to `apps/example/.nitro/harmony/dev-mode-check` and is cleared
on each run; it holds the build and install logs, `rport.txt`, `fport-ls.txt`,
`dev-server.log`, launch output, filtered hilog captures, layout JSON, screenshots and
`summary.txt` with the PASS/FAIL table.

Verified on the ALN-AL80 device (`23EGL24523000052`, API 26) with the signed
`com.actions.utils` HAP on 2026-12-21: the script exits 0 with all 10 steps PASS; evidence
is in the gitignored `apps/example/.nitro/harmony/dev-mode-check/`. The script does not
automate HMR patches, the dev menu `Application.reloadRuntime()` reload or the build
error sheet; those were verified manually with evidence in
`apps/example/.nitro/harmony/dev-mode-manual/`, and HMR row layout was rechecked after the
re-measure fix with evidence in `apps/example/.nitro/harmony/dev-mode-hmr-check/`. Known
limits: reload reuses the same Hermes runtime (module state and native callbacks persist),
dev mode skips the AOT unit rather than hot-replacing it, overlays use the light palette
only, and the launcher has no server discovery or saved-bundle list. Symbolication in the
error sheet, the error badge, toast symbol/animation and clipboard copy are not
implemented. The host side of the dev server routes is checked by:

```sh
packages/nitro-ui-cli/harmony/scripts/dev-server-routes-check.sh
```

## Logs and marker

The app logs `NITRO_UI_HARMONY` marker lines from `EntryAbility`:

- `NITRO_UI_HARMONY: EntryAbility created`
- `NITRO_UI_HARMONY: content loaded`

The native runtime logs under the hilog tag `NitroUI/Harmony`. The CLI clears hilog before
starting the app and reads it back with `hdc -t <hdc-serial> shell hilog -x`, then filters
the lines by `NITRO_UI_HARMONY`, `NitroUI/Harmony`, `NitroUI:` or the bundle name.
`nitro-ui harmony run` and `nitro-ui harmony build --device` print those lines after
startup. To read the lines by hand after a manual launch:

```sh
hdc -t <hdc-serial> shell "hilog -x" | grep -E 'NITRO_UI_HARMONY|NitroUI'
```

## Signing

The repository commits no signing material and no local absolute paths.
`harmony/build-profile.json5` has an empty `signingConfigs` array, so a clean checkout
assembles an unsigned HAP.

To sign locally, create the untracked `harmony/signing.local.json` using the shape in
`signing.local.example.json`. Point it at the existing profiles under `~/.ohos/config/`
(`default_harmony_*.p12`, `.p7b`, `.cer`); the files are read in place and never modified
or copied into the repository. The CLI merges the signing configs into
`build-profile.json5` only while hvigor runs and restores the file afterwards, including
after failures. A leftover `build-profile.json5.bak` or `AppScope/app.json5.bak` from an
interrupted build is restored on the next run.

HarmonyOS binds a signing profile to exactly one bundle name. The profile's `.p7b` carries
`bundle-name`; on this machine the `default_harmony_*` profile is bound to a different
bundle name than the committed `com.margelo.nitroui.example` in `AppScope/app.json5`.
The CLI handles that conflict as follows:

- If `NITRO_UI_HARMONY_BUNDLE_NAME` is unset and the selected signing profile names another
  bundle name, the CLI builds and signs with the profile's bundle name for that build and
  restores `AppScope/app.json5` afterwards. It logs the profile bundle name and keeps the
  committed manifest at `com.margelo.nitroui.example`.
- Set `NITRO_UI_HARMONY_BUNDLE_NAME=<profile bundle name>` to make the choice explicit.
  Setting it to a name other than the profile's bundle name while signing material is
  present fails with the profile binding named, rather than producing a broken signed build.
- Without `signing.local.json`, no signing configs are merged and the HAP is unsigned; a
  signing profile bound to `com.margelo.nitroui.example` signs the manifest's own bundle name
  without any override.

Tradeoff: plain `nitro-ui harmony build --device` works on this machine, but the installed
HAP carries the local profile's bundle name, not the committed manifest name. The committed
manifest and version stay `com.margelo.nitroui.example`, `versionName` `0.3.0` and
`versionCode` `1000000` (the nitro-ui version).

## hvigor and ohpm notes

- Keep `harmony/build-profile.json5` plain JSON. The CLI parses and rewrites it temporarily
  for signing, so comments or trailing commas break that merge.
- Run `ohpm install` before hvigor; the CLI does this after copying the runtime HAR.
  `oh-package.json5` in `harmony/` and `harmony/entry/` both point at the local HAR.
- For signing to take effect, each product in `build-profile.json5` needs a `signingConfig`
  that names an entry in `app.signingConfigs`. The CLI sets both while local signing
  material is applied.
- `DEVECO_HOME` selects the DevEco Studio installation that supplies `node`, `ohpm` and
  `hvigorw.js`; `DEVECO_SDK_HOME` defaults to `$DEVECO_HOME/Contents/sdk`.
- The device must be unlocked before `aa start`; the CLI reports a failed start clearly.
  Use `hdc shell power-shell wakeup` before running if the screen is off.

See `docs/screenshots/harmony/` and `docs/harmony-coverage.md` for device screenshots and
the capability checklist.
