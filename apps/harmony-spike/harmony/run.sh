#!/usr/bin/env bash
#
# Installs and starts the spike on a device, then prints the log lines of this app.
#
# Usage:
#   run.sh [serial]
#
# The device has to be unlocked. HarmonyOS refuses to start an ability while the screen
# is locked (error 10106102), and the screen locks itself after a very short timeout on
# some builds. Wake it up with `hdc shell power-shell wakeup` and unlock it before
# running this script.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HDC="${HDC:-hdc}"
SERIAL="${1:-}"
BUNDLE="com.actions.utils"
ABILITY="EntryAbility"
MARKER="NITRO_UI_HARMONY_SPIKE"
HAP="${HERE}/entry/build/default/outputs/default/entry-default-signed.hap"

log() { printf '\033[1m[harmony-spike]\033[0m %s\n' "$*"; }
fail() { printf '\033[1;31m[harmony-spike] %s\033[0m\n' "$*" >&2; exit 1; }

[ -f "${HAP}" ] || fail "missing ${HAP}. Run build.sh first."

if [ -n "${SERIAL}" ]; then
  HDC_COMMAND=("${HDC}" -t "${SERIAL}")
else
  HDC_COMMAND=("${HDC}")
fi

log "Checking that the device is connected"
"${HDC_COMMAND[@]}" list targets || fail "no device"

log "Removing a previously installed build of this app"
"${HDC_COMMAND[@]}" uninstall "${BUNDLE}" >/dev/null 2>&1 || true

log "Installing ${HAP}"
"${HDC_COMMAND[@]}" install "${HAP}" | tail -1

log "Starting ${ABILITY}"
"${HDC_COMMAND[@]}" shell "hilog -r" >/dev/null 2>&1 || true
"${HDC_COMMAND[@]}" shell "aa start -a ${ABILITY} -b ${BUNDLE}" | head -1

sleep 6
log "Log lines of this app:"
"${HDC_COMMAND[@]}" shell "hilog -x" >/tmp/nitro-ui-harmony-spike.log 2>&1 &
LOG_PID=$!
sleep 20
kill "${LOG_PID}" 2>/dev/null || true
grep -E "${MARKER}|/NitroHermes:" /tmp/nitro-ui-harmony-spike.log || log "no log lines found yet"
