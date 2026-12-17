#!/usr/bin/env bash
#
# Packages the NitroUI OpenHarmony runtime into a `.har` that ohpm can consume.
#
# The `.har` contains:
#   * libs/arm64-v8a/libnitroui.so    - renderer, core, navigation, glass, layout, JSI runtime host
#   * libs/arm64-v8a/libhermes.so     - the Hermes engine
#   * libs/arm64-v8a/libc++_shared.so - the shared C++ standard library
#   * index.ets                       - the ArkTS API

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ABI="arm64-v8a"

NATIVE=""
ENGINE=""
STL=""
OUTPUT=""

while [ $# -gt 0 ]; do
  case "$1" in
    --native) NATIVE="$2"; shift 2 ;;
    --engine) ENGINE="$2"; shift 2 ;;
    --stl) STL="$2"; shift 2 ;;
    --output) OUTPUT="$2"; shift 2 ;;
    *) echo "unknown argument '$1'" >&2; exit 1 ;;
  esac
done

[ -n "${NATIVE}" ] || { echo "--native is required" >&2; exit 1; }
[ -n "${ENGINE}" ] || { echo "--engine is required" >&2; exit 1; }
[ -n "${STL}" ] || { echo "--stl is required" >&2; exit 1; }
[ -n "${OUTPUT}" ] || { echo "--output is required" >&2; exit 1; }
[ -f "${NATIVE}" ] || { echo "missing ${NATIVE}" >&2; exit 1; }
[ -f "${ENGINE}" ] || { echo "missing ${ENGINE}" >&2; exit 1; }
[ -f "${STL}" ] || { echo "missing ${STL}" >&2; exit 1; }

STAGING="$(mktemp -d)"
trap 'rm -rf "${STAGING}"' EXIT
PACKAGE="${STAGING}/package"

mkdir -p "${PACKAGE}/libs/${ABI}"
cp "${NATIVE}" "${PACKAGE}/libs/${ABI}/libnitroui.so"
cp "${ENGINE}" "${PACKAGE}/libs/${ABI}/libhermes.so"
cp "${STL}" "${PACKAGE}/libs/${ABI}/libc++_shared.so"
cp "${HERE}/har/index.ets" "${PACKAGE}/index.ets"
cp "${HERE}/har/oh-package.json5" "${PACKAGE}/oh-package.json5"

mkdir -p "${PACKAGE}/src/main"
cat >"${PACKAGE}/src/main/module.json5" <<'JSON'
{
  "module": {
    "name": "nitro-ui-ohos",
    "type": "har",
    "description": "The NitroUI runtime and ArkUI renderer for OpenHarmony.",
    "deviceTypes": [
      "phone",
      "tablet",
      "2in1"
    ],
    "packageName": "nitro-ui-ohos",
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
COPYFILE_DISABLE=1 tar -czf "${OUTPUT}" -C "${STAGING}" package

echo "packaged ${OUTPUT}"
