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
- The runtime CMake target compiles the generated dev specs and registers the classes in
  `NitroUIHarmonyNapi.cpp`. `stopRuntime()` calls `shutdownDev()` before tearing down
  the dispatcher and platform.

## Implemented behaviour

- `DevBundles`: `getServerURL()` returns the selected or persisted server and throws
  `No Debug server is selected.` when none exists; `isSavedBundle()` reports whether the
  session opened a saved bundle; `hasAppBundle()` reports whether the runtime host has
  finished evaluating the app bundle (`markDevAppLoaded()` is called by
  `NitroUI.start` after JavaScript evaluation), so selecting a server or loading the
  persisted server does not mark it loaded; `openAfterRestart()` queues a server that
  the next `showLauncher()` consumes and reports through `onOpen`; `showLauncher()`
  presents an ArkUI server list with the USB server (`http://localhost:8081`), the last
  saved server, and an optional close button when `onClose` is provided; `hideLauncher()`
  dismisses the list without invoking `onClose`.
- `DevErrors`: `configure()` validates absolute `http(s)` URLs, `setOnReload()` stores
  the reload callback, `show()` aggregates matching reports by incrementing their repeat
  count and opens the sheet, `hide()` clears reports and closes the sheet,
  `showBuildError()` keeps a full-height sheet open, and `hideBuildError()` closes it or
  falls back to remaining reports.
- `DevLoadingView`: `showReload()` and `showRefresh()` show a dimmed loading cover with a
  centered label; `hide()` removes it.
- `DevMenu`: `setOnSwitchServer()` gates the menu and hides it when cleared,
  `setConnected()` updates the connection label, `toggle()` opens or closes the menu,
  and `hide()` closes it. Reload and Go home rows invoke the registered callbacks.
- `DevToast`: `show()` displays or updates a pink pill below the safe-area top inset and
  invokes `onPress` when tapped; `hide()` removes it.

## Known gaps

- The standalone AOT host has no dev server connection, bundle download, saved-bundle
  store, hot reload, or `Application.reloadRuntime()` implementation. The launcher
  therefore lists only the USB server and last saved server, and `isSavedBundle()` is
  true only when `openAfterRestart()` queued `useSavedBundle=true`.
- Error reports are not symbolicated through `/symbolicate`, stack frames/source cards
  are not rendered, and reports open the sheet immediately instead of using the compact
  notification badge. The sheet has no expand/collapse, paging, delete, copy, or editor
  jump controls.
- The toast ignores the `symbol` argument and uses a solid pink pill without the native
  slide-in animation. The dev menu does not copy the server URL to the clipboard and the
  launcher has no network discovery or saved bundle list.
- Overlays attach to the runtime `NodeContent` after the app root, use light colors
  only, and do not listen for viewport or appearance changes.
- The five `dev.*` classes are registered on device; overlay rendering and static methods
  have not been verified because the example app does not use `nitro-ui-dev` and has no
  trigger path.

`nitro.json` names the module `NitroUIDev` through `harmony.harmonyModuleName`.
