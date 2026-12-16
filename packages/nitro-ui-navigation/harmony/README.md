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
  inspector) plus display-mode and inspector callbacks. Wide layouts still show a single
  active pane instead of side-by-side columns.

## Known gaps

- Shared-element transitions are not animated. `SharedElement` and `sharedElementId` are
  stored and rendered in place.
- System Back is not wired to `UIAbility.onBackPressed`; header back always emits pop and
  `onAndroidBackPress` is not dispatched.
- Swipe-back, drag-to-dismiss modals, and draggable sheet detents are not implemented.
- Wide split columns and sidebar toggle chrome are not implemented.
- SF Symbols are iOS-only and throw when requested on Harmony; use image icons through
  `Platform.select`.
- `androidBackTransition` values are stored but not used for animations.

See `docs/harmony-coverage.md` for the verified navigation matrix.
