#!/usr/bin/env bash
#
# Builds the HarmonyOS spike application.
#
# Steps:
#   1. bundle the JavaScript for Hermes
#   2. compile the bundle into a Static Hermes unit with the host `shermes`
#   3. cross compile the Hermes engine and the Node-API glue, with the unit linked in
#   4. package the `.har`
#   5. resolve the ohpm dependencies
#   6. assemble the `.hap` with hvigor
#
# The signing configuration in `build-profile.json5` uses the debug material in
# `~/.ohos/config`, which is the same material the other HarmonyOS projects on this
# machine use. Nothing in `~/.ohos/config` is modified.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$(cd "${HERE}/.." && pwd)"
REPO="$(cd "${APP}/../.." && pwd)"
HERMES="${REPO}/packages/nitro-hermes/harmony"

# The engine build and this script share these two locations. Keep the defaults in sync
# with the table in `packages/nitro-hermes/harmony/README.md`.
export NITRO_UI_HARMONY_BUILD_DIR="${NITRO_UI_HARMONY_BUILD_DIR:-${REPO}/packages/nitro-hermes/.build}"
export NITRO_UI_HARMONY_OUTPUT_DIR="${NITRO_UI_HARMONY_OUTPUT_DIR:-${NITRO_UI_HARMONY_BUILD_DIR}/output}"
BUILD_DIR="${NITRO_UI_HARMONY_BUILD_DIR}"
OUTPUT_DIR="${NITRO_UI_HARMONY_OUTPUT_DIR}"

DEVECO="${DEVECO_HOME:-/Volumes/codebase/applications/DevEco-Studio.app}"
# hvigor expects the directory that holds `default/hms` and `default/openharmony`.
DEVECO_SDK_HOME="${DEVECO_SDK_HOME:-${DEVECO}/Contents/sdk}"
HVIGOR="${DEVECO}/Contents/tools/hvigor/bin/hvigorw.js"
NODE="${DEVECO}/Contents/tools/node/bin/node"
OHPM="${DEVECO}/Contents/tools/ohpm/bin/ohpm"

log() { printf '\033[1m[harmony-spike]\033[0m %s\n' "$*"; }
fail() { printf '\033[1;31m[harmony-spike] %s\033[0m\n' "$*" >&2; exit 1; }

[ -x "${NODE}" ] || fail "missing ${NODE}"
[ -f "${HVIGOR}" ] || fail "missing ${HVIGOR}"

log "Bundling the JavaScript for Hermes"
(cd "${APP}" && bun run scripts/build-js.ts)
BUNDLE="${APP}/harmony/entry/src/main/resources/rawfile/nitro-ui-harmony.js"
[ -f "${BUNDLE}" ] || fail "the JavaScript bundle is missing"

log "Building the host compilers (shermes + hermesc)"
"${HERMES}/build-ohos.sh" host

log "Compiling the bundle into a Static Hermes unit"
"${HERMES}/build-ohos.sh" framework "${BUNDLE}"
FRAMEWORK="${BUILD_DIR}/framework/framework.c"
[ -f "${FRAMEWORK}" ] || fail "the Static Hermes unit is missing"

log "Cross compiling the Hermes engine and the Node-API glue"
NITRO_UI_HARMONY_FRAMEWORK_SOURCE="${FRAMEWORK}" "${HERMES}/build-ohos.sh" ohos
"${HERMES}/build-ohos.sh" har

log "Copying the HAR"
mkdir -p "${HERE}/libs"
cp "${OUTPUT_DIR}/nitro-hermes-ohos.har" "${HERE}/libs/nitro-hermes-ohos.har"

log "Resolving the ohpm dependencies"
(cd "${HERE}" && "${OHPM}" install --no-daemon || "${OHPM}" install)

log "Assembling the HAP"
(cd "${HERE}" && DEVECO_SDK_HOME="${DEVECO_SDK_HOME}" "${NODE}" "${HVIGOR}" \
  assembleHap --no-daemon --mode module -p product=default -p module=entry@default -p buildMode=release)

log "Done: ${HERE}/entry/build/default/outputs/default/entry-default-signed.hap"
