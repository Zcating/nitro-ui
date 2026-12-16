#!/usr/bin/env bash
#
# Builds the NitroUI example for HarmonyOS.
#
# Steps:
#   1. bundle the JavaScript for HarmonyOS (Static Hermes)
#   2. compile the bundle into a Static Hermes unit with the host `shermes`
#   3. build the NitroUI runtime (`libnitroui.so`) and package `nitro-ui-ohos.har`
#   4. resolve the ohpm dependencies
#   5. assemble the `.hap` with hvigor
#
# The repository commits no signing material. `build-profile.json5` carries an empty
# `signingConfigs` array and no product selects one, so a checkout without local material
# assembles an unsigned HAP. Signing material lives in an untracked `signing.local.json`
# next to this script (see `signing.local.example.json`); the build merges it into
# `build-profile.json5` and restores the committed file when the script exits.
#
# The bundle name comes from `AppScope/app.json5`. `NITRO_UI_HARMONY_BUNDLE_NAME` replaces
# it for the duration of the build, for example when the local signing profile is bound to
# a different bundle name.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$(cd "${HERE}/.." && pwd)"
REPO="$(cd "${APP}/../.." && pwd)"
HERMES="${REPO}/packages/nitro-hermes/harmony"
RUNTIME="${REPO}/packages/nitro-ui-runtime/harmony"

HERMES_BUILD_DIR="${NITRO_UI_HERMES_BUILD_DIR:-${REPO}/packages/nitro-hermes/.build}"
FRAMEWORK="${HERMES_BUILD_DIR}/framework/framework.c"
RUNTIME_OUTPUT_DIR="${NITRO_UI_RUNTIME_OUTPUT_DIR:-${REPO}/packages/nitro-ui-runtime/.build/output}"
JOBS="${NITRO_UI_HARMONY_JOBS:-2}"

log() { printf '\033[1m[nitro-ui-example]\033[0m %s\n' "$*"; }
fail() { printf '\033[1;31m[nitro-ui-example] %s\033[0m\n' "$*" >&2; exit 1; }

DEVECO="${DEVECO_HOME:-}"
if [[ -z "$DEVECO" && -n "${DEVECO_SDK_HOME:-}" && "${DEVECO_SDK_HOME}" == */Contents/sdk ]]; then
  DEVECO="${DEVECO_SDK_HOME%/Contents/sdk}"
fi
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

DEVECO_SDK_HOME="${DEVECO_SDK_HOME:-${DEVECO}/Contents/sdk}"
HVIGOR="${DEVECO}/Contents/tools/hvigor/bin/hvigorw.js"
NODE="${DEVECO}/Contents/tools/node/bin/node"
OHPM="${DEVECO}/Contents/tools/ohpm/bin/ohpm"

[ -x "${NODE}" ] || fail "missing ${NODE}"
[ -f "${HVIGOR}" ] || fail "missing ${HVIGOR}"

APP_JSON="${HERE}/AppScope/app.json5"
BUILD_PROFILE="${HERE}/build-profile.json5"
LOCAL_SIGNING="${HERE}/signing.local.json"

restore_override_files() {
  if [ -f "${APP_JSON}.bak" ]; then
    mv -f "${APP_JSON}.bak" "${APP_JSON}"
  fi
  if [ -f "${BUILD_PROFILE}.bak" ]; then
    mv -f "${BUILD_PROFILE}.bak" "${BUILD_PROFILE}"
  fi
}
trap restore_override_files EXIT

if [ -f "${APP_JSON}.bak" ]; then
  log "Restoring ${APP_JSON} left behind by an interrupted build"
fi
if [ -f "${BUILD_PROFILE}.bak" ]; then
  log "Restoring ${BUILD_PROFILE} left behind by an interrupted build"
fi
restore_override_files

read_bundle_name() {
  sed -n 's/.*"bundleName"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "${APP_JSON}" | head -1
}

CURRENT_BUNDLE_NAME="$(read_bundle_name)"
[ -n "${CURRENT_BUNDLE_NAME}" ] || fail "could not read the bundle name from ${APP_JSON}"
BUNDLE_NAME="${NITRO_UI_HARMONY_BUNDLE_NAME:-${CURRENT_BUNDLE_NAME}}"
[ -n "${BUNDLE_NAME}" ] || fail "NITRO_UI_HARMONY_BUNDLE_NAME is empty"

PROFILE_OVERRIDE="${NITRO_UI_HARMONY_SIGNING_PROFILE:-}"
if [[ "${PROFILE_OVERRIDE}" == "~/"* ]]; then
  PROFILE_OVERRIDE="${HOME}/${PROFILE_OVERRIDE#"~/"}"
fi

local_signing_profile() {
  "${NODE}" -e '
    const fs = require("fs");
    try {
      const configs = JSON.parse(fs.readFileSync(process.argv[1], "utf8"));
      const material = (Array.isArray(configs) ? configs[0] : configs).material;
      process.stdout.write((material && material.profile) || "");
    } catch (error) {
      process.exit(0);
    }
  ' "${LOCAL_SIGNING}"
}

SIGNING_PROFILE="${PROFILE_OVERRIDE}"
if [ -z "${SIGNING_PROFILE}" ] && [ -f "${LOCAL_SIGNING}" ]; then
  SIGNING_PROFILE="$(local_signing_profile)"
fi
if [ -z "${SIGNING_PROFILE}" ]; then
  SIGNING_PROFILE="$(sed -n 's/.*"profile"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' \
    "${BUILD_PROFILE}" | head -1)"
fi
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
fi

merge_signing_material() {
  cp -p "${BUILD_PROFILE}" "${BUILD_PROFILE}.bak"
  "${NODE}" - "${BUILD_PROFILE}" "${LOCAL_SIGNING}" "${PROFILE_OVERRIDE}" <<'MERGE'
const fs = require("fs");
const [profilePath, localPath, profileOverride] = process.argv.slice(2);
const config = JSON.parse(fs.readFileSync(profilePath, "utf8"));
const signingConfigs = JSON.parse(fs.readFileSync(localPath, "utf8"));
if (!Array.isArray(signingConfigs) || signingConfigs.length === 0) {
  console.error("signing.local.json has to contain a non-empty array of signing configs");
  process.exit(1);
}
if (profileOverride) {
  for (const signingConfig of signingConfigs) {
    if (signingConfig.material) {
      signingConfig.material.profile = profileOverride;
    }
  }
}
config.app.signingConfigs = signingConfigs;
for (const product of config.app.products) {
  product.signingConfig = signingConfigs[0].name;
}
fs.writeFileSync(profilePath, JSON.stringify(config, null, 2) + "\n");
MERGE
}

if [ -f "${LOCAL_SIGNING}" ]; then
  log "Merging the signing material from ${LOCAL_SIGNING##*/} (the committed build-profile.json5 is restored afterwards)"
  merge_signing_material
elif [ -n "${PROFILE_OVERRIDE}" ]; then
  log "NITRO_UI_HARMONY_SIGNING_PROFILE only overrides the profile path, and ${LOCAL_SIGNING##*/}"
  log "is missing, so this build has no signing material: the HAP will not be signed."
else
  log "No ${LOCAL_SIGNING##*/} (see signing.local.example.json), so the HAP will not be signed."
fi

if [ "${BUNDLE_NAME}" != "${CURRENT_BUNDLE_NAME}" ]; then
  log "Building with the bundle name '${BUNDLE_NAME}' instead of '${CURRENT_BUNDLE_NAME}' (restored afterwards)"
  sed -i.bak -E "s/^([[:space:]]*\"bundleName\"[[:space:]]*:[[:space:]]*)\"[^\"]*\"/\1\"${BUNDLE_NAME}\"/" "${APP_JSON}"
  APPLIED_BUNDLE_NAME="$(read_bundle_name)"
  [ "${APPLIED_BUNDLE_NAME}" = "${BUNDLE_NAME}" ] \
    || fail "could not rewrite the bundle name in ${APP_JSON} (found '${APPLIED_BUNDLE_NAME}')"
fi
log "Bundle name: ${BUNDLE_NAME}"

HAR="${NITRO_UI_HARMONY_RUNTIME_HAR:-}"
if [ -z "${HAR}" ]; then
  log "Bundling the JavaScript for HarmonyOS"
  (cd "${APP}" && bun run scripts/build-harmony.ts)
  BUNDLE="${HERE}/entry/src/main/resources/rawfile/nitro-ui-harmony.js"
  [ -f "${BUNDLE}" ] || fail "the JavaScript bundle is missing"

  log "Compiling the bundle into a Static Hermes unit"
  "${HERMES}/build-ohos.sh" framework "${BUNDLE}"
  [ -f "${FRAMEWORK}" ] || fail "the Static Hermes unit is missing"

  log "Building libnitroui.so and packaging nitro-ui-ohos.har"
  NITRO_UI_HARMONY_FRAMEWORK_SOURCE="${FRAMEWORK}" \
    NITRO_UI_HARMONY_JOBS="${JOBS}" \
    "${RUNTIME}/build-ohos.sh"
  HAR="${RUNTIME_OUTPUT_DIR}/nitro-ui-ohos.har"
fi
[ -f "${HAR}" ] || fail "the runtime HAR is missing"

log "Copying the runtime HAR"
mkdir -p "${HERE}/libs"
cp -f "${HAR}" "${HERE}/libs/nitro-ui-ohos.har"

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
  NITRO_UI_HARMONY_BUNDLE_NAME='${PROFILE_BUNDLE_NAME}' ${HERE}/build.sh"
  fi
  fail "hvigor failed while assembling the HAP. See the output above."
fi

if [ -f "${LOCAL_SIGNING}" ]; then
  log "Done: ${HERE}/entry/build/default/outputs/default/entry-default-signed.hap"
else
  log "Done: ${HERE}/entry/build/default/outputs/default/entry-default-unsigned.hap (no signing material)"
fi
