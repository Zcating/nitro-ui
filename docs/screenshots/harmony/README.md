# HarmonyOS device screenshots

Captured from `apps/example` on Huawei ALN-AL80 (`23EGL24523000052`), HarmonyOS API 26,
arm64, using the signed Static Hermes AOT HAP built by `apps/example/harmony/build.sh`.
The full capability matrix, gap reasons, manual verification notes, and iOS/Android
comparison are in [`docs/harmony-coverage.md`](../../harmony-coverage.md).

All 16 example screens are covered. The Split tab adds four screenshots, and Typography
has both a pushed stack presentation and its headerless tab presentation.

| Screenshot | Screen or state |
| --- | --- |
| [01-home.jpeg](01-home.jpeg) | Home stack with header and bottom tabs |
| [02-images.jpeg](02-images.jpeg) | Images top, bundled SVG/PNG/JPG/JPEG rows |
| [03-images-bottom.jpeg](03-images-bottom.jpeg) | Images scrolled to resize modes, shared image, tint, remote image |
| [04-image-detail.jpeg](04-image-detail.jpeg) | ImageDetail pushed from the SVG card |
| [05-animations.jpeg](05-animations.jpeg) | Animations screen |
| [06-animations-pan.jpeg](06-animations-pan.jpeg) | Animations box after pan and property animation |
| [07-typography.jpeg](07-typography.jpeg) | Typography pushed screen |
| [08-typography-bottom.jpeg](08-typography-bottom.jpeg) | Typography scrolled to alignment section |
| [09-text-input.jpeg](09-text-input.jpeg) | Text Input with soft keyboard and uppercase transform |
| [10-text-input-bottom.jpeg](10-text-input-bottom.jpeg) | Text Input scrolled to multiline and locked inputs |
| [11-linear-gradient.jpeg](11-linear-gradient.jpeg) | Linear gradients horizontal preview |
| [12-shadows.jpeg](12-shadows.jpeg) | Shadows screen |
| [13-colors.jpeg](13-colors.jpeg) | Colors screen with red navigation tint |
| [14-appearance.jpeg](14-appearance.jpeg) | Appearance light mode |
| [15-appearance-dark.jpeg](15-appearance-dark.jpeg) | Appearance after setting dark scheme |
| [16-masked-view.jpeg](16-masked-view.jpeg) | Alpha masks screen (plain-stack fallback, see gap) |
| [17-platform.jpeg](17-platform.jpeg) | Platform select showing HarmonyOS |
| [18-list.jpeg](18-list.jpeg) | Native List virtualized rows and controls |
| [19-list-scrolled.jpeg](19-list-scrolled.jpeg) | Native List after scrolling |
| [20-list-horizontal.jpeg](20-list-horizontal.jpeg) | Native List horizontal mode |
| [21-modal.jpeg](21-modal.jpeg) | Modal sheet |
| [22-nested-modal.jpeg](22-nested-modal.jpeg) | Nested modal home |
| [23-nested-modal-platform.jpeg](23-nested-modal-platform.jpeg) | Platform screen pushed inside nested modal |
| [24-sheet-options.jpeg](24-sheet-options.jpeg) | Sheet options with grabber and 0.6 detent |
| [25-split-notes.jpeg](25-split-notes.jpeg) | Split tab sidebar Notes |
| [26-split-note.jpeg](26-split-note.jpeg) | Split detail Note |
| [27-split-note-info.jpeg](27-split-note-info.jpeg) | Split pushed NoteInfo |
| [28-split-inspector.jpeg](28-split-inspector.jpeg) | Split inspector Details |
| [29-typography-tab.jpeg](29-typography-tab.jpeg) | Headerless Typography tab below the status bar |

## Manual verification summary

- Scroll: Home, Images, Typography, Text Input, List, and Split scroll views moved under
  drag; Home reached the modal rows and Images reached the bottom sections.
- Gestures: tap/long-press rows and buttons worked across stack, tabs, split, and modal
  routes; panning the Animations box translated it; `view.animate` changed opacity and
  translation.
- Text input: focus, blur, keyboard dismiss, uppercase transform, and rejected edits all
  produced the expected native text and status changes.
- List: scrolling, row color context, row expansion, 1000/100 row switching, horizontal
  mode, and insert/update/move/remove/reset all changed the rendered rows. Indicator and
  anchor toggles update their labels only; those gaps are documented.
- Navigation: stack push/pop, modal open/close/close all/replace, nested modal push/back,
  headerless tab safe area, and Split collapsed flow (sidebar, detail, NoteInfo, inspector)
  rendered correctly.
- Appearance: dark and light overrides updated `useColorScheme`, `getColorScheme`, and
  change events.

Device verification used `uitest uiInput click/drag/text`, `uitest dumpLayout` to inspect
native text and bounds, and `snapshot_display` for the screenshots above.
