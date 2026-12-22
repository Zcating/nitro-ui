#!/usr/bin/env bash
#
# Builds the Hermes engine and the Nitro UI Node-API glue for OpenHarmony arm64.
#
# The Apple side of nitro-ui builds Hermes through SwiftPM (`Package.swift`), which
# requires Xcode 27 / Swift 6.4 and only runs on Apple platforms. This script is the
# OpenHarmony counterpart: it cross compiles the very same pinned Hermes sources with
# the OpenHarmony NDK and CMake, and never touches SwiftPM.
#
# Steps:
#   1. build_host_compilers  - compiles `shermes` and `hermesc` for the host (macOS/Linux).
#                              These are the Static Hermes / bytecode compilers. `shermes`
#                              is also needed *during* the cross build to turn Hermes'
#                              internal JavaScript into a static unit.
#   2. build_ohos_engine     - cross compiles `libhermes.so` (Hermes VM + JSI) and
#                              `libnitrohermes.so` (the Node-API glue) for arm64-v8a.
#   3. package_har           - assembles `nitro-hermes-ohos.har` for ohpm.
#
# Every path can be overridden with an environment variable, so third parties can run
# this on a machine with a different SDK location.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PACKAGE="$(cd "${HERE}/.." && pwd)"
REPO="$(cd "${PACKAGE}/../.." && pwd)"
HERMES_SOURCE="${PACKAGE}/hermes"
BUILD_ROOT="${NITRO_UI_HARMONY_BUILD_DIR:-${PACKAGE}/.build}"
HOST_BUILD="${BUILD_ROOT}/hermes-host"
OHOS_BUILD="${BUILD_ROOT}/hermes-ohos"
HAR_DIR="${BUILD_ROOT}/har"
OUTPUT_DIR="${NITRO_UI_HARMONY_OUTPUT_DIR:-${BUILD_ROOT}/output}"
SHERMES_FLAGS_FILE="${PACKAGE}/src/shermes-flags.txt"

# The OpenHarmony NDK. `native` holds the llvm toolchain and the CMake toolchain file.
OHOS_NATIVE="${OHOS_NATIVE_SDK:-${HOME}/Library/OpenHarmony/Sdk/26.0.0/native}"
OHOS_TOOLCHAIN_FILE="${OHOS_NATIVE}/build/cmake/ohos.toolchain.cmake"
OHOS_ARCH="${OHOS_ARCH:-arm64-v8a}"
JOBS="${NITRO_UI_HARMONY_JOBS:-2}"

log() { printf '\033[1m[nitro-hermes/ohos]\033[0m %s\n' "$*"; }
fail() { printf '\033[1;31m[nitro-hermes/ohos] %s\033[0m\n' "$*" >&2; exit 1; }

require_file() { [ -e "$1" ] || fail "missing $1"; }

# --------------------------------------------------------------------------------------
# 0. Preflight
# --------------------------------------------------------------------------------------
prepare_sources() {
  if [ ! -f "${HERMES_SOURCE}/CMakeLists.txt" ]; then
    log "Hermes submodule is not checked out. Run:"
    log "  git submodule update --init --recursive packages/nitro-hermes/hermes"
    exit 1
  fi
  require_file "${OHOS_TOOLCHAIN_FILE}"
  require_file "${SHERMES_FLAGS_FILE}"
  log "Hermes sources: ${HERMES_SOURCE}"
  log "OHOS NDK:       ${OHOS_NATIVE}"
  log "Build root:     ${BUILD_ROOT}"
}

# --------------------------------------------------------------------------------------
# 1. Host compilers (`shermes` + `hermesc`)
# --------------------------------------------------------------------------------------
hermes_version() {
  # Keep the version in sync with the `HERMES_RELEASE_VERSION` define in Package.swift.
  sed -n 's/.*"version"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' \
    "${HERMES_SOURCE}/npm/hermes-compiler/package.json" | head -1
}

build_host_compilers() {
  if [ -x "${HOST_BUILD}/bin/shermes" ] && [ -x "${HOST_BUILD}/bin/hermesc" ]; then
    log "Host compilers already built, skipping."
    return
  fi
  log "Configuring host build (Ninja, Release) in ${HOST_BUILD}"
  cmake -S "${HERMES_SOURCE}" -B "${HOST_BUILD}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DHERMES_ENABLE_TEST_SUITE=OFF \
    -DHERMES_ENABLE_INTL=ON \
    -DHERMES_ALLOW_BOOST_CONTEXT=0 \
    -DHERMES_ENABLE_DEBUGGER=OFF \
    -DHERMES_SLOW_DEBUG=OFF \
    -DHERMES_RELEASE_VERSION="$(hermes_version)" >/dev/null
  log "Building shermes + hermesc with -j${JOBS} (this takes a while)"
  cmake --build "${HOST_BUILD}" --target shermes hermesc --parallel "${JOBS}"
}

# --------------------------------------------------------------------------------------
# 2. Cross compile for OpenHarmony arm64
# --------------------------------------------------------------------------------------
build_ohos_engine() {
  log "Configuring OpenHarmony cross build in ${OHOS_BUILD}"
  cmake -S "${HERE}" -B "${OHOS_BUILD}" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="${OHOS_TOOLCHAIN_FILE}" \
    -DOHOS_ARCH="${OHOS_ARCH}" \
    -DOHOS_STL="c++_shared" \
    -DCMAKE_BUILD_TYPE=Release \
    -DNITRO_UI_HERMES_SOURCE="${HERMES_SOURCE}" \
    -DNITRO_UI_HERMES_VERSION="$(hermes_version)" \
    -DNITRO_UI_HERMES_HOST_COMPILERS="${HOST_BUILD}" \
    -DNITRO_UI_HARMONY_FRAMEWORK_SOURCE="${NITRO_UI_HARMONY_FRAMEWORK_SOURCE:-}" \
    -DNITRO_UI_HARMONY_OUTPUT_DIR="${OUTPUT_DIR}" >/dev/null
  log "Building libhermes.so + libnitrohermes.so with -j${JOBS} (this takes a while)"
  cmake --build "${OHOS_BUILD}" --target hermesvm nitro_hermes_napi --parallel "${JOBS}"
}

# --------------------------------------------------------------------------------------
# 2b. Turn a JavaScript bundle into a Static Hermes unit
#
# `shermes` compiles the bundle ahead of time and emits a C file that carries the
# compiled unit. The cross build compiles that file into the Node-API glue, so the
# device never needs a JavaScript compiler.
# --------------------------------------------------------------------------------------
build_static_framework() {
  local source="${1:-}"
  if [ -z "${source}" ]; then
    fail "build_static_framework needs the path to a JavaScript bundle"
  fi
  [ -f "${source}" ] || fail "missing ${source}"
  [ -x "${HOST_BUILD}/bin/shermes" ] || fail "the host compilers are missing. Run 'build-ohos.sh host' first."
  local directory="${BUILD_ROOT}/framework"
  mkdir -p "${directory}"
  # The production flags come from ../src/shermes-flags.txt, the same file the
  # iOS/Android release bundler reads (nitro-hermes/flags). -Xes6-block-scoping
  # and -Xasync-generators must match the Hermes runtime's ES6BlockScoping and
  # AsyncGenerators switches; without them the AOT unit starts but throws
  # TypeError: '19.3.0' is not a function.
  local -a shared_flags=()
  local flag
  while IFS= read -r flag || [ -n "${flag}" ]; do
    case "${flag}" in
      ''|'#'*) continue ;;
    esac
    shared_flags+=("${flag}")
  done < "${SHERMES_FLAGS_FILE}"
  log "Compiling ${source} into a Static Hermes unit"
  "${HOST_BUILD}/bin/shermes" "${shared_flags[@]}" -w \
    -emit-c -exported-unit=nitro_framework -o "${directory}/framework.c" "${source}"
  log "Static Hermes unit: ${directory}/framework.c"
}

# --------------------------------------------------------------------------------------
# 3. Package the .har
# --------------------------------------------------------------------------------------
package_har() {
  local stl="${OHOS_NATIVE}/llvm/lib/aarch64-linux-ohos/c++/libc++_shared.so"
  log "Packaging ${OUTPUT_DIR}/nitro-hermes-ohos.har"
  "${HERE}/package-har.sh" \
    --napi "${OUTPUT_DIR}/libnitrohermes.so" \
    --engine "${OUTPUT_DIR}/libhermes.so" \
    --stl "${stl}" \
    --output "${OUTPUT_DIR}/nitro-hermes-ohos.har"
}

case "${1:-all}" in
  host) prepare_sources; build_host_compilers ;;
  framework) prepare_sources; build_static_framework "${2:-}" ;;
  ohos) prepare_sources; build_ohos_engine ;;
  har)  prepare_sources; package_har ;;
  all)  prepare_sources; build_host_compilers; build_ohos_engine; package_har ;;
  *)    fail "unknown command '$1' (expected: host, framework, ohos, har, all)" ;;
esac

log "Done."
