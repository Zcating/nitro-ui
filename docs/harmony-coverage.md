# HarmonyOS renderer coverage

This document tracks the ArkUI backend for `Zcating/nitro-ui#3` against the iOS and Android
implementations. Screenshots captured on a real device are in
[`docs/screenshots/harmony/`](screenshots/harmony/README.md).

## Device and build baseline

- Device: Huawei ALN-AL80 (serial `23EGL24523000052`), HarmonyOS API 26, arm64.
- Display: 1260 x 2720 px, density 3.25, viewport 387.7 x 836.9 vp, top safe-area inset
  37.8 vp (full-screen window with avoid areas passed from ArkTS).
- HAP: `bun run nitro-ui harmony build --device <serial>` from `apps/example` (the same
  build steps are wrapped by `apps/example/harmony/build.sh`). It bundles the example for
  the `harmony` platform into `rawfile/nitro-ui-harmony.js` and `rawfile/nitro-assets/`,
  compiles the bundle with `shermes` using the shared production flags in
  `packages/nitro-hermes/src/shermes-flags.txt` (`-O -g0 -Xes6-block-scoping
  -Xasync-generators -emit-c -exported-unit=nitro_framework`), builds `libnitroui.so` with
  the OpenHarmony NDK and the Yoga C++ layout provider, packages `nitro-ui-ohos.har`,
  copies the HAR to `harmony/libs/`, resolves ohpm dependencies, and assembles and signs
  the HAP. The installed HAP used the local signing profile (`harmony/signing.local.json`,
  read from `~/.ohos/config`) with the profile's bundle name; neither the profile nor that
  bundle name is committed, and the CLI restores `AppScope/app.json5` and
  `build-profile.json5` after the build. The app logs the `NITRO_UI_HARMONY` marker and
  the CLI prints filtered hilog lines after install and start.
- Runtime: single `libnitroui.so` with an embedded Static Hermes AOT unit, `libhermes.so`,
  `libc++_shared.so`, and the Node-API module `nitroui`. `nitro-ui-ohos/har/index.ets`
  exposes `NitroUI.start` and `NitroUI.stop` and re-exports the raw Node-API module
  `nitroui`; all HybridObject bindings come from Nitrogen's `harmony` target.

## Implementation map

| Area | Location |
| --- | --- |
| Bundler Harmony assets option | `packages/bundler/src/{bundle,buildOptions,nativeAssets,writeAssets}.ts` |
| Nitrogen Harmony generation | `packages/nitro-ui-*/nitrogen/generated/harmony/`, `packages/nitro-ui-*/nitrogen/generated/hybrid-classes.json` |
| Nitrogen JSI bindings and converters | `packages/nitro-ui-*/nitrogen/generated/harmony/c++/Hybrid*SpecClass.cpp`, `<Module>HarmonyAutolinking.{hpp,cpp}`, `<Module>Types.hpp`; class registration in `packages/nitro-ui-runtime/harmony/src/main/cpp/NitroUIHarmonyNapi.cpp` |
| Concrete spec forwarding headers | `packages/nitro-ui-*/harmony/src/main/cpp/Hybrid*.hpp` (include the grouped `Harmony*Classes.hpp`) |
| Node-API host, Hermes, platform loop | `packages/nitro-ui-runtime/harmony/src/main/cpp/` (`HarmonyRuntimeHost.{hpp,cpp}` owns the runtime and exposes script evaluation and the reload hook) |
| Yoga and layout bridge | `packages/nitro-ui-runtime/harmony/CMakeLists.txt` (builds `packages/nitro-ui-layout-yoga` and `nitroLayout.c`), `packages/nitro-ui-renderer/harmony/src/main/cpp/HarmonyRenderer.cpp` |
| ArkUI view, text, scroll, masked view | `packages/nitro-ui-renderer/harmony/src/main/cpp/HarmonyRenderer.cpp` |
| Images, list, text input, gestures | `packages/nitro-ui-renderer/harmony/src/main/cpp/HarmonyRendererExtra.cpp` |
| Window, view controller, animator, appearance, fonts, keyboard | `packages/nitro-ui-renderer/harmony/src/main/cpp/HarmonyRendererRuntime.cpp` |
| Stack, tabs, split, header/tab/modal chrome | `packages/nitro-ui-navigation/harmony/src/main/cpp/HarmonyNavigationClasses.{hpp,cpp}`, `HarmonyNavigationChrome.hpp` |
| Core objects | `packages/nitro-ui-core/harmony/src/main/cpp/HarmonyCoreClasses.{hpp,cpp}` |
| Glass fallback | `packages/nitro-ui-glass/harmony/src/main/cpp/HarmonyGlassClasses.{hpp,cpp}` |
| MMKV storage | `packages/nitro-mmkv/harmony/src/main/cpp/`, shared `packages/nitro-mmkv/cpp/HybridMMKV.cpp`, `packages/nitro-mmkv/third-party/mmkv` |
| Networking fetch and WebSocket | `packages/nitro-networking/harmony/src/main/cpp/`, shared `packages/nitro-networking/third-party/nitro-fetch/`, `third-party/mbedtls` and `third-party/libwebsockets` |
| Dev overlays and dev mode | `packages/nitro-ui-dev/harmony/src/main/cpp/` (`HarmonyDevSupport`, `HarmonyDevServer`, `HarmonyDevBundle`), `packages/bundler/src/{dev,terminal}.ts`, `packages/nitro-ui-cli/src/start.ts` |
| Runtime packaging | `packages/nitro-ui-runtime/harmony/{build-ohos.sh,package-har.sh,har/}`, `packages/nitro-ui-runtime/harmony/CMakeLists.txt` |
| Example HAP, signing and CLI build | `packages/nitro-ui-cli/src/harmony.ts`, `packages/nitro-ui-cli/src/bundleApp.ts`, `packages/bundler/src/release.ts`, `apps/example/harmony/` |
| Fork distribution and version alignment | `package.json` `workspaces.catalog` (Zcating/nitro `harmony-v1.0.0-alpha.1` release tarballs), `packages/nitro-ui-cli/src/harmonyTypesGuard.ts`, `packages/nitro-hermes/src/shermes-flags.txt` |

## Capability checklist

Status meaning: **Supported** is implemented and verified on device, **Partial** is implemented
with a documented missing behaviour, **Gap** is not implemented, **Unsupported** is an
intentional platform difference.

### Build, runtime, and integration

| Capability | iOS / Android | HarmonyOS status | Implementation or gap reason |
| --- | --- | --- | --- |
| Static Hermes AOT startup | iOS/Android compile a framework unit | Supported | `shermes` emits `framework.c`; `NitroUIHarmonyNapi.cpp` links and evaluates it. Production compiler flags live in `packages/nitro-hermes/src/shermes-flags.txt`, shared by `nitro-hermes/flags` (release bundler) and `packages/nitro-hermes/harmony/build-ohos.sh`: `-O -g0 -Xes6-block-scoping -Xasync-generators`. The last two must match the Hermes runtime switches; without them the bundle threw `TypeError: '19.3.0' is not a function` at startup. |
| Node-API host and ArkUI `NodeContent` attachment | Nitrogen JSI bindings | Supported | `NitroUI.start(options)` obtains the ArkUI node content and `ResourceManager`, creates the Hermes runtime, and attaches the root node through `ContentSlot`. |
| HybridObject bindings | Nitrogen generates JSI bindings | Supported | Nitrogen's `harmony` target emits nitro-core JSI specs deriving from `margelo::nitro::HybridObject`, `Hybrid<Name>SpecClass.cpp` `HybridClass` metadata, `<Module>Types.hpp` `JSIConverter` specializations, and `<Module>HarmonyAutolinking.cpp`. The runtime calls `registerHarmonyClasses()` after installing nitro-core in the Hermes runtime for core, renderer, navigation, glass, storage, networking and dev; generated Node-API glue and ArkTS wrappers stay available for ArkTS hosts. Verified on device: the app launches and renders, and `NitroModules.getAllHybridClassNames()` lists `core.Logger`, `core.Platform`, `networking.*`, `storage.MMKV` and the five `dev.*` classes. |
| Yoga layout provider | Yoga in C++/Swift/Kotlin | Supported | `nitro-ui-layout-yoga` is built for OHOS arm64 in `CMakeLists.txt`; all example layouts use it. |
| Layout updates and view frames | Native layout pass | Supported | Frames are applied to ArkUI nodes with `NODE_POSITION` and width/height; zero-position views reset position so Scroll children can move. |
| Text measurement | Native text measurement | Supported | `measureNode` with `OH_ArkUI_LayoutConstraint` and a font-metric fallback. |
| Bundle assets | Asset catalog / Android assets | Supported | `harmonyAssetsDirectory` writes images, vectors, and fonts into `rawfile/nitro-assets/`, loaded through the ArkTS `ResourceManager`. |
| Hot reload / dev server | Dev server | Partial | Dev mode is entered through `NitroUIOptions.devServerURL` (the example reads the `NitroUIDevServerURL` launch parameter). It shows the dev launcher, downloads `client.js` (8 s) and `app.js?platform=harmony` (60 s) through the shared HTTP client, stages and publishes saved bundles under `filesDirectory()/nitro-ui-dev-bundles/<key>/`, evaluates `client.js` then `app.js` in the Hermes runtime with server-based source URLs, falls back to the saved pair when the server is unreachable, and passes HTTP 500 `{title, message}` bodies to the build error sheet. `Application.reloadRuntime()` invokes the dev reload handler, which consumes `DevBundles.openAfterRestart()` from the dev client and re-evaluates the downloaded pair in the same runtime (otherwise it shows the launcher). Verified on device on 2026-12-21: `hdc rport tcp:8081 tcp:8081` forwards to the host (`hdc fport ls` lists the reverse rule), the `Dev Servers` launcher renders before the app window, selecting the server logs `dev: loading`, `dev: evaluating client.js ... (cached=0)`, `dev: evaluating app.js ...` and `dev: app bundle loaded ... (cached=0)` and renders Home, stopping the server and relaunching logs the unreachable error, `using the saved bundle`, `cached=1` and shows the `Cached bundle · Offline` toast, an edited Home text patched in place on HMR (`Update ready.`), the dev server terminal's `m` opens the `Development build` menu and its `Reload` re-evaluates the pair through `Application.reloadRuntime()` in the same process (one `hermes runtime created`), and a syntax error shows the error sheet with the dev server's `{title, message}`. Overlays stay above the app root and full-screen overlays block touches. A follow-up pass added native `POST /symbolicate` (5 s timeout on a worker thread, applied on the UI thread) for error reports and build errors, `/open-in-editor` requests from source/frame rows, saved-bundle `url.txt` metadata for the launcher's Recent list, and `OH_Pasteboard` clipboard writes for the error text and server URL. Gaps: same Hermes runtime on reload (module state and native callbacks persist, and the AOT unit is skipped rather than hot-replaced), no mDNS network discovery on HarmonyOS (the ArkTS `@ohos.net.mdns` API has no NDK/NAPI entry exposed to this runtime, so the launcher offers only the USB server, the last server and saved bundles), light palette and no viewport/appearance updates. Without `devServerURL`, standalone AOT builds are unchanged and still require rebuild and reinstall. |

### Renderer components and styles

| Capability | iOS / Android | HarmonyOS status | Implementation or gap reason |
| --- | --- | --- | --- |
| View / container hierarchy | `UIView` / `ViewGroup` | Supported | `ARKUI_NODE_STACK` tree with add/remove/insert ordering, clipping, opacity, transforms, hit testing through ArkUI nodes. |
| Layout props (flex, padding, margin, gap, alignment, absolute) | Yoga | Supported | Yoga computes frames; verified on every example screen. |
| Colors and backgrounds | CSS colors, hex, gradients | Supported | 0xRRGGBBAA and CSS color parsing; solid, linear gradients, transparent fills. |
| Borders, corner radius, selected corners | Native layer styles | Supported | `NODE_BORDER_WIDTH`, `NODE_BORDER_COLOR`, radii, masked corners. |
| Shadows and inset shadows | Box shadow / elevation | Partial | `boxShadow` maps the first non-inset shadow to `NODE_CUSTOM_SHADOW` (blur radius, offset, color, fill) and `dropShadow` maps the first filter shadow with blur radius from `standardDeviation` (2 sigma) plus offset/color. Verified on device: the rounded card shows a soft neutral down shadow and the house icon shows a purple down-right shadow, and Hide shadows removes them. Inset shadows, spread radius, and additional shadow layers are not rendered (the example's inset blue border is absent). |
| Opacity, translation, scale, rotation | Native transforms | Supported | `NODE_OPACITY`, `NODE_TRANSLATE`, `NODE_SCALE`, `NODE_ROTATE`; animated through `HybridAnimator`. |
| Label / text | `UILabel` / `TextView` | Supported | Font size, weight, color, alignment, line height, `numberOfLines`, ellipsize modes, measure and layout. |
| ScrollView / ScrollViewContent | `UIScrollView` / `NestedScrollView` | Supported | `ARKUI_NODE_SCROLL`, vertical axis, indicator toggle, content start/end offsets from safe-area insets, child size tracking. Verified by dragging Home, Images, Typography, TextInput, and Split content. |
| MaskedView | Alpha mask view | Partial | Supports a solid rounded-rectangle shape mask: the mask child subtree is hidden and its first solid-colour rounded rectangle becomes a positioned round-rect clip on the outer stack through `OH_ArkUI_RenderNodeUtils` clip options and `NODE_CLIP_SHAPE`, with the clip and shape options kept on the view until replaced or destroyed. Verified on device: the 160 vp circle in the 240x180 slot is centred at x 194..714 px, y 631..1150 px with no photo pixels outside the circle. Arbitrary view/multi-shape alpha masks and text masks cannot be expressed by ArkUI shape clips and fall back to clipping at the view bounds without a mask (the text-mask row renders both colored halves unclipped). |
| Image loading (SVG, PNG, JPG/JPEG) | Native image loaders | Supported | Resource bytes are copied to the app files directory and displayed with `NODE_IMAGE`; dimensions parsed for PNG/JPEG/SVG. Screenshots show all bundled formats. |
| Image resize modes and tint | `contain`, `cover`, `stretch`, `center`; template tint | Supported | `NODE_IMAGE_OBJECT_FIT` mapping and `NODE_IMAGE_RENDERING_MODE` / fill color tint. Verified on the Images screen. |
| Image transforms and raw pixels | CoreImage / Bitmap | Supported | Pure C implementation over `OH_ImageSourceNative`, `OH_ImagePackerNative` and `OH_PixelmapNative` (linking `image_source`, `image_packer`, `pixelmap`). `HybridImage` decodes lazily to RGBA8888; `toRawPixelData`, `toEncodedImageData`, `toBase64Async`, `resize`, `rotate`, `crop`, `mirrorHorizontally`, `renderInto`, `createBlankImage`, `loadFromRawPixelData`, `saveToFileAsync` and `saveToTemporaryFileAsync` pass the device probe (an 8x4 image round-trips, transformed copies re-encode PNG so `imageSourcePath` reflects the edits, and invalid quality/garbage decode throw the expected errors). The probes were temporary and removed. |
| ImageLoader and cached images | Native loaders | Supported | Callback loaders and discriminators work for bundled resources. Remote loading through `fetch` is verified on device with a reachable HTTPS PNG (HTTP 200, 15444 bytes rendered in the Remote PNG card); the example's `raw.githubusercontent.com` URL was unreachable on the test network. |
| List virtualization and snapshots | `UICollectionView` / `RecyclerView` | Supported | Scroll-node list with snapshot application, cell binding, measured row heights, content padding, inserted/updated/moved/removed rows, context refreshes. Verified with the Native List screen. |
| List row color, expansion, count and mutations | Snapshot/update APIs | Supported | Toggling row color and expansion re-renders rows; switching 1000/100 rows, insert/update/move/remove/reset all changed the rendered rows. |
| List horizontal mode and estimated width | Layout axis support | Supported | Horizontal axis toggle renders automatic item widths; screenshot `20-list-horizontal.jpeg`. |
| List scroll indicators | Native scroll indicators | Supported | `showsVerticalScrollIndicator` / `showsHorizontalScrollIndicator` set `NODE_SCROLL_BAR_DISPLAY_MODE` to `ARKUI_SCROLL_BAR_DISPLAY_MODE_AUTO` or `OFF` on the inner scroll node. Verified on device: with indicators on, swiping shows the right-edge scrollbar at x 1234..1246 px; after Hide indicators the scrollbar is absent while rows still scroll. |
| List anchor item | `scrollToItem`/anchor alignment | Partial | `setAnchorItemId` repositions the scroll node with an instant `NODE_SCROLL_OFFSET` (duration 0) in up to four refinement passes, using measured heights for bound rows and the average measured height for unbound rows. The visible viewport is derived from `OH_ArkUI_NodeUtils_GetLayoutSize` / `GetLayoutPositionInWindow` intersected with window and ancestor bounds because the layout frame can overflow parent clipping. Scroll events take absolute offsets from the `NODE_SCROLL_OFFSET` getter since the event payload is a per-frame delta here. Verified: Center row 50 jumps to rows 47-52 and row 50 sits at 48.9% of the visible list viewport (14.5 px above the midpoint) on the 1000-row variable-height example; fixed-height rows align exactly, while mixed unmeasured heights are approximate. |
| List pull to refresh | Refresh control | Supported | The list wraps its scroll node in an `ARKUI_NODE_REFRESH` root; `NODE_REFRESH_PULL_TO_REFRESH`, `NODE_REFRESH_OFFSET`, `NODE_REFRESH_MAX_PULL_DOWN_DISTANCE`, `NODE_REFRESH_REFRESHING` and `NODE_REFRESH_ON_REFRESH` drive native vertical pull-to-refresh. Verified on device: dragging down at the top fired the refresh callback, re-applied the 1000-row snapshot with rows intact and showed the loading indicator. The example's custom refresh tint is accepted but not applied; horizontal lists disable refresh. |
| Text input single-line and multiline | `UITextField`/`UITextView`, Android edit text | Supported | Native `TextInput` and `TextArea`, placeholder, default value, focus, blur, `setText`, `onBeforeTextChange`, `onTextChanged`. Verified uppercase transform, locked/rejected edits, and multiline rendering. |
| Text selection APIs | Selection range, marked text | Partial | `onSelectionChanged` forwards native selection-change events (collapsed and non-collapsed ranges); `getSelectedTextRange` reads `NODE_TEXT_INPUT_TEXT_SELECTION` / `NODE_TEXT_AREA_TEXT_SELECTION` with bounds clamping (the example exercises the event path, not a direct getter assertion). Text selection menu, handles and highlight render natively. Verified on device: select-all on the multiline field moved the highlight over both lines and reported selection range 0-22; hiding the keyboard/collapsing returned to caret 22-22. Marked/composing text remains `nullopt` because the ArkUI NDK exposes no marked-text getter. |
| Keyboard dismiss and inset | Focus/keyboard notifications | Supported | `Index.ets` passes `window` to `NitroUI.start`; `window.on('keyboardHeightChange')` forwards raw pixel height to `nitroui.setKeyboardHeight`, `hostSetKeyboardHeightPx` divides by density and emits the keyboard inset (`getKeyboardInset`), and `Keyboard.dismiss` drives the ArkTS `dismissKeyboard` callback (`inputMethod.getController().stopInputSession`). Its promise settles when the inset reaches 0, or rejects after 5 s with `The keyboard did not finish dismissing.` if the height never returns. `keepFocus` suppresses ArkUI `SHOW_KEYBOARD_ON_FOCUS` on the focused input, refocuses through `refocusWithoutKeyboard()`, and restores the attribute on a 700 ms blur timer or an explicit `focus()`. `animated` has no effect because the system IME animates itself. Verified on device: inset `314.154 vp` for `1021 px`, layout shift, default dismiss clears focus, `keepFocus` keeps the input focused without reopening the keyboard. |
| Custom fonts | `Fonts.registerFont` | Partial | `HybridFonts.registerFont` writes the font bytes to `filesDirectory()/<name>.ttf` and `ensureFontFamily` copies rawfile font assets, then `NitroUI.start({ registerFont })` notifies the ArkTS host. The host must register the file with ArkUI via `text.FontCollection.getGlobalInstance().loadFontSync(familyName, 'file://' + filePath)`; on this device `UIContext.getFont().registerFont` and path variants failed with `FontConfig: Failed to parse config`. The example supplies the callback; hosts that omit it fall back to system fonts. Verified: the boxed Typography sample renders a condensed light face ~15% narrower than HarmonyOS Sans (817 vs 974 px first line) while the system sample is unchanged. |

### Animations and gestures

| Capability | iOS / Android | HarmonyOS status | Implementation or gap reason |
| --- | --- | --- | --- |
| Property animation `view.animate` and `view.animateSpring` | Core Animation / Android animators | Partial | Frame-loop animator interpolates captured view properties with easing and a damped spring curve (`animateSpring` maps the damping ratio to a second-order step response). Runs are generation-guarded per view so a newer animation or `stopAnimation` supersedes stale runs, and timers/frames retain a run if JS drops the Animator. Verified on device: Timing opacity/translate, Spring translation reaching +80 pt, and tapping Translate then Reset mid-flight ending at the initial frame (`In window: x 144, y 194, 100 x 100`); Spring overshoot was not captured in a timed screenshot. Interactive/cancelled transitions are not modelled. |
| Tap gesture and `gestureRecognizerShouldBegin` | Native recognizers | Supported | Custom recognizer state machine driven by ArkUI touch events on views. Tap navigation, buttons, row toggles verified. |
| Long press gesture | Native recognizers | Supported | Minimum duration and movement tracking; the example's `Item` rows use a zero-duration long press for every list row and work across navigation and modals. |
| Pan gesture | Native recognizers | Supported | Translation tracking and `shouldBegin` horizontal check; verified dragging the Animations box (view translates right) and screenshot `06-animations-pan.jpeg`. |
| Navigation swipe back, modal drag dismiss, draggable sheet detents | Native interactive transitions | Gap | No interactive edge-swipe back, drag-to-dismiss sheet, or detent drag gesture. Back is via header button, sheet buttons or backdrop tap; the system Back key/gesture reaches the app through `onBackPress` (`NitroUI.dispatchBackPress`) but jumps to the result instead of following the touch. |
| Shared element transitions | Native shared element transitions | Gap | `SharedElement` and `sharedElementId` are accepted and stored on screens and views, but navigation performs no matched element transition; `ImageDetail` opens with the destination rendered at its final frame. |

### Navigation, safe area, glass, and core

| Capability | iOS / Android | HarmonyOS status | Implementation or gap reason |
| --- | --- | --- | --- |
| Stack push/pop and header | `UINavigationController` / fragments | Supported | Native ArkUI chrome header with title, back hit area, tint color, 0.5 pt separator, content placement. Push/pop verified across stack and split routes. |
| Stack header tint and title | Native navigation bar | Supported | `Colors` screen header is red through `headerTintColor`; default title black, back/tint blue. |
| Modal sheets | `UISheetPresentationController` / bottom sheet | Supported | Presentation modal renders dim backdrop, rounded sheet, title, grabber inset, detent selection, z-order, top-only visibility. Sheet options uses initial detent 0.6, three detents, grabber, radius 16. Open/close/close all/replace and nested modal push/back verified. |
| Nested navigation in a modal | Navigation stack inside modal | Supported | Nested modal contains its own stack header/back; pushed Platform select inside the modal renders. |
| Tab bar | Native tab bar | Supported | Bottom bar with icon+label items, selected/inactive tint, badge pill, image tinting, selected index, listener. Badge `cool` and tab switching verified. |
| SF Symbols | SF Symbols on iOS | Unsupported | Throws a clear error when used: `ImageFactory.loadFromSymbol` throws `SF Symbols are not available on HarmonyOS. Use an image resource instead: <name>` and a non-empty `tabBarSFSymbol` throws `SF Symbols are only available on iOS. Use Platform.select to pass an image with the harmony platform.`; Harmony examples use bundled SVG icons via `Platform.select`. |
| Split view collapsed flow | Collapsed stack + inspector | Supported | Collapsed threshold 600 vp. Phone flow verified: sidebar Notes, detail Note, pushed NoteInfo, inspector Details, back to Notes. |
| Split view wide columns | Side-by-side sidebar, detail, inspector | Supported | `HybridNavigationSplit::updateScreens` keeps the collapsed path below 600 x 480 vp and lays out sidebar, detail and inspector columns side by side above it (sidebar 320 vp default with minimum/maximum/preferred bounds, inspector 320 vp default, detail minimum width). `inspectorFits`/`sidebarFits` close the inspector and hide the sidebar when detail would shrink below its minimum; `showSidebar()`/`hideSidebar()` toggle the sidebar and hide the inspector when both want the same width; separate sidebar and inspector header chromes carry back/close titles; the detail header back button appears when the stack has more than one screen. `HybridNavigationScreen::getViewController()` calls `controller->adoptRootView(self)` so `useViewControllerSize` reports the column size instead of a default root view. Verified on device by temporarily switching `module.json5` orientation to `landscape` and the height threshold to 300 vp (both reverted afterwards): sidebar plus placeholder, Note detail, inspector replacing the sidebar, inspector close, hidden sidebar expanding detail, header back pop and system Back to placeholder all rendered with expected layout dumps (`split-wide-*`, `split-collapsed-note.jpeg`). The phone viewport is 387.7 x 836.9 vp (landscape 836.9 x 387.7 vp, below the 480 vp height threshold), so the production threshold does not trigger wide mode on this device. |
| System Back and `onAndroidBackPress` | Android back dispatcher; predictive back | Supported | `har/index.ets` exports `NitroUI.dispatchBackPress()` calling the Node-API `nitroui.dispatchBackPress()`; the `@Entry` page `Index.ets` overrides `onBackPress()` to return it (example and CLI template both updated). Native dispatch first hides an open keyboard (`keepFocus` keeps the input focused), then dismisses a top modal or inspector, then pops the stack, and runs `onAndroidBackPress` handlers at the top screen; a handler returning true consumes Back (for example the TextInput discard handler clears edits). It returns false at the root so the platform backgrounds the app. Verified on device with `uitest uiInput keyEvent Back`: root returns false, pushed screen pops, keyboard hides before popping, the discard handler clears the edits and stays. `androidBackTransition` is stored only; no predictive-back preview animation. |
| Safe area insets | Safe area guides | Supported | Full-screen window avoid areas (system + cutout) pass top/right/bottom/left insets to native code at startup; `NitroUI.start` also registers `window.on('avoidAreaChange')`, `window.on('windowSizeChange')` and `window.on('keyboardHeightChange')` (and the color-mode environment observer), forwarding viewport and safe-area pixels to `nitroui.setViewport`/`setSafeArea`. Host metric setters drain main-thread work so React `useSafeAreaInsets`/`useViewControllerSize` re-render; scroll content insets, headers and fixed bars use the updated insets. Verified on device: rotating portrait to landscape logged `host viewport px=2720x1260` and `host safe area px=0,0,0,72`, rotating back logged `host viewport px=1260x2720` and `host safe area px=123,0,0,0`, and layout dumps/screenshots matched both orientations (`rotate-*`, `safearea-*`). |
| Liquid Glass | iOS 26 glass effect | Unsupported | `LiquidGlass.getIsSupported()` returns false (so `isLiquidGlassSupported` is false in JS); container and view are plain ArkUI stacks that store the tint, effect and interactive props and render a tint background. The current public ArkUI native node API has no matching glass effect. |
| Appearance | System light/dark appearance | Supported | `setColorScheme` light/dark/auto updates `useColorScheme` and fires listeners; an explicit override wins over the system scheme, and `auto` follows the live system color mode. `NitroUI.start` reads the initial `resourceManager.getConfigurationSync().colorMode` (unless `colorScheme` is passed) and subscribes to `ApplicationContext.on('environment')` so configuration changes call `nitroui.setColorScheme`; the renderer forwards system changes through the color-scheme listeners and drains JS work. Verified on device: override light/dark/auto, `Appearance.getColorScheme()` and change events, and toggling system dark mode in Settings flipped the app live then back to light (`appearance-*`, `settings-dark-*`). |
| Platform | Platform detection | Supported | `Platform.OS` returns `harmony`; `Platform.select` picks harmony branches (verified on Platform select screen). |
| Core timers, frames, performance, logger, URL | shared/core platform code | Supported | Timers, animation frame scheduler, performance clock, logger, URL and URLSearchParams use the shared C++ implementations or OHOS platform helpers. |
| Linking | Open URL through OS | Supported | `HybridLinking::openURL` invokes the ArkTS `openURL` host callback (overridable through `NitroUIOptions.openURL`); the default builds an `ohos.want.action.viewData` Want with `entity.system.browsable` and the URL as `uri`, calls `UIAbilityContext.startAbility`, and completes the native promise once the ability starts. The native completion trampoline enters the Hermes JS entry so the promise reaction drains. A failed start rejects with `No app could open <url>.` Verified on device: `https://example.com` opened the system browser and the pending `Linking.openURL` resolved to `Opened https://example.com`; `nitro-ui-nonesuch://test` logged `openURL failed` and rejected with `Failed: No app could open nitro-ui-nonesuch://test.` (`linking-*`). |
| Shadows support flag | Platform capability flag | Supported | `Application.supportsShadows` returns true; Shadows example renders and toggles. |
| Screen and window | Display information | Partial | `Screen.getSize`, `getDisplayScale`, window scene list, and app/window splash through `onSplashScreenChange`: `Window.showSplashScreen`/`hideSplashScreen` invoke the ArkTS callback and `Index.ets` renders an app-icon overlay on `$r('app.color.start_window_background')` while visible. Brightness stays fixed at 0.5 because the ArkUI NDK exposes no brightness getter/setter. Verified: with a temporary 15 s delay the overlay icon showed over the start-window color, then Home appeared (`splash-overlay.jpeg`, `splash-hidden-home.jpeg`). |
| Networking | `networking` Nitro module + fetch | Partial | `networking.Networking.fetch` is registered and implements HTTP/1.1 over POSIX sockets and mbedTLS 3.6.5, string/`ArrayBuffer`/multipart bodies, redirects, cancellation, response metadata, and `readBodyChunk` streaming. Verified on device: an HTTPS GET of a reachable PNG returned HTTP 200 with all 15444 bytes and rendered. The example's `raw.githubusercontent.com` URL failed at the network level on the test network: DNS resolved, one TCP address timed out, another connected and its TLS handshake got `ECONNRESET`. `module.json5` must declare `ohos.permission.INTERNET`; the example and CLI template do. Streaming gzip/deflate decoding with NDK zlib; bounded keep-alive pool (max 8 idle, 2 per origin/proxy route) keyed by origin+proxy route with stale-socket retry, `Connection: close`/HTTP/1.0 handling, redirect discard and shutdown cleanup; configurable 30s default request timeout via `NITRO_UI_NETWORKING_TIMEOUT_MS` covering connect/headers/body with cancellation priority; process-wide cookie jar (`Set-Cookie` Domain/Path/Expires/Max-Age/Secure/HttpOnly/SameSite); HTTP proxy via `HTTP_PROXY`/`HTTPS_PROXY`/`NO_PROXY` with absolute-form, `Proxy-Connection`, CONNECT+TLS and percent-decoded `Proxy-Authorization` without credential logging. This pass (item 131, 2026-12-21) added: (1) streaming brotli decoding with a vendored decoder-only subset of google/brotli v1.1.0 (MIT, `third-party/brotli`, wired in `packages/nitro-ui-runtime/harmony/CMakeLists.txt`), `Accept-Encoding: gzip, deflate, br`, and concatenated multi-member gzip merging including chained `gzip, gzip`; (2) a runtime trust-store override that appends PEM CAs from `NITRO_UI_NETWORKING_CA_BUNDLE` and from `filesDirectory()/nitro-networking/cacert.pem` to the bundled Mozilla chain (append, not replace); (3) CIDR `NO_PROXY` rules for IPv4 and IPv6 (`inet_pton` + prefix mask), `https://` proxy endpoints (TLS to the proxy, including nested TLS-in-TLS for `CONNECT` to HTTPS origins and absolute-form HTTP over TLS to the proxy), and `socks5://`/`socks5h://` proxies with no-auth and RFC 1929 username/password authentication for HTTP and HTTPS origins; (4) cookie persistence to `filesDirectory()/nitro-networking/cookies.txt` (tab-separated escaped fields, absolute epoch-second expiry, atomic temp+rename, sequence renumbered, loaded on first use in a new process) and an embedded Public Suffix List (ICANN + private sections, MPL-2.0, `third-party/psl`) that rejects public-suffix `Domain` attributes (an exact-host public suffix falls back to host-only per RFC 6265); (5) DNS resolution moved to a detached helper thread whose result is delivered over a pipe and polled in <=100 ms slices by `waitFd`, so `NITRO_UI_NETWORKING_TIMEOUT_MS` and cancellation interrupt a stuck `getaddrinfo` with `timed out after N ms while resolving host` while preserving `AF_UNSPEC` and the existing `Could not resolve host` errors. CORS filtering is intentionally absent, matching iOS `URLSession` and Android Cronet and `packages/nitro-networking/src/specs/Response.nitro.ts:36-37` (native requests produce a `basic` response; Harmony hardcodes `ResponseType::BASIC`). Host-side checks (temporary executable outside the repo) passed: brotli, multi-member/chained gzip, truncated/trailing-gzip errors, custom CA append via env and `filesDirectory`, HTTPS proxy absolute-form and nested CONNECT, SOCKS5 auth/no-auth/domain, CIDR hits/misses, slow-DNS timeout (250 ms, helper still running), and cookie persistence across a new process plus PSL rejections. Device probe (dev mode, temporary JS, removed) logged `Accept-Encoding: gzip, deflate, br`, brotli and multi-member gzip bodies matching byte-for-byte, cookie set then reloaded in a second process with the file present on device, and WebSocket echo. `build-ohos.sh` rc=0 and `dev-mode-device-check.sh` 10/10 PASS with the new library. Intentional difference: no CORS filtering (see above). Gaps: HTTP/2 is not implemented (HTTP/1.1 only; no h2 framing/HPACK library is bundled, `LWS_WITH_HTTP2` stays OFF, and ALPN is not advertised; adding h2 would require an h2 library plus connection-pool/`Transport`/`BodyReader`/`FetchState` changes and ALPN negotiation). Cookie `HttpOnly` and `SameSite` are parsed and stored but not enforced because native fetch exposes no JS cookie API, so they are unobservable to JS; no `ALL_PROXY` env variable. |
| WebSocket | `WebSocket` transport | Partial | The Android C++ WebSocket state machine and libwebsockets transport are adapted to `networking::harmony` and installed/closed by the runtime host. Text/binary messages, listeners, buffering limits and close handling are implemented. Verified on device through the dev HMR path: `packages/bundler/src/client/index.ts:4` imports `WebSocket` from `nitro-networking` and connects to `/hmr?platform=harmony`; HMR text patches were applied live on 2026-12-21 (see dev mode item 4), so the transport is exercised on device. Independent device evidence (2026-12-21, temporary probe removed): `new WebSocket('ws://localhost:19876/ws/echo')` connected through `hdc rport` and echoed `ws-device-hello`. Not implemented: custom handshake headers/subprotocols, readyState, close codes and reconnect (same as the shared implementation). |
| Storage (MMKV) | `nitro-mmkv` native store | Partial | The shared `HybridMMKV` wrapper and Tencent MMKV v2.4.2 core are cross compiled and linked; stores open under `filesDirectory()/mmkv` with a per-runtime SHA-256 store ID and `mmkv-tmp` directory. Verified on device with a temporary JS probe: `set`, `getString`, `getNumber`, `contains` and `remove` round-tripped, store files appeared under `files/mmkv`, and MMKV core logs were written to hilog under the `MMKV` tag. Gap: single-process OHOS integration only; the shared wrapper opens MMKV's default single-process mode, this phone app cannot be configured with a second process, and two processes sharing a store without multi-process mode risk stale reads or corruption (see Upstream gaps item 6). |
| Dev launcher, errors, loading, menu, toast | `nitro-ui-dev` static Hybrids | Partial | All five static classes are registered on device (`dev.DevBundles`, `dev.DevErrors`, `dev.DevLoadingView`, `dev.DevMenu`, `dev.DevToast`) and draw ArkUI overlays on the runtime `NodeContent`: launcher with the USB server, the persisted/last server, saved-bundle Recent rows (`size · MM-DD HH:MM`) and a hint stating that network discovery is unavailable; error sheet with dynamic ArkUI content inside a scroll view (message, source card with the error line highlighted and long source lines wrapped with word break all, symbolicated stack frames with file names and `file:line:column` locations middle-ellipsized to fit while preserving the location tail, a collapsible Framework frames toggle, report repeat badge, `Reload` / `Copy error` / `Hide` buttons with the 64-point footer height reserved by the scroll content so the last row scrolls above them, `Copied!`/`Copy failed` feedback that reverts after 1.5 s); floating error notification pill as a 36-point light-gray bordered capsule above the bottom tab bar (bottom inset + 56-point tab bar + 12-point margin) with error/warning dots and counts, using `ARKUI_HIT_TEST_MODE_BLOCK_HIERARCHY` so taps on the capsule do not fall through to the app while outside touches remain transparent; loading cover; dev menu with `Reload`, `Go home` and `Copy server URL`; toast capsule with an icon glyph derived from the `symbol` argument (`wifi`/`wifi.slash` mapped to `◉`/`⊘` Unicode glyphs because the runtime has no SF Symbol/Material icon renderer), entrance spring slide-in from above the safe area and ease-in exit slide-out. Verified on device (2026-12-21): the launcher renders and rows tap through `uitest`; `/symbolicate` produces source cards and frames (`App.tsx:196`, `_temp`, `src/App.tsx:196:13`, `▸ Framework frames (16)` expanding to the framework rows; `NitroModules.js:10` for the version warning); source line 195 wraps to two lines instead of clipping, expanded frame locations such as `…/react-reconciler.development.js:14551:11` are middle-ellipsized with `file:line:column` kept, and at the bottom scroll offset the last row `performWorkUntilDeadline` sits above the button bar; the error pill capsule sits at `[329,2382][931,2499]` with the tab bar at `[0,2538][1260,2720]`, the middle tab remains tappable while the pill is visible, and tapping the pill does not activate the app row below it; `Copy error` and `Copy server URL` log `clipboard: wrote N bytes (status=0, hasPlainText=1)` and flip the button to `Copied!`, reverting to `Copy error`/`Copy server URL` after 1.5 s; the `Cached bundle · Offline` toast shows `⊘` + text at the top after launch with the dev server stopped, `Bundler disconnected` after the server is killed while connected, and tapping it opens the launcher; the build error sheet shows `Syntax Error`, the RollDown message, `Call Stack`, `Framework frames (4)`, `Reload` and `Copy error` (no `Hide`), and closes when the next rebuild succeeds. Overlays sit above the app window, modal overlays block touches to the app below, and reload unmounts the previous window root. Gaps: clipboard read (`readClipboardText`) needs `ohos.permission.READ_PASTEBOARD` and is not exposed to JS; no multi-report paging or delete; no per-token syntax colouring in source cards; no network discovery (mDNS); light palette only and no viewport/appearance updates. |
| Fonts | Register fonts globally | Partial | See custom fonts row; registration requires the ArkTS `registerFont` callback supplied to `NitroUI.start`. |
| Glass container spacing and glass view properties | Liquid glass controls | Unsupported | Properties are stored and validated on plain fallback stacks; no glass rendering. |

## Manual device verification

Executed on the device listed above with the signed Static Hermes HAP installed through
`hdc`. Each step was followed by `snapshot_display` screenshots and, where useful,
`uitest dumpLayout` to read native text and bounds. Re-verified on 2026-12-17 with the
device unlocked, after the runtime installed a console global before evaluating the
bundle and the template and example declared `ohos.permission.INTERNET`. The dev mode rows
and the section below were verified on 2026-12-21 after `8e813403`.

| Area | Action | Observed result |
| --- | --- | --- |
| Startup | Force stop, clear hilog, start `EntryAbility` | Home header, 11 row buttons, tab bar with three tabs, badge `cool`, and safe areas rendered. No JS exceptions or startup errors in hilog. |
| Scroll | Drag Home content, Images content to bottom, Typography content to bottom, List content | Content moved and later rows became visible. Home drag reached Modal, Nested modal, and Sheet options. Images reached Resize modes, Shared image, Tint, and Remote image. |
| Tap navigation | Tap Images, first image card, Typography, Text Input, Linear gradients, Shadows, Colors, Appearance, Alpha masks, Native List, Platform select | All pushed screens rendered; header back returned to Home; ImageDetail displayed SVG with title Image. |
| Animations | Tap Measure, Opacity, Translate, Reset, Timing/Spring; drag the orange box | Measure reported `In window: x 144, y 194, 100 x 100`; opacity and translation animations changed the box; pan drag translated it and screenshot 06 shows the moved box; Spring changed the mode label and curve text. |
| Linear gradients | Tap preview repeatedly | Label cycled Horizontal gradient, Vertical gradient, Solid background, No background with changed background rendering. |
| Shadows | Open Shadows, tap Hide shadows | Rounded white card shows a soft neutral down shadow and the house icon shows a purple down-right shadow; tapping Hide shadows removes both and the label changed to Show shadows. |
| Colors | Open Colors | Red header tint applied to title and back button; CSS/hex/gradient color swatches rendered. |
| Appearance | Tap setColorScheme dark, read scheme, tap light | `useColorScheme` changed light to dark, `Appearance.getColorScheme()` read dark, change events recorded dark then light. |
| MaskedView | Open Alpha masks, tap image | The landscape photo is clipped to the centred 160 vp rounded/circular mask (measured x 194..714, y 631..1150 px with no outside pixels); the second text-mask example renders both purple/red halves unclipped as documented, and opening the screen no longer crashes. |
| Platform | Open Platform select | Rendered blue square, `Hello from HarmonyOS`, `Platform.OS is harmony`. |
| List | Drag rows; toggle indicators while swiping; pull down at top; toggle Center row 50; mutations/horizontal | 1000 rows scroll; indicators on show the right-edge scrollbar at x 1234..1246 and Hide indicators removes it; pulling down at the top fired refresh, kept rows and showed the loading indicator; Center row 50 jumped to rows 47-52 with row 50 at 48.9% of the visible viewport; horizontal/mutation flows still render. |
| Text input | Focus message, dismiss, blur; tap Name input, type via soft keyboard; scroll to locked input and type; tap Dismiss keyboard; long-press multiline input and select all | Status changed Ready, Message focused, Keyboard hidden message focused, Message blurred; HANNO became HANNOABC with Name label updated (uppercase transform); locked input rejected xyz and stayed locked; soft keyboard opened and dismiss hid it; select-all highlighted both lines with native handles/menu and logged selection range 0-22, then returned to 22-22 on collapse (Selection label updates from events; while the keyboard is open the label sits below the resized viewport). |
| Modals | Open Modal; Open another modal; Close; Close all; Replace; reopen and close all | Sheets stacked and popped correctly; Close left one sheet; Close all returned to Home; Replace kept one sheet. |
| Nested modal | Open Nested modal; Push a screen; header back; tap top backdrop | Nested stack rendered its own header and Platform select; back returned to nested root; tapping the dim area above the sheet dismissed the modal. |
| Sheet options | Open Sheet options; tap Close | Sheet opened at detent 0.6 with grabber, title, rounded top corners, and dimmed Home behind it; Close dismissed it. |
| Tabs and Split | Switch to Split; tap River walk; Push its info; back; Show its details; Close; back; switch to Typography tab | Notes, Note, NoteInfo, and inspector Details rendered with split header/back; inspector closed with Close; Typography tab rendered headerless content below the status bar. |
| Build and launch | From `apps/example`, `DEVECO_HOME=... NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils bun run nitro-ui harmony build --device 23EGL24523000052` | Exit code 0, hvigor `BUILD SUCCESSFUL`, `install bundle successfully`, `start ability successfully`; hilog contained `NITRO_UI_HARMONY: EntryAbility created`, `NITRO_UI_HARMONY: content loaded`, `JavaScript evaluated`, `window visible`, and `start finished`. Without the console global, evaluation failed with `ReferenceError: Property 'console' doesn't exist`. |
| Version alignment (#42, 2026-12-21) | Fork JS version files in `nitro-core` (`1.0.0-alpha.0` on both sides); debug build with `--device` | Exit code 0; screenshot `item132/debug-home.jpeg` and layout `item132/debug-layout.json` show Home with rows `Images` and `Native List`, no warning overlay, and no `Nitro Modules version` line in `item132/debug-build.log`. Deliberate mismatch (`export const version = '1.0.0-alpha.0-mismatch'` in `node_modules/nitro-core/js/lib/module/version.js`), rebuilt debug HAP: `item132/mismatch-build.log` contains `The native Nitro Modules version is 1.0.0-alpha.0, but the JS version is 1.0.0-alpha.0-mismatch. Keep both versions in sync.` (hilog `NitroUI/Harmony`, W); the file was then restored. The fork version was later bumped to `1.0.0-alpha.1` in lane ⑮; the check was rerun on `1.0.0-alpha.1` (2026-12-22): debug build with `--device` exited 0 and hilog had 0 `Nitro Modules version` lines; deliberate mismatch (`export const version = '1.0.0-alpha.1-mismatch'` in `node_modules/nitro-core/js/lib/module/version.js`), rebuilt debug HAP: hilog contains `12-22 14:10:04.827 35602 35602 W A00D00/com.actions.utils/NitroUI/Harmony: The native Nitro Modules version is 1.0.0-alpha.1, but the JS version is 1.0.0-alpha.1-mismatch. Keep both versions in sync.`; the file was then restored and the rebuilt app logged 0 warning lines. |
| Fork pin alpha.1 and drop overrides (item 148, lane ⑯, 2026-12-22) | Catalog tarballs moved to `Zcating/nitro` `harmony-v1.0.0-alpha.1` and the root `overrides` entry removed; `bun install`, `bun install --frozen-lockfile`, `bun run specs`, `bun run typecheck` | `bun install` installs `nitro-core` and `nitrogen` `1.0.0-alpha.1`, leaves one `nitro-core` resolution in `bun.lock` and no `node_modules/nitrogen/node_modules`; `--frozen-lockfile` exits 0; `bun run specs` leaves `packages/*/nitrogen/generated/harmony/**` unchanged; typecheck, `packages/bundler/test` (58 pass) and `packages/nitro-ui-renderer` (6 pass) pass. |
| Release build (#43, 2026-12-21) | `DEVECO_HOME=... NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils bun run nitro-ui harmony build --release --device 23EGL24523000052` | Exit code 0, hvigor `BUILD SUCCESSFUL`, `Built ... entry-default-signed.hap (signed)`, `install bundle successfully`, `start ability successfully`; hilog `item132/release-build.log` has `NITRO_UI_HARMONY: EntryAbility created`, `content loaded`, `NitroUI: starting runtime`; screenshot `item132/release-home.jpeg` and layout `item132/release-layout.json` show Home with `Images` rows and tab bar, no warning overlay. Native `NitroUI/Harmony` INFO lines are absent in the release run. |
| Dev mode check rerun (aligned version, 2026-12-21) | `DEVECO_HOME=... NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils packages/nitro-ui-cli/harmony/scripts/dev-mode-device-check.sh --device 23EGL24523000052 --bundle com.actions.utils --port 18082` | Exit 0, `OVERALL: PASS` with all 10 steps PASS; `dev-mode-check/hilog-first.txt` and `hilog-second.txt` have no `Nitro Modules version` line and `layout-app-first.json` has no `Console Warning` sheet; `dev: app bundle loaded ... (cached=0)` and `(cached=1)` present. |
| Networking | With `ohos.permission.INTERNET` declared, open Images and scroll to Remote image; test a reachable HTTPS PNG | The reachable PNG URL returned HTTP 200 with 15444 bytes and rendered in the Remote PNG card. The bundled `raw.githubusercontent.com` URL failed on the test network: DNS resolved, one TCP address timed out, another connected and its TLS handshake got `ECONNRESET`. Without the permission the app logged `MUSL: internet is not allowed` and no connection was made. |
| Storage (MMKV) | Temporary JS probe (not committed) opened store `item110-verify`, set string and number, read them, then removed the string | `greeting=hello-harmony`, `answer=42`, `contains=true`, `removed=true`, `afterRemove=undefined`, `lengthAfter=1`; store files appeared under `files/mmkv` and MMKV core logs appeared in hilog under the `MMKV` tag. |
| Dev overlays | Query `NitroModules.getAllHybridClassNames()` at startup | `dev.DevBundles`, `dev.DevErrors`, `dev.DevLoadingView`, `dev.DevMenu`, `dev.DevToast` registered alongside `storage.MMKV` and `networking.*`; no overlay was shown because the example does not depend on or call `nitro-ui-dev`. |
| Dev mode launch | Host dev server on 8081, `hdc rport tcp:8081 tcp:8081`, `aa start ... --ps NitroUIDevServerURL http://localhost:8081`, tap the `Dev Servers` row | `fport ls` listed `tcp:8081 tcp:8081 [Reverse]`; hilog showed `dev: entering dev mode`, `dev: loading`, `dev: evaluating client.js ... (cached=0)`, `dev: evaluating app.js ...` and `dev: app bundle loaded ... (cached=0)`; Home rendered and the `Console Warning` sheet was dismissed with `Hide`. |
| Dev mode cached bundle | Stop the dev server, relaunch the app with the same URL, tap the row | Logged `is unreachable (... Connection reset by peer)`, `using the saved bundle`, `evaluating client.js ... (cached=1)` and `app bundle loaded ... (cached=1)`; `Cached bundle · Offline` toast and the error sheet rendered above Home. |
| Dev mode HMR | Change `Images` to `Images (HMR)` in `apps/example/src/App.tsx`, then revert with `git checkout --` | Host printed `Update ready.` for both edits; device label changed in place without reload logs, then reverted; the refreshed row stayed at `[32,460][1227,603]` (143 px) for the baseline, the edit and the revert after the re-measure fix. |
| Dev mode reload | Terminal `m`, tap `Reload` in `Development build` | Menu rendered with server URL, `Connected`, `Reload`, `Go home`; tap logged `dev: reloading the app bundle`, `dev: loading`, `dev: evaluating client.js`, `dev: evaluating app.js` and `cached=0` in the same pid with one `hermes runtime created`; the previous window root was unmounted. |
| Dev mode build error | Append `const __nitroUiBroken = ;` to `apps/example/src/App.tsx`, fresh dev server + app launch, tap the server row, then revert | Hilog `dev: app.js build error for http://localhost:8081: Syntax Error`; the error sheet showed `Syntax Error`, the RollDown message with file/line and a single `Reload` button; revert restored the source. |
| Dev mode check script | `DEVECO_HOME=... NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils packages/nitro-ui-cli/harmony/scripts/dev-mode-device-check.sh --device 23EGL24523000052 --bundle com.actions.utils` | Exit 0, `OVERALL: PASS` with all 10 steps PASS (preflight, build + install, rport + `fport ls`, dev server ready, launch, launcher tap, first-load markers, screenshot + layout, server stop, cached fallback); screenshots show Home and the `Cached bundle · Offline` toast. |
| Renderer items #8-#15 and #27 (2026-12-21) | Device pass after `ef168d73` with temporary image probe and list/selection diagnostics kept in gitignored evidence | Images: all pixel decode/encode/transform calls passed (probe removed). Shadows: box + drop shadow rendered, inset border absent. Alpha masks: circular clip correct, text mask falls back unclipped. List: indicators hide/show, pull-to-refresh fired with rows intact, Center row 50 centred to 48.9%. Typography: boxed sample renders the condensed custom font. Text input: selection events report 0-22/22-22 and render highlight/handles. Animations: Spring reaches +80 pt and interrupted Translate->Reset ends at the initial frame. Dev mode check: 10/10 PASS. |
| Host bridge and keyboard (item 133, 2026-12-21) | Build `c98c014e` with `bun run nitro-ui harmony build --device 23EGL24523000052`; open TextInput, focus Name, dismiss with and without `keepFocus`, press system Back with the keyboard open | Hilog `host keyboard height px=1021 inset=314.154vp`; layout shifted by the inset; default dismiss cleared focus and hid the IME; `keepFocus` dismissed the IME and refocused the input without reopening the keyboard (document `dismiss`/`keepFocus` states matched); system Back with the keyboard open hid it first and left the input focused (`keepfocus*.jpeg/json`, `dismiss-default.jpeg`). |
| Appearance and system color mode (item 133) | Open Appearance; tap setColorScheme light, dark, auto; toggle system dark mode in Settings, return to the app, then turn dark mode off | `useColorScheme()` and `Appearance.getColorScheme()` followed overrides and change events; with `auto` the app flipped to dark on the live Settings toggle and back to light when switched off; toggling back left the device in light mode (`appearance-*.json`, `settings-dark-*.jpeg`, `settings-dark-off.jpeg`). |
| Linking (item 133) | Tap temporary `Linking.openURL('https://example.com')` and `Linking.openURL('nitro-ui-nonesuch://test')` entries on the Appearance screen | `https://example.com` started `com.huawei.hmos.browser`; returning to the app showed `Opened https://example.com`. The bad scheme logged `NitroUI: openURL failed for nitro-ui-nonesuch://test: No matching ability is found.` and the status text became `Failed: No app could open nitro-ui-nonesuch://test.` (`linking-bad-scheme.{jpeg,json}`, `linking-https-browser.jpeg`, `linking-https-status.{jpeg,json}`). Temporary JS entries were reverted. |
| Rotation, viewport and safe area (item 133) | Rotate the unlocked device portrait to landscape and back with auto-rotation | Logs `host viewport px=2720x1260` and `host safe area px=0,0,0,72` in landscape, then `host viewport px=1260x2720` and `host safe area px=123,0,0,0` in portrait; Home and tab layout dumps and screenshots matched both orientations after the `drainMainThreadWork`/JSEntry fix in `9723a705` (`rotate-landscape.jpeg/json`, `rotate-portrait-back.jpeg/json`, `rotate-landscape2.jpeg`, `safearea-*.jpeg`). `module.json5` orientation was restored to `portrait`. |
| System Back and `onAndroidBackPress` (item 133) | Send `uitest uiInput keyEvent Back` at Home root, on a pushed screen, with the keyboard open on TextInput, and on TextInput after editing with the discard handler registered | Logs `NitroUI: system back handled=false` at root (platform backgrounds the app); `handled=true` popped the pushed screen; keyboard open hid the keyboard first (`keepFocus`); TextInput's `onAndroidBackPress` discard handler cleared the edits and stayed on the screen; a further Back popped Home (`back-root.json`, `back-popped-home.json`, `back-android-back-handler.{jpeg,json}`, `back-discard-handler.{jpeg,json}`, `back-resume*.json`). |
| Splash overlay and window (item 133) | Temporarily delay startup 15 s and show the splash state; capture the overlay, then Home after it hides; revert the delay | The ArkTS overlay rendered the centred app icon on `$r('app.color.start_window_background')` during the delay and was removed when `Window.hideSplashScreen` fired; Home rendered normally afterwards (`splash-overlay.jpeg`, `splash-hidden-home.jpeg`). Brightness stays 0.5 because no ArkUI brightness API is available. |
| Split view wide columns (item 133) | Build `facdcc28` with temporary `module.json5` orientation `landscape` and height threshold 300 vp; open Notes, Note, NoteInfo; toggle inspector Details/Close; hide and show sidebar; press back; revert temporary changes and recheck collapsed flow | Sidebar, detail and inspector rendered side by side with expected layout dumps: sidebar + placeholder, Note detail, inspector column replacing the sidebar and shrinking detail, inspector close restoring the sidebar, hidden sidebar expanding detail full width, header back and system Back returning to placeholder; after reverting to portrait/480 vp the collapsed Notes flow still rendered (`split-wide-*.{jpeg,json}`, `split-wide-sidebar-hidden.{jpeg,json}`, `split-collapsed-note.jpeg`). Production wide mode cannot fit the phone's landscape height (387.7 vp < 480 vp). |
| Runtime microtask and Linking fix (item 133) | Commit `9723a705` added `drainMainThreadWork()` to host metric/appearance setters and wrapped host completion callbacks in a Hermes JS entry; fixed the missing `complete` argument in `invokeHostCompletionCallback` for URL opens | Rotation and system appearance now re-render without waiting for the next touch, and `Linking.openURL` success/failure settles its promise; verified by the Appearance, Linking and rotation rows above. |

### Dev mode (verified on device, 2026-12-21)

Verified on the ALN-AL80 device (`23EGL24523000052`, API 26) with the signed
`com.actions.utils` HAP on 2026-12-21, after `8e813403` fixed worker-thread main-thread
task delivery, overlay layering/hit testing and window teardown on reload. Evidence
(logs, layout dumps, screenshots) was written to the gitignored
`apps/example/.nitro/harmony/dev-mode-check/` and
`apps/example/.nitro/harmony/dev-mode-manual/` directories.

1. `DEVECO_HOME=... NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils
   packages/nitro-ui-cli/harmony/scripts/dev-mode-device-check.sh --device
   23EGL24523000052 --bundle com.actions.utils` exits 0 with all 10 steps PASS: preflight
   (`hdc list targets`, shell), `nitro-ui harmony build --root apps/example` (hvigor
   `BUILD SUCCESSFUL`, `install bundle successfully`), `hdc rport tcp:8081 tcp:8081`
   (`Forwardport result:OK`, listed as `[Reverse]` by `hdc fport ls`), host dev server
   ready (`GET /client.js -> 200`), `aa start -a EntryAbility -b com.actions.utils --ps
   NitroUIDevServerURL http://localhost:8081`, launcher row tap via `uitest dumpLayout` +
   `uiInput click`, first-load markers, screenshot + layout dump, server stop
   (`GET /client.js after stop -> 000`) and cached fallback.
2. First load hilog under tag `NitroUI/Harmony`: `dev: entering dev mode for
   http://localhost:8081`, `dev: loading http://localhost:8081`, `dev: evaluating
   client.js for http://localhost:8081 (181736 bytes, cached=0)`, `dev: evaluating app.js
   for http://localhost:8081 (1475941 bytes)`, `dev: app bundle loaded from
   http://localhost:8081 (cached=0)`. The `Dev Servers` launcher (title,
   `This computer` / `http://localhost:8081`, hint noting network discovery is unavailable)
   rendered before the window;
   after selection the loading cover showed `Reloading...` and then the Home screen with
   all rows and tab bar rendered. At the time of that pass the dev client's console hook
   opened the error sheet for the nitro-core version warning (`Console Warning`) and `Hide`
   dismissed it; after aligning the nitro-core JS version files (#42) the warning no longer
   appears.
3. Cached fallback: with the dev server stopped, relaunching the same URL logs `dev:
   http://localhost:8081 is unreachable (GET http://localhost:8081/client.js failed:
   Failed to read the response: Connection reset by peer)`, `dev: using the saved bundle
   for http://localhost:8081`, `dev: evaluating client.js ... (cached=1)` and `dev: app
   bundle loaded from http://localhost:8081 (cached=1)`, and renders Home with the
   `Cached bundle · Offline` toast pill above the error sheet.
4. HMR patch: changing the Home row text `Images` to `Images (HMR)` in
   `apps/example/src/App.tsx` made the dev server print `Update ready.` and the device
   label change in place (no new `dev: loading`/`evaluating` logs, no reload), verified by
   screenshot and `uitest dumpLayout`; `git checkout -- apps/example/src/App.tsx` pushed a
   second `Update ready.` and restored `Images`. The refreshed row stayed at
   `[32,460][1227,603]` (143 px) for the baseline, the edit and the revert; the earlier
   24 vp per-patch growth was fixed by measuring the intrinsic content size without the
   previous frame dimensions in `ViewState::measureIntrinsic`.
5. Dev menu and `Application.reloadRuntime()`: sending `m` to the dev server terminal
   broadcasts `ToggleDevMenu`; the device renders the `Development build` sheet with the
   server URL, `Connected`, `Reload` and `Go home`. Tapping `Reload` logs `dev: reloading
   the app bundle`, `dev: loading ...`, `dev: evaluating client.js ...`, `dev: evaluating
   app.js ...` and `dev: app bundle loaded ... (cached=0)` again in the same process;
   `hermes runtime created` appears once per process, so the same Hermes runtime is reused
   and the old window root is unmounted (the refreshed Home is the only window root; no
   stale screen remains). The static AOT unit is not evaluated in dev mode; it is skipped
   rather than hot-replaced.
6. Build error sheet: appending a syntax error to `apps/example/src/App.tsx` made
   `/app.js?platform=harmony` return HTTP 500 with `{title: 'Syntax Error', message}` and
   hilog `dev: app.js build error for http://localhost:8081: Syntax Error`; the device
   showed the error sheet with `Syntax Error`, the RollDown error message and a single
   `Reload` button. The source change was reverted with `git checkout --`.

The one-command acceptance script
`packages/nitro-ui-cli/harmony/scripts/dev-mode-device-check.sh --device <serial> --bundle
<bundle> [--skip-build] [--port <port>] [--evidence-dir <dir>]` automates the preflight
(`hdc list targets`, shell check), build + install, `hdc rport` and `fport ls`, host dev
server ready, `aa start` with `NitroUIDevServerURL`, launcher row tap through `uitest`,
first-load hilog markers (`cached=0`), `snapshot_display` screenshot + `uitest dumpLayout`
dump, dev server stop, and relaunch to check the cached fallback (`cached=1`), printing a
PASS/FAIL table with evidence paths. It does not run HMR patches, the dev menu reload or
the build error sheet; those were verified manually as described in items 4, 5 and 6:
HMR by editing `apps/example/src/App.tsx` and reverting with `git checkout --`, the dev
menu by sending `m` to the dev server terminal and tapping `Reload`, and the build error
by adding a syntax error to `apps/example/src/App.tsx` with a fresh dev server, then
reverting. Evidence lives in the gitignored
`apps/example/.nitro/harmony/dev-mode-check/`, `dev-mode-manual/` and `dev-mode-hmr-check/`
directories. The host routes are checked by
`packages/nitro-ui-cli/harmony/scripts/dev-server-routes-check.sh` (`/client.js`, harmony
`/app.js`, platform-less `/app.js` 400, `/hmr?platform=harmony` 101 and `Connected`,
`/symbolicate`).

Verified on device in the 2026-12-21 pass: symbolicated stacks and source cards in the
error sheet (native `POST /symbolicate`; framework-frame collapse; wrapped long source
lines; middle-ellipsized frame locations that keep `file:line:column`; footer-height
padding in the scroll content), the error notification pill as a bordered capsule above
the tab bar with error/warning counts, toast `symbol` glyph and slide-in/out animation, clipboard
copy of the server URL and error text (`OH_Pasteboard` write; `Copied!` feedback reverts
after 1.5 s), and the launcher's Recent saved-bundle list. Source/frame rows request
`POST /open-in-editor`; the device pass did not launch a host editor. Still missing on
device: server discovery (mDNS is not exposed through this runtime's NDK/NAPI surface, so
the launcher lists only the USB server, the last server and saved bundles), clipboard
read-back (`ohos.permission.READ_PASTEBOARD` is not requested), a fresh Hermes runtime on
reload (module state and native callbacks persist), and viewport/appearance updates for
overlays (light palette only).

## Comparison with iOS and Android

- Layout, styling, text, image display, scrolling, basic gestures, animations, stack/tabs,
  modal sheets, collapsed and wide split flows, keyboard inset and dismissal options,
  rotating viewport/safe-area updates, system Back with `onAndroidBackPress`, live system
  appearance, Linking and the splash overlay match the example visible behaviour on the
  device within the documented limits.
- Android/iOS parity gaps are concentrated in platform-specific integrations that need
  additional native APIs or host wiring: arbitrary alpha masks, custom font registration,
  list refresh/anchors/indicator attributes, keyboard dismiss `animated` flag, text
  selection limits, shared-element and interactive navigation transitions (swipe-back,
  drag-to-dismiss sheets, detent dragging), the brightness getter/setter, the HTTP/2
  networking gap (CORS is an intentional native-fetch difference), dev tooling gaps (mDNS
  discovery, multi-report paging, a fresh runtime on reload), MMKV multi-process handling,
  and Liquid Glass.
- Harmony navigation chrome is implemented with native ArkUI stacks, text nodes, and
  buttons rather than a system navigation controller. Geometry, titles, tints, badges,
  sheet detents and wide split columns follow the example and the Android/iOS specs
  closely enough for these screens, but there is no system blur, rubber-banding,
  predictive-back preview, shared-element animation, or interactive swipe-back/drag.
- Static Hermes AOT, the Yoga C++ provider, and Nitrogen-generated Harmony specs, JSI
  class metadata, and value converters are all part of the HAP; the runtime registers the
  generated classes directly with nitro-core.

## Upstream gaps

Resolved in `Zcating/nitro` (`feat/nitrogen-harmony` at `93bbc7e37`, PR #3); this branch regenerated the bindings with that fork and adapted the runtime to them:

1. Nitrogen's Harmony target emitted Node-API/ArkTS glue and C++ spec classes built on a
   separate Harmony `HybridObject` base, but no nitro-core JSI bindings
   (https://github.com/Zcating/nitro/issues/2). **Resolved**: the Harmony target now emits
   nitro-core JSI specs deriving from `margelo::nitro::HybridObject`,
   `Hybrid<Name>SpecClass.cpp` `HybridClass` metadata, `JSIConverter` specializations in
   `<Module>Types.hpp`, and `<Module>HarmonyAutolinking.cpp`. The local
   `NitroHarmonyJsiBridge.hpp`, `scripts/generate-jsi.ts`, and per-package
   `harmony/src/main/cpp/generated/` Meta/Converter files were removed.
2. Nitrogen's Android autolinking generator filtered C++ inputs with
   `file.platform !== 'apple'`, adding Harmony NAPI sources to Android CMake targets.
   **Resolved**: the Android autolinking generator now selects only `android`/`shared` C++
   sources, and the generated Android files have no diff from the pre-Harmony baseline.
3. `nitro-core` native headers used `std::make_unique_for_overwrite`, `std::ranges`
   algorithms, and C++20 parenthesized aggregate initialization for `AnyJSON`, which the
   OpenHarmony libc++ 15 toolchain lacks. **Resolved**: nitro-core now ships
   `NitroModules/Compat.hpp` (included from `NitroDefines.hpp`) and explicit `AnyJSON`
   constructors, plus the default-constructible `Callback`, `Callback::isValid()`, and const
   `Promise` overloads used by generated Harmony glue. The local `NitroCoreCompat.hpp` and
   `compat/NitroModules/AnyJSON.hpp` shims were removed.

Remaining gaps:

4. `nitro-networking` has a Harmony implementation (HTTP/1.1 fetch over POSIX sockets,
   mbedTLS, zlib and a vendored google/brotli decoder, plus the shared libwebsockets
   WebSocket transport) compiled into `libnitroui.so` and linked into the signed HAP.
   On-device HTTPS fetch, brotli and multi-member gzip decoding, cookie persistence
   across processes, WebSocket echo and the dev-mode HMR WebSocket path are verified on
   device; `dev-mode-device-check.sh` passes 10/10. Networking gaps resolved this pass: brotli, multi-member gzip, append-only custom CA
   bundle (`NITRO_UI_NETWORKING_CA_BUNDLE` or `filesDirectory()/nitro-networking/cacert.pem`),
   CIDR `NO_PROXY`, HTTPS proxies (TLS to proxy and nested CONNECT), SOCKS5
   (no-auth/user-pass), persisted cookies with an embedded Public Suffix List, and
   interruptible DNS resolution. Still missing or intentionally different: no CORS
   filtering (intentional: native fetch `basic` responses match iOS/Android,
   `Response.nitro.ts:36-37`); no HTTP/2 (HTTP/1.1 only, h2 library + pool/transport
   refactor + ALPN needed); `HttpOnly`/`SameSite` parsed but not enforced (no JS cookie
   API to observe them).
5. `nitro-ui-dev` implements its five static Hybrids with ArkUI overlays, persists the
   last selected server, and connects to the dev server in dev mode: it downloads
   `client.js` and `app.js?platform=harmony`, stores versioned saved bundles under
   `filesDirectory()/nitro-ui-dev-bundles/`, evaluates both scripts in the Hermes runtime
   (falling back to the saved pair when the server is unreachable), shows build errors from
   the dev server's HTTP 500 JSON, and routes `Application.reloadRuntime()` through a dev
   reload handler that re-evaluates the bundle in the same runtime when the dev client
   queues `openAfterRestart`. Verified on device on 2026-12-21:
   `dev-mode-device-check.sh` PASS 10/10 (`hdc rport` forwarding, launcher, loading cover,
   `cached=0`/`cached=1` markers, saved-bundle fallback with `Cached bundle · Offline`
   toast), plus manual HMR text patch (`Update ready.`, applied in place and reverted), dev
   menu from the terminal `m` key with `Reload` re-evaluating `client.js`/`app.js` in the
   same runtime (one `hermes runtime created`, old window root unmounted), and the
   `Syntax Error` build error sheet with the dev server's `{title, message}`. A follow-up
   pass added the remaining dev-overlay capabilities and verified them on device:
   `/symbolicate`-driven source cards and stack frames with collapsible framework rows
   (`App.tsx:195-196`, `NitroModules.js:10`; `_temp` frame and 16 framework frames), the
   error notification pill (`1 error`, `3 warnings`) as a bordered capsule floating above
   the tab bar, toast glyph `⊘` with slide-in/out animation (`Cached bundle · Offline`,
   `Bundler disconnected`), clipboard copy of the error and server URL with `Copied!`
   feedback reverting after 1.5 s, the launcher's Recent saved-bundle rows
   (`1.6 MB · MM-DD HH:MM`), and the `Syntax Error` build sheet with
   `Reload`/`Copy error`. A review pass then fixed the pill's container and placement,
   wrapped clipped source lines, middle-ellipsized frame rows with `:line:column` kept,
   and reserved footer padding in the error sheet scroll view; re-verified with
   `dev-mode-device-check.sh --device 23EGL24523000052 --bundle com.actions.utils --port 8082`
   (10/10 PASS, exit 0) and fresh `apps/example/.nitro/harmony/item129/` evidence. Timers and frame callbacks now wake through
   `OH_ArkUI_PostIdleCallback` so the loop keeps advancing while the UI is idle (idle
   reconnect and feedback timers). This pass also fixed worker-thread main-thread task
   delivery (Node-API threadsafe wake), overlay layering above the app window with modal
   overlays blocking touches, and window-root unmount on reload. Still missing: mDNS
   network discovery (the ArkTS `@ohos.net.mdns` API has no NDK/NAPI entry exposed to the
   runtime; the launcher offers the USB server, the last server and saved bundles
   instead), multi-report paging/delete, clipboard read permission, a fresh runtime on
   reload (module state and native callbacks persist; the AOT bundle is skipped in dev
   mode rather than hot-replaced), and overlay viewport/appearance updates (light palette
   only). HMR patches keep the updated row layout stable after the re-measure fix
   (`dev-mode-hmr-check/layout-{baseline,hmr-edited,hmr-reverted}.json`).
6. `nitro-mmkv` now reuses the shared `HybridMMKV` wrapper with Tencent MMKV v2.4.2
   cross compiled for OHOS and stores files under `filesDirectory()/mmkv`. On-device
   `set`/`getString`/`getNumber`/`contains`/`remove` round-tripped and MMKV core logs
   appear in hilog under the `MMKV` tag. Multi-process OHOS integration is not
   implemented: the shared wrapper opens every store with the default single-process
   `MMKVStore::mmkvWithID(identifier)`, although MMKV v2.4.2 contains `MMKV_MULTI_PROCESS`
   (OHOS compiles `InterProcessLock_Android.cpp`, which uses fcntl open-file-description
   locks) and the OpenHarmony MMKV README documents `MMKV.MULTI_PROCESS_MODE`. The example
   HAP runs its single UIAbility in the default process and `bm dump` reports
   `allowMultiProcess: false`; HarmonyOS only allows per-ability `process` names on
   PC/2in1/tablet and module-level custom processes for system apps, so a two-process app
   cannot be configured on this phone. Opening one store from two processes without
   `MMKV_MULTI_PROCESS` can return stale values or corrupt the store file, so apps must
   keep one runtime process per store. A two-process device probe did not run: `hdc shell`
   is `uid=2000(shell)` in SELinux domain `u:r:sh:s0`, which cannot execute binaries
   pushed to `/data/local/tmp` and cannot write the app's `files/mmkv` directory.
7. A struct property whose type is another `HybridObject` is not supported by Nitrogen's
   Harmony type header yet: `<Module>Types.hpp` emits
   `std::shared_ptr<...::Hybrid<Name>Spec>` without including or forward declaring the
   concrete spec header, and `NapiConverter<std::shared_ptr<T>>` has no `toNapi` overload
   for returning such a field. Return or accept the `HybridObject` directly, or use a
   value struct. Reproduced in a throwaway probe (`Holder { item: Item }` generated
   `NitroProbeTypes.hpp`, clang failed with `no member named 'HybridItemSpec'`).
   `nitro-ui harmony build` now runs `assertHarmonyValueTypesSupported`
   (`packages/nitro-ui-cli/src/harmonyTypesGuard.ts`) before compiling and fails with the
   offending file and line; the guard does not run when `build-ohos.sh` is invoked
   directly, and regenerating bindings with the fork still emits the broken header
   (https://github.com/Zcating/nitro/issues/2,
   https://github.com/Zcating/nitro/pull/3).
8. The runtime build force-includes nitro-core's `NitroModules/Compat.hpp` because
   third-party ADA (`third-party/ada/src/ada.cpp` and the headers it includes, for example
   `include/ada/url_search_params-inl.h`) calls
   `std::ranges::{any_of,all_of,find_if,find_if_not,replace,stable_sort,lower_bound}` and
   `std::make_unique_for_overwrite`, which OpenHarmony SDK 26 libc++ 15 (`_LIBCPP_VERSION`
   15004) lacks. Remove the force-include once the SDK ships libc++ 16
   (https://github.com/Zcating/nitro/issues/2, shim in
   https://github.com/Zcating/nitro/pull/3).
9. Static Hermes production compiler flags are shared in
   `packages/nitro-hermes/src/shermes-flags.txt` (`-O -g0 -Xes6-block-scoping
   -Xasync-generators`), read by `nitro-hermes/flags` in the release bundler
   (`packages/bundler/src/release.ts`) and by `packages/nitro-hermes/harmony/build-ohos.sh`
   instead of duplicated literals. `-Xes6-block-scoping` and `-Xasync-generators` must
   match the Hermes runtime switches (`withES6BlockScoping(true)`,
   `withEnableAsyncGenerators(true)` in `NitroUIHarmonyNapi.cpp`); without them the AOT
   unit starts but throws `TypeError: '19.3.0' is not a function`.
10. `bundleStaticFramework` supports `harmony`: HarmonyOS links one whole-bundle Static
    Hermes unit and evaluates it directly (iOS and Android split React/nitro-ui into the
    unit and keep the app as bytecode), so the HarmonyOS `frameworkSource` receives the
    full application and `main.hbc` is still emitted for the shared signature.
    `bundleApp` accepts `--static-framework-output <framework.c> --harmony-assets-dir
    <dir> --platform harmony --release`. `nitro-ui harmony build` still bundles and
    compiles its unit through `build-ohos.sh framework` rather than this path; TODO
    https://github.com/Zcating/nitro-ui/issues/2. `nitro-ui harmony build --device`
    installs, starts and prints filtered hilog lines; `nitro-ui harmony prepare` wires
    the template runtime dependency.
11. The workspace catalog (`package.json` / `bun.lock`) pins `nitro-core` and
    `nitrogen` at the `Zcating/nitro` release tarballs for `harmony-v1.0.0-alpha.1` (tag
    `59d742e2d6d032baa617874cb96e90cc9b745994`). Both packages are `1.0.0-alpha.1`, so
    the JS version matches the native
    `NITRO_VERSION` and `NitroModules` does not warn; a deliberate JS mismatch still logs
    the warning on device (verified 2026-12-21 on `1.0.0-alpha.0`), and in dev mode the
    dev client's console hook shows it as a `Console Warning` sheet. The `nitrogen`
    tarball declares its `nitro-core` dependency as the same-release `nitro-core` tarball
    URL, so the workspace needs no root `overrides` entry and `bun.lock` resolves
    `nitro-core` once. The tarballs contain the fork's `native/cpp` headers (including
    `Compat.hpp`) and run no `postinstall`, so a plain `bun install` keeps the committed
    `nitrogen/generated/harmony` files. Run `bun run specs` after catalog changes and keep
    regeneration diff-free.
12. Device launch is verified: `nitro-ui harmony build --device 23EGL24523000052` builds,
    signs, installs and starts the HAP, and hilog contains the `NITRO_UI_HARMONY` markers
    plus `JavaScript evaluated` and `start finished`. Hermes has no console global, so the
    runtime installs a hilog-backed `console` before evaluating the bundle; console output
    depends on it (before the version alignment, nitro-core's startup version warning
    threw `ReferenceError: Property 'console' doesn't exist` and the app never rendered).
13. Release builds: `nitro-ui harmony build --release` only passes `buildMode=release` to
    hvigor. `bundleHarmony` always bundles with `mode: 'production'`, the runtime CMake
    build is always `Release`, and the Static Hermes unit uses the shared production flags
    in either mode. Dev mode is chosen at runtime by the `NitroUIDevServerURL` launch
    parameter (`NitroUIHarmonyNapi.cpp` has no compile-time dev/release switch), so a
    release HAP launched with that parameter still skips the AOT unit and enters the dev
    server path. Verified on device 2026-12-21: debug and release builds both exit 0 and
    render Home with no version warning (screenshots and layout dumps under
    `apps/example/.nitro/harmony/item132/`); the release run's hilog contains the ArkTS
    `EntryAbility created` / `content loaded` / `NitroUI: starting runtime` lines and
    `install bundle successfully` / `start ability successfully`, while native `LOG_INFO`
    lines under `NitroUI/Harmony` do not appear in the release run (they appear in the
    debug run).
14. CI: `.github/workflows/harmony.yml` runs `bun install --frozen-lockfile --ignore-scripts`,
    `bun run typecheck`, prepares the `linux-x64` Hermes compiler (restored from or saved to
    an Actions cache keyed by `compilerVersion()`), `bun test packages/bundler/test` and
    `cd packages/nitro-ui-renderer && bun test` on `ubuntu-24.04`. It carries no signing
    material or secrets and cannot build a HarmonyOS HAP or run on a device (that needs the
    OpenHarmony SDK/DevEco Studio and local signing material). The fork release tarballs
    are installed like any other dependency and need no special setup for these checks.
15. Fresh clone: the steps in `apps/example/harmony/README.md` (submodules,
    `bun install`, untracked `signing.local.json`, `nitro-ui harmony build --device`) were
    exercised from a clean clone of this branch outside the working tree on 2026-12-22
    (exit 0, HAP built, installed and started; screenshot/layout show Home and no version
    warning). Plain `bun install` installs the fork release tarballs, which have no
    `postinstall`, and leaves the committed `packages/nitro-mmkv/nitrogen/generated/harmony`
    files in place. An earlier fresh clone caught the upstream published `nitrogen`
    postinstall deleting them, and an unset `NITRO_UI_HARMONY_FRAMEWORK_SOURCE` under
    `set -u` in `packages/nitro-hermes/harmony/build-ohos.sh`; both are fixed.
