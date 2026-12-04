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
#
# The bundle name comes from `AppScope/app.json5`, which is the single source of truth: no
# script hardcodes it. A HarmonyOS signing profile is bound to exactly one
# bundle name, so the debug profile on this machine (bound to `com.actions.utils`) cannot
# sign a build with any other name. Set `NITRO_UI_HARMONY_BUNDLE_NAME` to the name your
# profile was issued for, for example:
#
#   NITRO_UI_HARMONY_BUNDLE_NAME=com.actions.utils apps/harmony-spike/harmony/build.sh
#
# The bundle name is only replaced while the build runs. `AppScope/app.json5` is restored
# when the script exits, whether the build succeeded, failed or was interrupted.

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

log() { printf '\033[1m[harmony-spike]\033[0m %s\n' "$*"; }
fail() { printf '\033[1;31m[harmony-spike] %s\033[0m\n' "$*" >&2; exit 1; }

# DevEco Studio is not in a fixed place: set DEVECO_HOME to your installation. The usual
# macOS locations are probed when the variable is not set.
DEVECO="${DEVECO_HOME:-}"
if [[ -z "$DEVECO" ]]; then
  for CANDIDATE in "/Applications/DevEco-Studio.app" "${HOME}/Applications/DevEco-Studio.app"; do
    if [[ -d "$CANDIDATE" ]]; then
      DEVECO="$CANDIDATE"
      break
    fi
  done
fi
if [[ -z "$DEVECO" || ! -d "$DEVECO" ]]; then
  fail "Could not find DevEco Studio - set DEVECO_HOME to your installation."
fi

# hvigor expects the directory that holds `default/hms` and `default/openharmony`.
DEVECO_SDK_HOME="${DEVECO_SDK_HOME:-${DEVECO}/Contents/sdk}"
HVIGOR="${DEVECO}/Contents/tools/hvigor/bin/hvigorw.js"
NODE="${DEVECO}/Contents/tools/node/bin/node"
OHPM="${DEVECO}/Contents/tools/ohpm/bin/ohpm"

[ -x "${NODE}" ] || fail "missing ${NODE}"
[ -f "${HVIGOR}" ] || fail "missing ${HVIGOR}"

# --------------------------------------------------------------------------------------
# The bundle name
# --------------------------------------------------------------------------------------
# The bundle name lives in `AppScope/app.json5`, and the name in there is the one the repo
# commits. A HarmonyOS signing profile is bound to exactly one bundle name, so a profile
# issued for `com.actions.utils` can only sign and install a HAP that carries that name.
# `NITRO_UI_HARMONY_BUNDLE_NAME` replaces the name for the duration of the build and
# `restore_app_json` puts the committed file back on exit, including when a step fails or
# the build is interrupted with Ctrl-C.
APP_JSON="${HERE}/AppScope/app.json5"
# A `.bak` here means an earlier run was killed before it could restore the file.
if [ -f "${APP_JSON}.bak" ]; then
  log "Restoring ${APP_JSON} left behind by an interrupted build"
  mv -f "${APP_JSON}.bak" "${APP_JSON}"
fi

read_bundle_name() {
  sed -n 's/.*"bundleName"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "${APP_JSON}" | head -1
}

CURRENT_BUNDLE_NAME="$(read_bundle_name)"
[ -n "${CURRENT_BUNDLE_NAME}" ] || fail "could not read the bundle name from ${APP_JSON}"
BUNDLE_NAME="${NITRO_UI_HARMONY_BUNDLE_NAME:-${CURRENT_BUNDLE_NAME}}"
[ -n "${BUNDLE_NAME}" ] || fail "NITRO_UI_HARMONY_BUNDLE_NAME is empty"

restore_app_json() {
  if [ -f "${APP_JSON}.bak" ]; then
    mv -f "${APP_JSON}.bak" "${APP_JSON}"
  fi
}
trap restore_app_json EXIT

# The signing profile is the only part of the toolchain that can tell whether this build can
# be signed at all. Reading its bundle name is a warning only: another machine, or another
# profile, may be bound to the name the repo uses.
SIGNING_PROFILE="$(sed -n 's/.*"profile"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' \
  "${HERE}/build-profile.json5" | head -1)"
PROFILE_BUNDLE_NAME=""
if [ -n "${SIGNING_PROFILE}" ] && [ -f "${SIGNING_PROFILE}" ]; then
  PROFILE_BUNDLE_NAME="$(strings "${SIGNING_PROFILE}" 2>/dev/null \
    | sed -n 's/.*"bundle-name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -1)"
fi

signing_conflict() {
  [ -n "${PROFILE_BUNDLE_NAME}" ] && [ "${PROFILE_BUNDLE_NAME}" != "${BUNDLE_NAME}" ]
}

if signing_conflict; then
  log "WARNING: the signing profile is bound to the bundle name '${PROFILE_BUNDLE_NAME}',"
  log "WARNING: but this build uses '${BUNDLE_NAME}'. The HAP will not be signed."
  log "WARNING: re-run with NITRO_UI_HARMONY_BUNDLE_NAME='${PROFILE_BUNDLE_NAME}' to sign and install it on this machine."
  log "注意：本机签名 profile 与 bundle name 强绑定，请用 NITRO_UI_HARMONY_BUNDLE_NAME='${PROFILE_BUNDLE_NAME}' 重新构建。"
fi

if [ "${BUNDLE_NAME}" != "${CURRENT_BUNDLE_NAME}" ]; then
  log "Building with the bundle name '${BUNDLE_NAME}' instead of '${CURRENT_BUNDLE_NAME}' (restored afterwards)"
  sed -i.bak -E "s/^([[:space:]]*\"bundleName\"[[:space:]]*:[[:space:]]*)\"[^\"]*\"/\1\"${BUNDLE_NAME}\"/" "${APP_JSON}"
  APPLIED_BUNDLE_NAME="$(read_bundle_name)"
  [ "${APPLIED_BUNDLE_NAME}" = "${BUNDLE_NAME}" ] \
    || fail "could not rewrite the bundle name in ${APP_JSON} (found '${APPLIED_BUNDLE_NAME}')"
fi
log "Bundle name: ${BUNDLE_NAME}"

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
if ! (cd "${HERE}" && DEVECO_SDK_HOME="${DEVECO_SDK_HOME}" "${NODE}" "${HVIGOR}" \
  assembleHap --no-daemon --mode module -p product=default -p module=entry@default -p buildMode=release); then
  if signing_conflict; then
    fail "hvigor failed, most likely while signing. The signing profile
  ${SIGNING_PROFILE}
is bound to the bundle name '${PROFILE_BUNDLE_NAME}', but this build carries '${BUNDLE_NAME}'.
HarmonyOS binds a signing profile to exactly one bundle name, so build again with
  NITRO_UI_HARMONY_BUNDLE_NAME='${PROFILE_BUNDLE_NAME}' ${HERE}/build.sh
本机的签名 profile 与 bundle name 强绑定：profile 绑定的是 '${PROFILE_BUNDLE_NAME}'，而这次构建用的是 '${BUNDLE_NAME}'，因此签不出来。请按上面的命令覆盖后重新构建。"
  fi
  fail "hvigor failed while assembling the HAP. See the output above."
fi

log "Done: ${HERE}/entry/build/default/outputs/default/entry-default-signed.hap"
