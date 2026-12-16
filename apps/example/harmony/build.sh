#!/usr/bin/env bash
#
# Builds the NitroUI example for HarmonyOS through the CLI.
#
# The CLI bundles the app, compiles the Static Hermes unit, builds
# `libnitroui.so` and `nitro-ui-ohos.har`, resolves ohpm dependencies, merges
# optional local signing material, and runs hvigor's `assembleHap`.
#
# Signing material stays out of the repository in the untracked
# `signing.local.json` next to this script (see `signing.local.example.json`).
# `NITRO_UI_HARMONY_BUNDLE_NAME` overrides the manifest bundle name for the
# build; the CLI restores `AppScope/app.json5` and `build-profile.json5` when it
# exits.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$(cd "${HERE}/.." && pwd)"

cd "${APP}"
exec bun run nitro-ui harmony build "$@"
