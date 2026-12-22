# NitroUINavigation for HarmonyOS

HarmonyOS (OpenHarmony) implementation of `nitro-ui-navigation` HybridObjects using
ArkUI stacks and native chrome nodes.

## Sources

- `src/main/cpp/HarmonyNavigationChrome.hpp` owns header bars, tab bars, modal backdrops,
  sheets, grabbers, and modal titles. These are native ArkUI view children added to the
  navigator rather than ArkTS bindings.
- `src/main/cpp/HarmonyNavigationClasses.{hpp,cpp}` implements navigation screens, stacks,
  tabs, splits, and shared-element handles.

## Behaviour

- `NavigationScreen` delegates layout to its owning navigator. Its controller reports the
  content rect and safe-area insets computed from the native frame chain.
- `NavigationStack` renders cards and modal sheets, including sheet detents, grabber inset,
  corner radius, header title/tint/back button, dim backdrop, top-only modal visibility,
  nested modal stacking/popping, and `addOnPopListener`.
- `NavigationTabs` renders the bottom tab bar with icon tinting, labels, badges, selection,
  and tab listener notifications.
- `NavigationSplit` implements the collapsed phone flow (sidebar, detail, pushed detail,
  inspector) plus display-mode and inspector callbacks. Above the 600 x 480 vp fit
  threshold it lays out sidebar, detail and inspector columns side by side with default
  320 vp sidebar/inspector widths, minimum/maximum/preferred sidebar bounds, a detail
  minimum width, `showSidebar`/`hideSidebar` toggles, sidebar and inspector header chromes
  and a detail header back button when the detail stack grows. `HybridNavigationScreen`
  adopts its root view lazily in `getViewController()` so `useViewControllerSize` follows
  the column the navigator assigns.
- System Back is routed through `NitroUI.dispatchBackPress()` in the runtime HAR; the
  ArkTS `Index.ets` page overrides `onBackPress()` to return it. The native dispatcher
  hides an open keyboard first (`keepFocus` keeps the focused input), then dismisses the
  top modal or inspector, pops the stack, and runs the top screen's `onAndroidBackPress`
  handlers; returning `false` at the root lets the platform background the app.

## Known gaps

- Shared-element transitions are not animated. `SharedElement` and `sharedElementId` are
  stored and rendered in place.
- Interactive swipe-back, drag-to-dismiss modals and draggable sheet detents are not
  implemented; Back is driven by the header button, sheet buttons/backdrop, or system Back.
- SF Symbols are iOS-only and throw when requested on Harmony; use image icons through
  `Platform.select`.
- `androidBackTransition` values are stored but not used for predictive-back or transition
  animations.

See `docs/harmony-coverage.md` for the verified navigation matrix.
