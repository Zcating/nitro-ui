#!/usr/bin/env bash
#
# Packages the OpenHarmony artifacts of nitro-hermes into a `.har` that ohpm can consume.
#
# The `.har` contains:
#   * `libs/arm64-v8a/libhermes.so`        - the Hermes engine, cross compiled for OpenHarmony
#   * `libs/arm64-v8a/libnitrohermes.so`   - the Node-API glue ArkTS talks to
#   * `index.ets`                          - the ArkTS API of the runtime
#
# Usage:
#   package-har.sh --napi <libnitrohermes.so> --engine <libhermes.so> \
#                  --stl <libc++_shared.so> --output <file.har>

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ABI="arm64-v8a"

NAPI=""
ENGINE=""
STL=""
OUTPUT=""

while [ $# -gt 0 ]; do
  case "$1" in
    --napi) NAPI="$2"; shift 2 ;;
    --engine) ENGINE="$2"; shift 2 ;;
    --stl) STL="$2"; shift 2 ;;
    --output) OUTPUT="$2"; shift 2 ;;
    *) echo "unknown argument '$1'" >&2; exit 1 ;;
  esac
done

[ -n "${NAPI}" ] || { echo "--napi is required" >&2; exit 1; }
[ -n "${ENGINE}" ] || { echo "--engine is required" >&2; exit 1; }
[ -n "${STL}" ] || { echo "--stl is required" >&2; exit 1; }
[ -n "${OUTPUT}" ] || { echo "--output is required" >&2; exit 1; }
[ -f "${NAPI}" ] || { echo "missing ${NAPI}" >&2; exit 1; }
[ -f "${ENGINE}" ] || { echo "missing ${ENGINE}" >&2; exit 1; }
[ -f "${STL}" ] || { echo "missing ${STL}" >&2; exit 1; }

STAGING="$(mktemp -d)"
trap 'rm -rf "${STAGING}"' EXIT
PACKAGE="${STAGING}/package"

mkdir -p "${PACKAGE}/libs/${ABI}" "${PACKAGE}/src/main"
cp "${NAPI}" "${PACKAGE}/libs/${ABI}/libnitrohermes.so"
cp "${ENGINE}" "${PACKAGE}/libs/${ABI}/libhermes.so"
# The C++ standard library is shared, so the HAP has to ship it next to the libraries.
cp "${STL}" "${PACKAGE}/libs/${ABI}/libc++_shared.so"
cp "${HERE}/har/index.ets" "${PACKAGE}/index.ets"
cp "${HERE}/har/oh-package.json5" "${PACKAGE}/oh-package.json5"

cat >"${PACKAGE}/src/main/module.json5" <<'JSON'
{
  "module": {
    "name": "nitro-hermes-ohos",
    "type": "har",
    "description": "The Hermes engine for OpenHarmony.",
    "deviceTypes": [
      "phone",
      "tablet",
      "2in1"
    ],
    "packageName": "nitro-hermes-ohos",
    "installationFree": false,
    "compileMode": "esmodule",
    "dependencies": []
  }
}
JSON

cat >"${PACKAGE}/build-profile.json5" <<'JSON'
{
  "apiType": "stageMode",
  "targets": [
    {
      "name": "default"
    }
  ]
}
JSON

cat >"${PACKAGE}/hvigorfile.ts" <<'TS'
import { harTasks } from '@ohos/hvigor-ohos-plugin'

export default {
  system: harTasks,
  plugins: [],
}
TS

mkdir -p "$(dirname "${OUTPUT}")"
# A `.har` is a gzipped tar with a `package/` root, the same layout ohpm expects.
COPYFILE_DISABLE=1 tar -czf "${OUTPUT}" -C "${STAGING}" package

echo "packaged ${OUTPUT}"
