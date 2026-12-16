#!/usr/bin/env bash
#
# Configures and builds `libnitroui.so` for OpenHarmony arm64.
#
# Environment:
#   NITRO_UI_HARMONY_BUILD_DIR        build directory (default: packages/nitro-ui-runtime/.build)
#   NITRO_UI_HARMONY_OUTPUT_DIR       output directory (default: <build>/output)
#   NITRO_UI_HARMONY_FRAMEWORK_SOURCE Static Hermes framework.c to link in (optional)
#   NITRO_UI_HARMONY_JOBS             parallel jobs (default: 2)
#   NITRO_UI_HERMES_BUILD_DIR         Hermes build directory (default: packages/nitro-hermes/.build)
#   NITRO_UI_HERMES_OUTPUT_DIR        Hermes output directory (default: <hermes build>/output)

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "${HERE}/../../.." && pwd)"
BUILD_DIR="${NITRO_UI_HARMONY_BUILD_DIR:-${REPO}/packages/nitro-ui-runtime/.build}"
OUTPUT_DIR="${NITRO_UI_HARMONY_OUTPUT_DIR:-${BUILD_DIR}/output}"
HERMES_BUILD_DIR="${NITRO_UI_HERMES_BUILD_DIR:-${REPO}/packages/nitro-hermes/.build}"
HERMES_OUTPUT_DIR="${NITRO_UI_HERMES_OUTPUT_DIR:-${HERMES_BUILD_DIR}/output}"
JOBS="${NITRO_UI_HARMONY_JOBS:-${ORCA_BUILD_JOBS:-2}}"

SDK="${OHOS_SDK_NATIVE:-${HOME}/Library/OpenHarmony/Sdk/26.0.0/native}"
TOOLCHAIN="${SDK}/build/cmake/ohos.toolchain.cmake"
[ -f "${TOOLCHAIN}" ] || { echo "missing OpenHarmony toolchain file ${TOOLCHAIN}" >&2; exit 1; }

CMAKE_ARGS=(
  -G Ninja
  -S "${HERE}"
  -B "${BUILD_DIR}"
  -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}"
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_MAKE_PROGRAM=/usr/local/bin/ninja
  -DNITRO_UI_HERMES_BUILD_DIR="${HERMES_BUILD_DIR}"
  -DNITRO_UI_HERMES_OUTPUT_DIR="${HERMES_OUTPUT_DIR}"
)
if [ -n "${NITRO_UI_HARMONY_FRAMEWORK_SOURCE:-}" ]; then
  CMAKE_ARGS+=("-DNITRO_UI_FRAMEWORK_SOURCE=${NITRO_UI_HARMONY_FRAMEWORK_SOURCE}")
fi

cmake "${CMAKE_ARGS[@]}"
cmake --build "${BUILD_DIR}" --target nitroui -j "${JOBS}"

mkdir -p "${OUTPUT_DIR}"
cp -f "${BUILD_DIR}/libnitroui.so" "${OUTPUT_DIR}/libnitroui.so"
cp -f "${HERMES_OUTPUT_DIR}/libhermes.so" "${OUTPUT_DIR}/libhermes.so"
STL="${SDK}/llvm/lib/aarch64-linux-ohos/libc++_shared.so"
if [ -f "${STL}" ]; then
  cp -f "${STL}" "${OUTPUT_DIR}/libc++_shared.so"
fi

"${HERE}/package-har.sh" \
  --native "${OUTPUT_DIR}/libnitroui.so" \
  --engine "${OUTPUT_DIR}/libhermes.so" \
  --stl "${OUTPUT_DIR}/libc++_shared.so" \
  --output "${OUTPUT_DIR}/nitro-ui-ohos.har"

echo "built ${OUTPUT_DIR}/libnitroui.so and ${OUTPUT_DIR}/nitro-ui-ohos.har"
