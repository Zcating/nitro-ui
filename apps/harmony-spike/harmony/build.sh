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
# The repository commits no signing material. `build-profile.json5` carries an empty
# `signingConfigs` array and no product selects one, so a checkout without local material
# assembles an unsigned HAP. Signing material lives in an untracked `signing.local.json`
# next to this script (see `signing.local.example.json`); the build merges it into
# `build-profile.json5` and restores the committed file when the script exits, whether the
# build succeeded, failed or was interrupted. `NITRO_UI_HARMONY_SIGNING_PROFILE` overrides
# the profile path in that file, which is what the bundle name check below reads.
#
# The bundle name comes from `AppScope/app.json5`, which is the single source of truth: no
# script hardcodes it. A HarmonyOS signing profile is bound to exactly one bundle name, so a
# profile issued for another name cannot sign a build. Set
# `NITRO_UI_HARMONY_BUNDLE_NAME` to the name your profile was issued for, for example:
#
#   NITRO_UI_HARMONY_BUNDLE_NAME=<name in your profile> apps/harmony-spike/harmony/build.sh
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
# issued for another name can only sign and install a HAP that carries that name.
# `NITRO_UI_HARMONY_BUNDLE_NAME` replaces the name for the duration of the build and the
# EXIT trap puts the committed file back, including when a step fails or the build is
# interrupted with Ctrl-C.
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

# A `.bak` here means an earlier run was killed before it could restore the file.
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

# --------------------------------------------------------------------------------------
# The signing material and the profile it uses
# --------------------------------------------------------------------------------------
# `build-profile.json5` is plain JSON so that the merge below can parse it: keep comments
# and trailing commas out of it. The profile path comes from
# `NITRO_UI_HARMONY_SIGNING_PROFILE`, then from the untracked `signing.local.json`, then
# from the committed file (which carries none). Reading the bundle name out of the profile
# is a warning only: another machine, or another profile, may be bound to the name the repo
# uses.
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
  log "注意：本机签名 profile 与 bundle name 强绑定，请用 NITRO_UI_HARMONY_BUNDLE_NAME='${PROFILE_BUNDLE_NAME}' 重新构建。"
fi

# The material itself comes only from the untracked file. The merge writes into the tracked
# `build-profile.json5`, which the EXIT trap restores; the `.bak` is created here and only
# after the restore above, so an interrupted earlier run cannot leave one behind unhandled.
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

if [ -f "${LOCAL_SIGNING}" ]; then
  log "Done: ${HERE}/entry/build/default/outputs/default/entry-default-signed.hap"
else
  log "Done: ${HERE}/entry/build/default/outputs/default/entry-default-unsigned.hap (no signing material)"
fi
