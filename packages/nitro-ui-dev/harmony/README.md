# NitroUIDev for HarmonyOS

HarmonyOS (OpenHarmony) implementation of the `nitro-ui-dev` static HybridObjects.
The package exposes ArkUI overlays built from the shared runtime platform and the
renderer's native view nodes, registered as `dev.*` classes by
`NitroUIDevHarmonyAutolinking`.

## Sources

- `src/main/cpp/HybridDevBundles.hpp`, `HybridDevErrors.hpp`, `HybridDevLoadingView.hpp`,
  `HybridDevMenu.hpp`, `HybridDevToast.hpp` declare the concrete classes expected by
  Nitrogen's generated `HybridDev*SpecClass.cpp`.
- `src/main/cpp/HybridDevClasses.cpp` forwards the static methods to
  `HarmonyDevSupport.cpp`.
- `src/main/cpp/HarmonyDevSupport.{hpp,cpp}` owns the dev state, last-server persistence
  in `filesDirectory()/nitro-ui-dev-last-server.txt`, callback storage, and the ArkUI
  overlay tree. Overlays attach a single transparent ArkUI stack to the runtime's
  `NodeContent` and contain the launcher, loading cover, toast pill, dev menu, and
  error sheet.
- `src/main/cpp/HarmonyDevBundle.{hpp,cpp}` normalizes dev server URLs, derives the
  path-safe saved-bundle key, parses the dev server's HTTP 500 build error JSON, and
  stores saved `client.js`/`app.js` pairs under
  `filesDirectory()/nitro-ui-dev-bundles/<key>/<version>/` with a `current` pointer.
- `src/main/cpp/HarmonyDevServer.{hpp,cpp}` downloads `client.js` and
  `app.js?platform=harmony` over the shared networking HTTP client (`http::get` with
  its keep-alive pool, proxy and cookie handling), runs the dev session on the UI
  thread, and evaluates both scripts through `HarmonyRuntimeHost`.
- The runtime CMake target compiles the generated dev specs and these sources, and
  `NitroUIHarmonyNapi.cpp` registers the classes. `stopRuntime()` calls `shutdownDev()`,
  which invalidates in-flight dev loads (their detached worker threads discard the
  result) and clears the reload handler before tearing down the dispatcher and platform.

## Dev mode startup

`NitroUI.start({ devServerURL: 'http://localhost:8081', ... })` enters dev mode
instead of evaluating the Static Hermes unit or the rawfile bundle. In dev mode:

1. `startDevMode` validates the URL, installs the runtime reload handler, seeds the
   launcher's last-server row with the URL, and calls
   `DevBundles.showLauncher(onOpen, undefined)` so the launcher has no close button.
2. Selecting a server hides the launcher and shows the loading cover. A worker thread
   downloads `/client.js` (8 s timeout) and `/app.js?platform=harmony` (60 s timeout).
3. The downloaded pair is written to a new version directory under
   `filesDirectory()/nitro-ui-dev-bundles/<key>/`. `<key>` percent-encodes everything
   except letters and digits, so a URL cannot escape the directory. The pair is
   published as `<key>/current` only after `app.js` evaluates and the window is
   visible; an unpublishable pair or a failed evaluation removes the staged directory.
4. On the UI thread the runtime evaluates `client.js` first, then `app.js`, with
   source URLs `<server>/client.js` and `<server>/app.js` in the same Hermes runtime.
   A successful app evaluation recreates the ArkUI window and calls
   `markDevAppLoaded()`; the loading cover is hidden.
5. An HTTP 500 response from `app.js` evaluates `client.js` (so its HMR connection and
   Reload action are live) and passes the parsed `{title, message}` JSON to
   `DevErrors.showBuildError`. A malformed body falls back to title `Build Error` and
   the raw body as the message.
6. Other non-2xx responses and network errors with no saved bundle show the error
   sheet and the launcher again. If a download throws and a saved pair exists for the
   selected server, the saved pair is evaluated with `isSavedBundle()` set to true, so
   the dev client shows its cached-bundle state and toast.

`Application.reloadRuntime()` calls `HarmonyRuntimeHost::requestRuntimeReload()`. In dev
mode the handler schedules work on the UI thread and calls `DevBundles.showLauncher`,
which consumes `openAfterRestart(serverURL, false)` from the dev client and reloads
`client.js` and `app.js` in the same Hermes runtime (or shows the launcher when no
pending server was queued). Outside dev mode it logs that the standalone host does not
support reload.

## Implemented behaviour

- `DevBundles`: `getServerURL()` returns the selected or persisted server and throws
  `No Debug server is selected.` when none exists; `isSavedBundle()` reports whether the
  session opened a saved bundle; `hasAppBundle()` reports whether the runtime host has
  finished evaluating the app bundle (`markDevAppLoaded()` is called after the dev app
  evaluates, or after the bundled AOT script evaluates in non-dev mode), so selecting a
  server or loading the persisted server does not mark it loaded; `openAfterRestart()`
  queues a server that the next `showLauncher()` consumes and reports through `onOpen`;
  `showLauncher()` presents an ArkUI server list with the USB server
  (`http://localhost:8081`), the last saved or launch-seeded server, and an optional
  close button when `onClose` is provided; `hideLauncher()` dismisses the list without
  invoking `onClose`.
- `DevErrors`: `configure()` validates absolute `http(s)` URLs, `setOnReload()` stores
  the reload callback, `show()` aggregates matching reports by incrementing their repeat
  count and opens the sheet, `hide()` clears reports and closes the sheet,
  `showBuildError()` keeps a full-height sheet open, and `hideBuildError()` closes it or
  falls back to remaining reports. Once `client.js` has run, its `setOnReload` wiring is
  active in the error sheet.
- `DevLoadingView`: `showReload()` and `showRefresh()` show a dimmed loading cover with a
  centered label; `hide()` removes it. Dev mode shows the cover while a selected server
  downloads and evaluates.
- `DevMenu`: `setOnSwitchServer()` gates the menu and hides it when cleared,
  `setConnected()` updates the connection label, `toggle()` opens or closes the menu,
  and `hide()` closes it. Reload and Go home rows invoke the registered callbacks.
- `DevToast`: `show()` displays or updates a pink pill below the safe-area top inset and
  invokes `onPress` when tapped; `hide()` removes it.

## Known gaps

- Dev mode evaluates downloaded JavaScript in the same Hermes runtime instead of
  replacing it as iOS does. Module state, timers and registered native callbacks are
  not reset across reloads. The AOT bundle compiled into `libnitroui.so` is skipped in
  dev mode, not hot-replaced: a build using the Static Hermes unit still runs its AOT
  code only when `devServerURL` is absent.
- Overlays use the light palette only and do not listen for viewport or appearance
  changes.
- Error reports are not symbolicated through `/symbolicate`, stack frames/source cards
  are not rendered, and reports open the sheet immediately instead of using the compact
  notification badge. The sheet has no expand/collapse, paging, delete, copy, or editor
  jump controls.
- The launcher has no network discovery or saved-bundle list, and only offers the USB
  server and the last saved or launch-seeded server. The toast ignores the `symbol`
  argument and uses a solid pink pill without the native slide-in animation. The dev
  menu does not copy the server URL to the clipboard.

## Verifying on a device

Run the dev server on the development machine for the example app:

```sh
# Host terminal, from the repository root. Use a different port by exporting
# NITRO_DEV_SERVER_URL=http://localhost:<port> before starting.
bun run packages/nitro-ui-cli/src/cli.ts start --root apps/example --platform harmony
```

`hdc` in SDK 26 lists `rport remotenode localnode` (reserve remote traffic to local
host) in `hdc -h verbose`. The device side was verified on the ALN-AL80 device
(`23EGL24523000052`, API 26) on 2026-12-21 (`Forwardport result:OK`, rule listed as
`[Reverse]` by `hdc fport ls`). Forward the device's port 8081 to the host:

```sh
hdc rport tcp:8081 tcp:8081
hdc shell "aa start -a EntryAbility -b <bundle-name> --ps NitroUIDevServerURL http://localhost:8081"
```

Without port forwarding, start the dev server on a LAN address
(`NITRO_DEV_SERVER_URL=http://<host-ip>:8081`) and pass that URL as the
`NitroUIDevServerURL` launch parameter. The example `EntryAbility` stores the parameter
in `AppStorage` and `Index.ets` passes it to `NitroUI.start({ devServerURL })`.

Expected hilog lines (tag `NitroUI/Harmony` or the `NITRO_UI_HARMONY` marker):

- `NITRO_UI_HARMONY: dev server URL http://localhost:8081`
- `NitroUI: starting runtime ... devServerURL=http://localhost:8081`
- `dev: entering dev mode for http://localhost:8081`
- after tapping the server in the `Dev Servers` launcher: `dev: loading http://localhost:8081`,
  `dev: evaluating client.js for http://localhost:8081 (... bytes, cached=0)`,
  `dev: evaluating app.js for http://localhost:8081 (... bytes)`,
  `dev: app bundle loaded from http://localhost:8081 (cached=0)`

Verified on the device on 2026-12-21: the `Dev Servers` launcher appears before any
app UI, the `Reloading...` cover shows while downloading, the example app renders Home,
pressing `m` in the dev server terminal opens the `Development build` menu and `Reload`
re-evaluates `client.js` and `app.js` through `Application.reloadRuntime()` in the same
Hermes runtime (one `hermes runtime created` per process; the old window root is
unmounted), changing a source file patches it in place (`Update ready.`) with stable row
layout after the re-measure fix, stopping the dev server and reopening shows the
`Cached bundle · Offline` toast, and a syntax error shows the `Syntax Error` build error
sheet. The acceptance script and its 10-step PASS table are described in
`apps/example/harmony/README.md`; evidence is in the gitignored
`apps/example/.nitro/harmony/{dev-mode-check,dev-mode-manual,dev-mode-hmr-check}/`
directories. Limitations: overlay viewport/appearance updates and the items under Known
gaps above remain unimplemented.

`nitro.json` names the module `NitroUIDev` through `harmony.harmonyModuleName`.
