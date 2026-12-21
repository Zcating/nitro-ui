#!/usr/bin/env bash
#
# One-command dev mode acceptance check for a HarmonyOS device.
#
# Runs the full path: optional build and install, hdc reverse port forwarding,
# host dev server, dev mode launch with NitroUIDevServerURL, launcher server
# tap, hilog marker checks, screenshot and layout dump, then a server stop and
# relaunch to verify the saved-bundle fallback (cached=1).
#
# Usage:
#   packages/nitro-ui-cli/harmony/scripts/dev-mode-device-check.sh [options]
#
# Options:
#   --device <serial>        hdc target serial (default: HDC_TARGET, or the only target)
#   --bundle <name>          app bundle name (default: NITRO_UI_HARMONY_BUNDLE_NAME,
#                            then .nitro/harmony/build.json, then AppScope/app.json5)
#   --port <port>            dev server and reverse-forward port (default:
#                            NITRO_UI_HARMONY_DEV_PORT, the port in NITRO_DEV_SERVER_URL,
#                            or 8081)
#   --root <dir>             app root (default: <repo>/apps/example)
#   --evidence-dir <dir>     evidence directory, cleared on every run (default:
#                            <app-root>/.nitro/harmony/dev-mode-check)
#   --hdc <path>             hdc binary (default: HDC, PATH, then the OpenHarmony SDK)
#   --deveco-home <path>     DevEco Studio installation for the build step (sets DEVECO_HOME)
#   --skip-build             skip the build and install step (the app must be installed)
#   -h, --help               show this help
#
# Environment:
#   HDC_TARGET, NITRO_UI_HARMONY_BUNDLE_NAME, NITRO_UI_HARMONY_DEV_PORT,
#   NITRO_DEV_SERVER_URL, NITRO_UI_HARMONY_DEV_EVIDENCE_DIR, HDC, DEVECO_HOME,
#   NITRO_UI_DEVICE_TAP ("x y" to override the uitest launcher tap point)
#
# The script refuses to run when the target device is not online.

set -euo pipefail

die() {
  printf 'ERROR: %s\n' "$1" >&2
  exit 1
}

usage() {
  sed -n '2,33p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "${HERE}/../../../.." && pwd)"

APP_ROOT="${REPO}/apps/example"
BUNDLE="${NITRO_UI_HARMONY_BUNDLE_NAME:-}"
DEVICE="${HDC_TARGET:-}"
PORT="${NITRO_UI_HARMONY_DEV_PORT:-}"
EVIDENCE_DIR="${NITRO_UI_HARMONY_DEV_EVIDENCE_DIR:-}"
HDC_BIN="${HDC:-}"
SKIP_BUILD=0

while [ "$#" -gt 0 ]; do
  case "$1" in
    --device)
      [ "$#" -ge 2 ] || die "--device needs a serial"
      DEVICE="$2"
      shift 2
      ;;
    --device=*)
      DEVICE="${1#*=}"
      shift
      ;;
    --bundle)
      [ "$#" -ge 2 ] || die "--bundle needs a value"
      BUNDLE="$2"
      shift 2
      ;;
    --bundle=*)
      BUNDLE="${1#*=}"
      shift
      ;;
    --port)
      [ "$#" -ge 2 ] || die "--port needs a value"
      PORT="$2"
      shift 2
      ;;
    --port=*)
      PORT="${1#*=}"
      shift
      ;;
    --root)
      [ "$#" -ge 2 ] || die "--root needs a directory"
      APP_ROOT="$2"
      shift 2
      ;;
    --root=*)
      APP_ROOT="${1#*=}"
      shift
      ;;
    --evidence-dir)
      [ "$#" -ge 2 ] || die "--evidence-dir needs a directory"
      EVIDENCE_DIR="$2"
      shift 2
      ;;
    --evidence-dir=*)
      EVIDENCE_DIR="${1#*=}"
      shift
      ;;
    --hdc)
      [ "$#" -ge 2 ] || die "--hdc needs a path"
      HDC_BIN="$2"
      shift 2
      ;;
    --hdc=*)
      HDC_BIN="${1#*=}"
      shift
      ;;
    --deveco-home)
      [ "$#" -ge 2 ] || die "--deveco-home needs a path"
      export DEVECO_HOME="$2"
      shift 2
      ;;
    --deveco-home=*)
      export DEVECO_HOME="${1#*=}"
      shift
      ;;
    --skip-build)
      SKIP_BUILD=1
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      die "unknown option '$1' (try --help)"
      ;;
  esac
done

if [ -z "$PORT" ] && [ -n "${NITRO_DEV_SERVER_URL:-}" ]; then
  PORT="$(printf '%s' "$NITRO_DEV_SERVER_URL" | sed -n 's|^[A-Za-z][A-Za-z0-9+.-]*://[^/:]*:\([0-9][0-9]*\).*$|\1|p')"
  [ -n "$PORT" ] || die "NITRO_DEV_SERVER_URL must include a port, or pass --port"
fi
PORT="${PORT:-8081}"
case "$PORT" in
  ''|*[!0-9]*) die "--port must be a number, got '$PORT'" ;;
esac
if [ "$PORT" -lt 1 ] || [ "$PORT" -gt 65535 ]; then
  die "--port must be between 1 and 65535, got $PORT"
fi

[ -d "$APP_ROOT" ] || die "app root not found: $APP_ROOT"
[ -f "${APP_ROOT}/app.json" ] || die "app root has no app.json: $APP_ROOT"
APP_ROOT="$(cd "$APP_ROOT" && pwd)"

if [ -z "$HDC_BIN" ]; then
  if command -v hdc >/dev/null 2>&1; then
    HDC_BIN="$(command -v hdc)"
  else
    for candidate in "$HOME"/Library/OpenHarmony/Sdk/*/toolchains/hdc; do
      if [ -x "$candidate" ]; then HDC_BIN="$candidate"; fi
    done
  fi
fi
if [ -z "$HDC_BIN" ] || [ ! -x "$HDC_BIN" ]; then
  die "hdc not found; add hdc to PATH, set HDC, or pass --hdc <path>"
fi

command -v bun >/dev/null 2>&1 || die "bun not found in PATH; the dev server needs Bun"
command -v curl >/dev/null 2>&1 || die "curl not found in PATH; the dev server readiness check needs curl"

# --- Preflight: device must be online and accept shell commands. ---
TARGETS_OUTPUT="$("$HDC_BIN" list targets 2>&1 | tr -d '\r' || true)"
ONLINE_TARGETS="$(printf '%s\n' "$TARGETS_OUTPUT" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' | grep -v '^$' | grep -v '^\[Empty\]$' || true)"
if [ -z "$DEVICE" ]; then
  TARGET_COUNT="$(printf '%s\n' "$ONLINE_TARGETS" | grep -c . || true)"
  if [ "$TARGET_COUNT" -eq 0 ]; then
    die "no online hdc target (hdc list targets: $(printf '%s' "${TARGETS_OUTPUT:-empty}" | tr '\n' ' ')); connect a device or pass --device <serial>"
  fi
  if [ "$TARGET_COUNT" -gt 1 ]; then
    die "multiple hdc targets are online; pass --device <serial>: $(printf '%s' "$ONLINE_TARGETS" | tr '\n' ' ')"
  fi
  DEVICE="$ONLINE_TARGETS"
else
  case $'\n'"$ONLINE_TARGETS"$'\n' in
    *$'\n'"$DEVICE"$'\n'*) ;;
    *) die "device ${DEVICE} is offline (hdc list targets: $(printf '%s' "${TARGETS_OUTPUT:-empty}" | tr '\n' ' '))" ;;
  esac
fi

SHELL_CHECK="$("$HDC_BIN" -t "$DEVICE" shell echo nitro-ui-device-check 2>&1 | tr -d '\r' || true)"
case "$SHELL_CHECK" in
  *nitro-ui-device-check*) ;;
  *) die "device ${DEVICE} is listed by hdc but 'hdc -t ${DEVICE} shell' failed: $(printf '%s' "$SHELL_CHECK" | tr '\n' ' ')" ;;
esac

# --- Resolve the project directory and bundle name. ---
PROJECT_DIR="${APP_ROOT}/harmony"
if [ -f "${APP_ROOT}/.nitro/harmony/project.json" ]; then
  PROJECT_DIR="$(sed -n 's/.*"projectDirectory"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "${APP_ROOT}/.nitro/harmony/project.json" | head -n 1)"
  if [ -z "$PROJECT_DIR" ]; then PROJECT_DIR="${APP_ROOT}/harmony"; fi
fi
if [ -z "$BUNDLE" ] && [ -f "${APP_ROOT}/.nitro/harmony/build.json" ]; then
  BUNDLE="$(sed -n 's/.*"bundleName"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "${APP_ROOT}/.nitro/harmony/build.json" | head -n 1)"
fi
if [ -z "$BUNDLE" ] && [ -f "${PROJECT_DIR}/AppScope/app.json5" ]; then
  BUNDLE="$(sed -n 's/.*"bundleName"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "${PROJECT_DIR}/AppScope/app.json5" | head -n 1)"
fi
if [ -z "$BUNDLE" ]; then
  die "could not determine the bundle name; pass --bundle <name> or set NITRO_UI_HARMONY_BUNDLE_NAME"
fi

# --- Evidence directory: always recreated fresh. ---
if [ -z "$EVIDENCE_DIR" ]; then
  EVIDENCE_DIR="${APP_ROOT}/.nitro/harmony/dev-mode-check"
fi
case "$EVIDENCE_DIR" in
  ""|"/"|"."|"..") die "refusing to use '$EVIDENCE_DIR' as the evidence directory" ;;
esac
EVIDENCE_PARENT="$(dirname "$EVIDENCE_DIR")"
EVIDENCE_NAME="$(basename "$EVIDENCE_DIR")"
mkdir -p "$EVIDENCE_PARENT"
EVIDENCE_DIR="$(cd "$EVIDENCE_PARENT" && pwd)/${EVIDENCE_NAME}"
if [ "$EVIDENCE_DIR" = "/" ] || [ "$EVIDENCE_DIR" = "${HOME:-/}" ]; then
  die "refusing to clear '$EVIDENCE_DIR'"
fi
rm -rf "$EVIDENCE_DIR"
mkdir -p "$EVIDENCE_DIR"

cat > "${EVIDENCE_DIR}/run-info.txt" <<INFO
date: $(date -u '+%Y-%m-%dT%H:%M:%SZ')
device: ${DEVICE}
bundle: ${BUNDLE}
port: ${PORT}
app_root: ${APP_ROOT}
project_dir: ${PROJECT_DIR}
evidence_dir: ${EVIDENCE_DIR}
hdc: ${HDC_BIN}
skip_build: ${SKIP_BUILD}
deveco_home: ${DEVECO_HOME:-}
dev_server_url: http://localhost:${PORT}
INFO
cat > "${EVIDENCE_DIR}/preflight.txt" <<INFO
hdc list targets:
${TARGETS_OUTPUT}
selected target: ${DEVICE}
shell check: ${SHELL_CHECK}
INFO

# --- State and summary helpers. ---
STEP_NAMES=()
STEP_RESULTS=()
STEP_EVIDENCE=()
STEP_COUNT=0

STEP_PREFLIGHT="1. preflight (hdc, device online, shell)"
STEP_BUILD="2. build + install"
STEP_FORWARD="3. port forward (rport + fport ls)"
STEP_SERVER="4. dev server ready"
STEP_LAUNCH="5. launch app (aa start)"
STEP_TAP="6. launcher server tap (uitest)"
STEP_MARKERS="7. first load hilog markers"
STEP_SCREENSHOT="8. screenshot + layout dump"
STEP_STOP="9. stop dev server"
STEP_CACHE="10. cached fallback reload"

record_step() {
  STEP_NAMES[$STEP_COUNT]="$1"
  STEP_RESULTS[$STEP_COUNT]="$2"
  STEP_EVIDENCE[$STEP_COUNT]="$3"
  STEP_COUNT=$((STEP_COUNT + 1))
}

skip_steps() {
  local reason="$1"
  shift
  local name
  for name in "$@"; do
    record_step "$name" "SKIP" "$reason"
  done
}

print_summary() {
  local overall="PASS"
  local i=0
  while [ "$i" -lt "$STEP_COUNT" ]; do
    if [ "${STEP_RESULTS[$i]}" = "FAIL" ]; then overall="FAIL"; fi
    i=$((i + 1))
  done
  printf '\n=== dev mode device check summary ===\n'
  printf 'Device: %s  Bundle: %s  Port: %s\n' "$DEVICE" "$BUNDLE" "$PORT"
  printf 'Evidence: %s\n' "$EVIDENCE_DIR"
  printf '%-6s %-46s %s\n' "RESULT" "STEP" "EVIDENCE"
  i=0
  while [ "$i" -lt "$STEP_COUNT" ]; do
    printf '%-6s %-46s %s\n' "${STEP_RESULTS[$i]}" "${STEP_NAMES[$i]}" "${STEP_EVIDENCE[$i]}"
    i=$((i + 1))
  done
  printf '\nOVERALL: %s\n' "$overall"
}

finish() {
  local overall="PASS"
  local i=0
  while [ "$i" -lt "$STEP_COUNT" ]; do
    if [ "${STEP_RESULTS[$i]}" = "FAIL" ]; then overall="FAIL"; fi
    i=$((i + 1))
  done
  print_summary | tee "${EVIDENCE_DIR}/summary.txt"
  if [ "$overall" = "PASS" ]; then
    exit 0
  fi
  exit 1
}

record_step "$STEP_PREFLIGHT" "PASS" "preflight.txt, run-info.txt"

# --- Process and cleanup helpers. ---
DEV_SERVER_PID=""
RPORT_ADDED=0

kill_tree() {
  local signal="$1"
  local pid="$2"
  local child
  for child in $(pgrep -P "$pid" 2>/dev/null || true); do
    kill_tree "$signal" "$child"
  done
  kill "-${signal}" "$pid" 2>/dev/null || true
}

stop_dev_server() {
  local pid="${DEV_SERVER_PID:-}"
  local waited=0
  if [ -z "$pid" ]; then return 0; fi
  DEV_SERVER_PID=""
  kill_tree TERM "$pid"
  while kill -0 "$pid" 2>/dev/null && [ "$waited" -lt 50 ]; do
    sleep 0.1
    waited=$((waited + 1))
  done
  kill_tree KILL "$pid"
  wait "$pid" 2>/dev/null || true
}
cleanup() {
  stop_dev_server
  if [ "${RPORT_ADDED:-0}" = "1" ]; then
    "$HDC_BIN" -t "$DEVICE" fport rm "tcp:${PORT}" "tcp:${PORT}" >/dev/null 2>&1 || true
  fi
}
trap cleanup EXIT

capture_hilog() {
  local out="$1"
  "$HDC_BIN" -t "$DEVICE" shell hilog -x 2>/dev/null | tr -d '\r' | grep -E 'NitroUI/Harmony|NITRO_UI_HARMONY|NitroUI:' > "$out" || true
}

wait_for_log() {
  local pattern="$1"
  local timeout="$2"
  local log="$3"
  local waited=0
  while [ "$waited" -lt "$timeout" ]; do
    capture_hilog "$log"
    if grep -Fq -- "$pattern" "$log"; then return 0; fi
    sleep 1
    waited=$((waited + 1))
  done
  capture_hilog "$log"
  if grep -Fq -- "$pattern" "$log"; then return 0; fi
  return 1
}

wait_for_log_regex() {
  local pattern="$1"
  local timeout="$2"
  local log="$3"
  local waited=0
  while [ "$waited" -lt "$timeout" ]; do
    capture_hilog "$log"
    if grep -Eq -- "$pattern" "$log"; then return 0; fi
    sleep 1
    waited=$((waited + 1))
  done
  capture_hilog "$log"
  if grep -Eq -- "$pattern" "$log"; then return 0; fi
  return 1
}

launch_output_ok() {
  local file="$1"
  if grep -Eqi 'success' "$file" && ! grep -Eqi 'fail|error' "$file"; then
    return 0
  fi
  return 1
}

launch_app() {
  local tag="$1"
  "$HDC_BIN" -t "$DEVICE" shell "aa force-stop ${BUNDLE}" > "${EVIDENCE_DIR}/force-stop-${tag}.log" 2>&1 || true
  "$HDC_BIN" -t "$DEVICE" shell "hilog -r" > "${EVIDENCE_DIR}/hilog-clear-${tag}.log" 2>&1 || true
  if "$HDC_BIN" -t "$DEVICE" shell "aa start -a EntryAbility -b ${BUNDLE} --ps NitroUIDevServerURL http://localhost:${PORT}" > "${EVIDENCE_DIR}/launch-${tag}.txt" 2>&1; then
    return 0
  fi
  return 1
}

dump_layout() {
  local tag="$1"
  local remote="/data/local/tmp/nitro-ui-dev-${tag}.json"
  local local_file="${EVIDENCE_DIR}/layout-${tag}.json"
  local log="${EVIDENCE_DIR}/layout-${tag}-command.log"
  rm -f "$local_file"
  if ! "$HDC_BIN" -t "$DEVICE" shell "uitest dumpLayout -p ${remote}" > "$log" 2>&1; then
    return 1
  fi
  if ! "$HDC_BIN" -t "$DEVICE" file recv "$remote" "$local_file" >> "$log" 2>&1; then
    return 1
  fi
  if [ ! -s "$local_file" ]; then
    return 1
  fi
  "$HDC_BIN" -t "$DEVICE" shell "rm -f ${remote}" >/dev/null 2>&1 || true
  printf '%s\n' "$local_file"
}

launcher_tap_point() {
  local layout="$1"
  local needle="$2"
  LAYOUT_FILE="$layout" NEEDLE="$needle" bun -e '
    const fs = require("node:fs")
    const layout = JSON.parse(fs.readFileSync(process.env.LAYOUT_FILE, "utf8"))
    const needle = process.env.NEEDLE
    let found = null
    const visit = (value) => {
      if (found !== null || value === null || typeof value !== "object") return
      if (typeof value.text === "string" && typeof value.bounds === "string" &&
          value.text.split(/\r?\n/).some((line) => line.trim() === needle)) {
        const match = /\[(-?\d+),(-?\d+)\]\[(-?\d+),(-?\d+)\]/.exec(value.bounds)
        if (match !== null) {
          const x = Math.round((Number(match[1]) + Number(match[3])) / 2)
          const y = Math.round((Number(match[2]) + Number(match[4])) / 2)
          found = `${x} ${y}`
          return
        }
      }
      for (const child of Object.values(value)) visit(child)
    }
    visit(layout)
    if (found !== null) console.log(found)
  '
}

tap_last_server() {
  local phase="$1"
  local attempt=1
  local layout tap
  while [ "$attempt" -le 15 ]; do
    tap=""
    if [ -n "${NITRO_UI_DEVICE_TAP:-}" ]; then
      tap="$NITRO_UI_DEVICE_TAP"
    elif layout="$(dump_layout "launcher-${phase}")" && [ -s "$layout" ]; then
      tap="$(launcher_tap_point "$layout" "http://localhost:${PORT}" 2>>"${EVIDENCE_DIR}/layout-parse.log" || true)"
    fi
    if [ -n "$tap" ]; then
      if "$HDC_BIN" -t "$DEVICE" shell "uitest uiInput click ${tap}" > "${EVIDENCE_DIR}/tap-${phase}.log" 2>&1; then
        printf 'tapped http://localhost:%s at %s (attempt %s)\n' "$PORT" "$tap" "$attempt"
        return 0
      fi
    fi
    sleep 1
    attempt=$((attempt + 1))
  done
  printf 'could not find or tap the http://localhost:%s row in the launcher layout\n' "$PORT"
  return 1
}

take_screenshot() {
  local tag="$1"
  local remote="/data/local/tmp/nitro-ui-dev-${tag}.jpeg"
  local local_file="${EVIDENCE_DIR}/screenshot-${tag}.jpeg"
  local log="${EVIDENCE_DIR}/screenshot-${tag}.log"
  rm -f "$local_file"
  if ! "$HDC_BIN" -t "$DEVICE" shell "snapshot_display -f ${remote}" > "$log" 2>&1; then
    return 1
  fi
  if ! "$HDC_BIN" -t "$DEVICE" file recv "$remote" "$local_file" >> "$log" 2>&1; then
    return 1
  fi
  if [ ! -s "$local_file" ]; then
    return 1
  fi
  "$HDC_BIN" -t "$DEVICE" shell "rm -f ${remote}" >/dev/null 2>&1 || true
  return 0
}

# --- Step 2: optional build and install. ---
if [ "$SKIP_BUILD" -eq 1 ]; then
  record_step "$STEP_BUILD" "SKIP" "--skip-build"
else
  BUILD_RC=0
  (
    cd "$APP_ROOT" && \
      NITRO_UI_HARMONY_BUNDLE_NAME="$BUNDLE" \
      NITRO_UI_HARMONY_JOBS=2 \
      bun run "${REPO}/packages/nitro-ui-cli/src/cli.ts" harmony build --root "$APP_ROOT"
  ) > "${EVIDENCE_DIR}/build.log" 2>&1 || BUILD_RC=$?
  if [ "$BUILD_RC" -ne 0 ]; then
    record_step "$STEP_BUILD" "FAIL" "build.log"
    printf 'ERROR: build failed with status %s; see %s/build.log\n' "$BUILD_RC" "$EVIDENCE_DIR" >&2
    skip_steps "build failed" "$STEP_FORWARD" "$STEP_SERVER" "$STEP_LAUNCH" "$STEP_TAP" "$STEP_MARKERS" "$STEP_SCREENSHOT" "$STEP_STOP" "$STEP_CACHE"
    finish
  fi
  HAP="$(sed -n 's/^Built .*: \(.*\) (signed)$/\1/p' "${EVIDENCE_DIR}/build.log" | tail -n 1)"
  if [ -z "$HAP" ]; then
    HAP="${PROJECT_DIR}/entry/build/default/outputs/default/entry-default-signed.hap"
  fi
  if [ ! -f "$HAP" ]; then
    record_step "$STEP_BUILD" "FAIL" "build.log"
    printf 'ERROR: no signed HAP at %s; add harmony/signing.local.json and rebuild\n' "$HAP" >&2
    skip_steps "no signed HAP" "$STEP_FORWARD" "$STEP_SERVER" "$STEP_LAUNCH" "$STEP_TAP" "$STEP_MARKERS" "$STEP_SCREENSHOT" "$STEP_STOP" "$STEP_CACHE"
    finish
  fi
  INSTALL_RC=0
  "$HDC_BIN" -t "$DEVICE" install -r "$HAP" > "${EVIDENCE_DIR}/install.log" 2>&1 || INSTALL_RC=$?
  if [ "$INSTALL_RC" -ne 0 ] || ! launch_output_ok "${EVIDENCE_DIR}/install.log"; then
    record_step "$STEP_BUILD" "FAIL" "build.log, install.log"
    printf 'ERROR: install of %s failed with status %s; see %s/install.log\n' "$HAP" "$INSTALL_RC" "$EVIDENCE_DIR" >&2
    skip_steps "install failed" "$STEP_FORWARD" "$STEP_SERVER" "$STEP_LAUNCH" "$STEP_TAP" "$STEP_MARKERS" "$STEP_SCREENSHOT" "$STEP_STOP" "$STEP_CACHE"
    finish
  fi
  record_step "$STEP_BUILD" "PASS" "build.log, install.log"
fi

# --- Step 3: reverse port forwarding from the device to the host. ---
RPORT_RC=0
"$HDC_BIN" -t "$DEVICE" rport "tcp:${PORT}" "tcp:${PORT}" > "${EVIDENCE_DIR}/rport.txt" 2>&1 || RPORT_RC=$?
"$HDC_BIN" -t "$DEVICE" fport ls > "${EVIDENCE_DIR}/fport-ls.txt" 2>&1 || true
if [ "$RPORT_RC" -eq 0 ] && \
  ! grep -Eqi '\[fail\]|fail|error|not support' "${EVIDENCE_DIR}/rport.txt" && \
  grep -Fq "tcp:${PORT}" "${EVIDENCE_DIR}/fport-ls.txt"; then
  RPORT_ADDED=1
  record_step "$STEP_FORWARD" "PASS" "rport.txt, fport-ls.txt"
else
  record_step "$STEP_FORWARD" "FAIL" "rport.txt, fport-ls.txt"
  printf 'ERROR: hdc rport tcp:%s tcp:%s failed; see %s/rport.txt and fport-ls.txt\n' "$PORT" "$PORT" "$EVIDENCE_DIR" >&2
  skip_steps "port forward failed" "$STEP_SERVER" "$STEP_LAUNCH" "$STEP_TAP" "$STEP_MARKERS" "$STEP_SCREENSHOT" "$STEP_STOP" "$STEP_CACHE"
  finish
fi

# --- Step 4: host dev server. ---
NITRO_DEV_SERVER_URL="http://localhost:${PORT}" \
  bun run "${REPO}/packages/nitro-ui-cli/src/cli.ts" start --root "$APP_ROOT" --platform harmony \
  < /dev/null > "${EVIDENCE_DIR}/dev-server.log" 2>&1 &
DEV_SERVER_PID=$!
disown "$DEV_SERVER_PID" 2>/dev/null || true

SERVER_READY=0
WAITED=0
while [ "$WAITED" -lt 60 ]; do
  if ! kill -0 "$DEV_SERVER_PID" 2>/dev/null; then
    break
  fi
  HTTP_CODE="$(curl -s -o /dev/null -w '%{http_code}' --max-time 2 "http://localhost:${PORT}/client.js" 2>/dev/null || true)"
  if [ "$HTTP_CODE" = "200" ]; then
    SERVER_READY=1
    break
  fi
  sleep 1
  WAITED=$((WAITED + 1))
done
printf 'GET http://localhost:%s/client.js -> %s\n' "$PORT" "${HTTP_CODE:-no response}" > "${EVIDENCE_DIR}/dev-server-ready.txt"
if [ "$SERVER_READY" -ne 1 ]; then
  record_step "$STEP_SERVER" "FAIL" "dev-server.log, dev-server-ready.txt"
  printf 'ERROR: dev server did not become ready on port %s; see %s/dev-server.log\n' "$PORT" "$EVIDENCE_DIR" >&2
  stop_dev_server
  skip_steps "dev server not ready" "$STEP_LAUNCH" "$STEP_TAP" "$STEP_MARKERS" "$STEP_SCREENSHOT" "$STEP_STOP" "$STEP_CACHE"
  finish
fi
record_step "$STEP_SERVER" "PASS" "dev-server.log, dev-server-ready.txt"

# --- Step 5: launch the app into dev mode. ---
if launch_app first && launch_output_ok "${EVIDENCE_DIR}/launch-first.txt"; then
  record_step "$STEP_LAUNCH" "PASS" "launch-first.txt, force-stop-first.log, hilog-clear-first.log"
else
  record_step "$STEP_LAUNCH" "FAIL" "launch-first.txt"
  printf 'ERROR: aa start with NitroUIDevServerURL did not report success; see %s/launch-first.txt\n' "$EVIDENCE_DIR" >&2
  stop_dev_server
  skip_steps "app launch failed" "$STEP_TAP" "$STEP_MARKERS" "$STEP_SCREENSHOT" "$STEP_STOP" "$STEP_CACHE"
  finish
fi

# --- Step 6: wait for the launcher and tap its Last server row. ---
ENTERED_FIRST=0
if wait_for_log "dev: entering dev mode" 20 "${EVIDENCE_DIR}/hilog-entering-first.txt"; then
  ENTERED_FIRST=1
fi
TAP_OUT=""
if [ "$ENTERED_FIRST" -eq 1 ] && TAP_OUT="$(tap_last_server first 2>&1)"; then
  printf '%s\n' "$TAP_OUT" > "${EVIDENCE_DIR}/tap-first.txt"
  record_step "$STEP_TAP" "PASS" "tap-first.txt, layout-launcher-first.json"
else
  if [ "$ENTERED_FIRST" -ne 1 ]; then
    TAP_OUT="dev: entering dev mode marker was not observed within 20s"
  fi
  printf '%s\n' "$TAP_OUT" > "${EVIDENCE_DIR}/tap-first.txt"
  record_step "$STEP_TAP" "FAIL" "tap-first.txt, layout-launcher-first.json"
fi

# --- Step 7: first load markers (server bundle, cached=0). ---
FIRST_LOAD_OK=0
FIRST_REASON=""
if wait_for_log_regex "dev: app bundle loaded from .*\(cached=0\)" 60 "${EVIDENCE_DIR}/hilog-first.txt"; then
  MISSING=""
  for marker in \
    "dev: entering dev mode" \
    "dev: loading" \
    "dev: evaluating client.js" \
    "dev: evaluating app.js" \
    "dev: app bundle loaded from"; do
    if ! grep -Fq -- "$marker" "${EVIDENCE_DIR}/hilog-first.txt"; then
      MISSING="${MISSING}${marker}; "
    fi
  done
  if ! grep -Eq "dev: app bundle loaded from .*\(cached=0\)" "${EVIDENCE_DIR}/hilog-first.txt"; then
    MISSING="${MISSING}dev: app bundle loaded from ... (cached=0); "
  fi
  if [ -z "$MISSING" ]; then
    FIRST_LOAD_OK=1
    record_step "$STEP_MARKERS" "PASS" "hilog-first.txt"
  else
    FIRST_REASON="missing markers: ${MISSING}"
    record_step "$STEP_MARKERS" "FAIL" "hilog-first.txt"
  fi
else
  capture_hilog "${EVIDENCE_DIR}/hilog-first.txt"
  FIRST_REASON="dev: app bundle loaded from ... (cached=0) was not observed within 60s"
  record_step "$STEP_MARKERS" "FAIL" "hilog-first.txt"
fi
if [ -n "$FIRST_REASON" ]; then
  printf '%s\n' "$FIRST_REASON" > "${EVIDENCE_DIR}/first-load-missing.txt"
  printf 'ERROR: first load markers: %s\n' "$FIRST_REASON" >&2
fi

# --- Step 8: screenshot and layout dump after the dev app loaded. ---
sleep 2
SHOT_OK=0
if take_screenshot first; then SHOT_OK=1; fi
LAYOUT_FIRST=""
if LAYOUT_FIRST="$(dump_layout app-first)"; then :; else LAYOUT_FIRST=""; fi
if [ "$SHOT_OK" -eq 1 ] && [ -n "$LAYOUT_FIRST" ] && [ -s "$LAYOUT_FIRST" ]; then
  record_step "$STEP_SCREENSHOT" "PASS" "screenshot-first.jpeg, layout-app-first.json"
else
  record_step "$STEP_SCREENSHOT" "FAIL" "screenshot-first.jpeg, layout-app-first.json"
fi

# --- Step 9: stop the dev server. ---
stop_dev_server
sleep 1
STOP_CODE="$(curl -s -o /dev/null -w '%{http_code}' --max-time 2 "http://localhost:${PORT}/client.js" 2>/dev/null || true)"
printf 'GET http://localhost:%s/client.js after stop -> %s\n' "$PORT" "${STOP_CODE:-no response}" > "${EVIDENCE_DIR}/dev-server-stop.txt"
if [ "$STOP_CODE" != "200" ]; then
  record_step "$STEP_STOP" "PASS" "dev-server-stop.txt, dev-server.log"
  STOP_OK=1
else
  record_step "$STEP_STOP" "FAIL" "dev-server-stop.txt, dev-server.log"
  STOP_OK=0
fi

# --- Step 10: relaunch with the server stopped and verify the cached fallback. ---
if [ "$FIRST_LOAD_OK" -ne 1 ]; then
  record_step "$STEP_CACHE" "SKIP" "first load did not complete"
elif [ "$STOP_OK" -ne 1 ]; then
  record_step "$STEP_CACHE" "SKIP" "dev server did not stop"
else
  CACHE_OK=0
  if launch_app second && launch_output_ok "${EVIDENCE_DIR}/launch-second.txt"; then
    ENTERED_SECOND=0
    if wait_for_log "dev: entering dev mode" 20 "${EVIDENCE_DIR}/hilog-entering-second.txt"; then
      ENTERED_SECOND=1
    fi
    TAP_OUT_SECOND=""
    if [ "$ENTERED_SECOND" -eq 1 ] && TAP_OUT_SECOND="$(tap_last_server second 2>&1)"; then
      printf '%s\n' "$TAP_OUT_SECOND" > "${EVIDENCE_DIR}/tap-second.txt"
    else
      if [ "$ENTERED_SECOND" -ne 1 ]; then
        TAP_OUT_SECOND="dev: entering dev mode marker was not observed within 20s"
      fi
      printf '%s\n' "$TAP_OUT_SECOND" > "${EVIDENCE_DIR}/tap-second.txt"
    fi
  fi
  if wait_for_log_regex "dev: app bundle loaded from .*\(cached=1\)" 30 "${EVIDENCE_DIR}/hilog-second.txt"; then
    if grep -Fq "dev: app bundle loaded from" "${EVIDENCE_DIR}/hilog-second.txt" && \
      grep -Eq "dev: app bundle loaded from .*\(cached=1\)" "${EVIDENCE_DIR}/hilog-second.txt"; then
      CACHE_OK=1
    fi
  else
    capture_hilog "${EVIDENCE_DIR}/hilog-second.txt"
  fi
  sleep 1
  take_screenshot second || true
  dump_layout app-second >/dev/null 2>&1 || true
  if [ "$CACHE_OK" -eq 1 ]; then
    record_step "$STEP_CACHE" "PASS" "hilog-second.txt, launch-second.txt, screenshot-second.jpeg"
  else
    record_step "$STEP_CACHE" "FAIL" "hilog-second.txt, launch-second.txt"
    printf 'ERROR: cached fallback marker (cached=1) was not observed; see %s/hilog-second.txt\n' "$EVIDENCE_DIR" >&2
  fi
fi

finish
