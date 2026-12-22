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
  `NodeContent` and contain the launcher (USB server, last server, Recent saved bundles,
  hint), loading cover, toast pill, dev menu, error notification pill, and dynamic error
  sheet. It also runs `/symbolicate` and `/open-in-editor` requests on worker threads via
  `http::post`, copies text to the pasteboard, and drives the toast/feedback timers.
- `src/main/cpp/HarmonyDevBundle.{hpp,cpp}` normalizes dev server URLs, derives the
  path-safe saved-bundle key, parses the dev server's HTTP 500 build error JSON, parses
  `/symbolicate` responses (`DevSymbolication` with message, frames and optional source
  excerpt), stores saved `client.js`/`app.js` pairs under
  `filesDirectory()/nitro-ui-dev-bundles/<key>/<version>/` with a `current` pointer and a
  `url.txt` origin URL, and lists saved bundles (newest first) for the launcher.
- `src/main/cpp/HarmonyDevServer.{hpp,cpp}` downloads `client.js` and
  `app.js?platform=harmony` over the shared networking HTTP client (`http::get` with
  its keep-alive pool, proxy and cookie handling), runs the dev session on the UI
  thread, and evaluates both scripts through `HarmonyRuntimeHost`. Load, evaluation and
  window-creation failures open the modal error sheet; ordinary console reports only add
  to the pill.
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
   published as `<key>/current` with a `url.txt` holding the server URL only after
   `app.js` evaluates and the window is visible; an unpublishable pair or a failed
   evaluation removes the staged directory.
4. On the UI thread the runtime evaluates `client.js` first, then `app.js`, with
   source URLs `<server>/client.js` and `<server>/app.js` in the same Hermes runtime.
   A successful app evaluation recreates the ArkUI window and calls
   `markDevAppLoaded()`; the loading cover is hidden.
5. An HTTP 500 response from `app.js` evaluates `client.js` (so its HMR connection and
   Reload action are live) and passes the parsed `{title, message}` JSON to
   `DevErrors.showBuildError`: the build error is stored, symbolication starts, and the
   sheet opens after 300 ms or as soon as symbolication returns. A malformed body falls
   back to title `Build Error` and the raw body as the message.
6. Other non-2xx responses and network errors with no saved bundle show the modal error
   sheet and the launcher again. If a download fails and a saved pair exists for the
   selected server, the saved pair is evaluated with `isSavedBundle()` set to true, so
   the dev client shows its cached-bundle state and `Cached bundle · Offline` toast.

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
  (`http://localhost:8081`), the last saved or launch-seeded server, and up to 12 Recent
  saved bundles (server URL with `size · MM-DD HH:MM` metadata), plus a hint noting that
  network discovery is unavailable on HarmonyOS; an optional close button is shown when
  `onClose` is provided; `hideLauncher()` dismisses the list without invoking `onClose`.
- `DevErrors`: `configure()` validates absolute `http(s)` URLs, `setOnReload()` stores
  the reload callback, `show()` aggregates matching reports by incrementing their repeat
  count, updates the floating error notification pill, and requests `/symbolicate` in
  the background (5 s timeout); the original message stays when symbolication fails.
  The pill is a 36-point light-gray capsule with an 18-point corner radius and a 1-point
  border containing an error dot and count and a warning dot and count (`● 1 error
  ● 3 warnings`). It is centered horizontally above the bottom tab bar: bottom inset +
  56-point navigation tab bar + 12-point margin, so it does not sit over the tab bar or
  block the middle tab. While the overlay root is transparent so touches outside the
  capsule reach the app, the pill uses `ARKUI_HIT_TEST_MODE_BLOCK_HIERARCHY` to stop a
  tap on the capsule from also activating the app element beneath it. Tapping the pill
  opens the sheet, which renders a scrollable stack of message, source card (file name,
  `Line N ↗`, numbered lines with the error line highlighted; long lines wrap with word
  break all instead of being clipped, no per-token colouring), and Call Stack (user
  frames first, framework frames collapsed under `▸ Framework frames (N)`). Frame names
  and `file:line:column` locations are fitted at build time with a middle ellipsis when
  they exceed the row width; the location tail (file name and `:line:column`, e.g.
  `…/react-reconciler.development.js:19289:20`) is kept. The scroll content reserves the
  64-point fixed footer height and the viewport ends 8 points above the footer, so the
  last frame row scrolls clear above the `Reload`, `Copy error` and `Hide` buttons;
  `Copy error` writes the sheet's displayed message to the clipboard and shows
  `Copied!` or `Copy failed` for 1.5 s. Source and frame rows carrying an editor
  location request `POST <server>/open-in-editor` with `{"location": ...}`. `hide()`
  clears reports and closes the sheet; `showBuildError()` keeps a full-height sheet
  open with `Reload` and `Copy error`; `hideBuildError()` closes it or falls back to
  remaining reports. Once `client.js` has run, its `setOnReload` wiring is active in the
  error sheet.
- `DevLoadingView`: `showReload()` and `showRefresh()` show a dimmed loading cover with a
  centered `Reloading...` / `Updating...` label; `hide()` removes it. Dev mode shows the
  cover while a selected server downloads and evaluates.
- `DevMenu`: `setOnSwitchServer()` gates the menu and hides it when cleared,
  `setConnected()` updates the `Connected` / `Bundler disconnected` label, `toggle()`
  opens or closes the menu, and `hide()` closes it. `Reload`, `Go home` and
  `Copy server URL` rows invoke the registered callbacks; copying writes the server URL
  to the pasteboard and flips the button to `Copied!` or `Copy failed` for 1.5 s.
- `DevToast`: `show()` displays or updates a pink capsule below the safe-area top inset
  that slides in from above (`animateSpring(0.5, 0.75)`), draws an icon glyph from the
  `symbol` argument (`wifi` → `◉`, `wifi.slash` → `⊘`; other symbols show no icon, since
  the runtime has no SF Symbol/Material icon renderer), and invokes `onPress` when
  tapped; `hide()` slides it out (`animate(0.25, EASEIN)`) and clears the state after
  260 ms. Like the error pill, the capsule blocks the hit test under it with
  `ARKUI_HIT_TEST_MODE_BLOCK_HIERARCHY` while the rest of the overlay root stays
  transparent. The animator object is retained while it runs; dropping it would cancel
  the renderer's frame callbacks.

## Known gaps

- Dev mode evaluates downloaded JavaScript in the same Hermes runtime instead of
  replacing it as iOS does. Module state, timers and registered native callbacks are
  not reset across reloads. The AOT bundle compiled into `libnitroui.so` is skipped in
  dev mode, not hot-replaced: a build using the Static Hermes unit still runs its AOT
  code only when `devServerURL` is absent.
- Overlays use the light palette only and do not listen for viewport or appearance
  changes.
- Network discovery (mDNS `_nitroui._tcp`) is not implemented: the `@ohos.net.mdns` API is
  ArkTS-only and the runtime's NDK/NAPI surface exposes no mDNS entry, so the launcher
  only lists the USB server, the last server and saved bundles. Adding discovery would
  need an ArkTS host integration that runs `mdns.createDiscoveryService` and forwards
  results to native through a Nitro callback; the launcher hint states that discovery is
  unavailable.
- The error sheet shows one report at a time (the most recent; the badge shows its repeat
  count) with no paging, swipe or delete; source cards have no per-token syntax colouring.
- `open-in-editor` is requested from source/frame rows, but the device pass did not
  launch a host editor; the `/open-in-editor` route is part of the dev server.
- `readClipboardText()` exists on the platform layer (`OH_Pasteboard`/UDMF), but reading
  needs `ohos.permission.READ_PASTEBOARD` (not requested) and is not exposed to JS; only
  writing (error text, server URL) is used.
- Frame callbacks and timers advance through an idle-frame callback
  (`OH_ArkUI_PostIdleCallback`) that requests a frame when ArkUI is idle. While any timer
  or animation is pending this keeps requesting frames, which is what makes the dev
  reconnect timer and `Copied!` feedback advance with a static screen.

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
- `dev: symbolicated error report <id>` after `/symbolicate` applies on the UI thread
- `clipboard: wrote <n> bytes (status=0, hasPlainText=1)` and
  `dev: copy error copied to clipboard (<n> bytes)` /
  `dev: copy server URL copied to clipboard`

Verified on the device on 2026-12-21:

- The acceptance script passes 10/10 (`--port 8082`, bundle `com.actions.utils`); its
  evidence lives in `apps/example/.nitro/harmony/dev-mode-check/`, with
  `layout-app-second.json` containing `'⊘'` and `'Cached bundle · Offline'`.
- Launcher: `Dev Servers` renders before the app window with `This computer`, `Last
  server`, `Recent` saved bundles (`1.6 MB · 12-21 18:16`) and the three-line hint stating
  that network discovery is unavailable; tapping a row starts the download.
- After the example loads (console error/warning probes or the nitro-core version
  warnings), the error pill is a separate rounded capsule with background `#FFF2F2F7`
  and a border, laid out at `[329,2382][931,2499]` with `● 1 error` `[423,2382][566,2499]`
  and `● 3 warnings` `[654,2382][885,2499]`; the tab bar occupies `[0,2538][1260,2720]`
  and stays uncovered. Tapping the middle tab at `(630, 2615)` while the pill is visible
  switches to the Typography tab and leaves the pill in place (`layout-pill-tab-tap.json`);
  tapping the pill opens the sheet without activating the app row behind it. hilog logs
  `dev: symbolicated error report <id>`. The sheet shows the title, message, source card
  (`App.tsx`, `Line 196  ↗`, lines 194-197 with 196 highlighted; `NitroModules.js` Line 10
  for the version warning), `Call Stack` with `_temp` / `src/App.tsx:196:13`, and
  `▸ Framework frames (16)` which expands to the 16 framework rows. Long source lines
  wrap: line 195 (`  console.error("Item 129 symbolicate test error")`, earlier clipped at
  the right edge) occupies two lines (`[280,774][1131,885]`, vs 78 px single-line rows).
  Expanded frame locations are fitted to the row: long paths render as
  `…/react-reconciler.development.js:14551:11` (`[137,852][1124,901]`) while keeping
  `file:line:column`; shorter ones stay whole (for example
  `react-reconciler/cjs/react-reconciler.development.js:2663:13` at the top of the
  expanded list). Scrolled to the bottom, the last row
  `performWorkUntilDeadline` sits at `[98,2045][1163,2201]` (`scheduler.development.js:45:48`),
  clear of the `Reload` / `Copy error` / `Hide` bar at `[91,2460][433,2603]`.
  `Copy error` flips to `Copied!` and reverts after 1.5 s; `Hide` closes the sheet.
- Toast: stopping the dev server while connected shows `⊘ Bundler disconnected`
  (layout `'⊘' [358,149][410,266]`, `'Bundler disconnected' [429,149][896,266]`); with
  the server unreachable, relaunching shows `⊘ Cached bundle · Offline` (`'⊘'
  [337,149][389,266]`, `'Cached bundle · Offline' [408,149][918,266]`, screenshots
  `screenshot-toast.jpeg`). Tapping the toast opens the launcher; starting the server
  again reconnects from the idle timer and reloads (`dev: reloading the app bundle`).
- Dev menu: `m` in the dev server terminal opens `Development build` with the server
  URL, `Connected`, `Reload`, `Go home` and `Copy server URL`; copying logs
  `clipboard: wrote 21 bytes (status=0, hasPlainText=1)`, shows `Copied!` and reverts.
- Build error: a syntax error in `apps/example/src/App.tsx` sends HTTP 500 JSON; the
  sheet shows `Syntax Error`, the RollDown message, `Call Stack`, `▸ Framework frames
  (4)`, `Reload` and `Copy error` (no `Hide`); reverting the file closes the sheet when
  the rebuild applies. Evidence is in `apps/example/.nitro/harmony/item129/`
  (`layout-*.json`, `screenshot-*.jpeg`) and `dev-mode-check/`.
- Reload keeps one `hermes runtime created` per process; the old window root is
  unmounted; stopping the server with a saved bundle logs `using the saved bundle` and
  `cached=1` and the symbolicate failure keeps the raw message.

Limitations that remain: overlay viewport/appearance updates, the items under Known
gaps above, and reading the clipboard from native code.

`nitro.json` names the module `NitroUIDev` through `harmony.harmonyModuleName`.
