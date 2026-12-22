#!/usr/bin/env bash
# Check the HarmonyOS dev server HTTP and WebSocket routes on the host.
#
# Starts the example dev server on a free local port and asserts:
# - GET /client.js -> 200 JavaScript with the dev client markers
# - GET /app.js?platform=harmony -> 200 JavaScript with the HarmonyOS bundle
# - GET /app.js (no platform) -> 400 asking for ?platform=harmony
# - GET /hmr?platform=harmony -> 101 upgrade and a Connected frame
# - POST /symbolicate -> 200 JSON with a message and frames array
#
# Usage:
#   packages/nitro-ui-cli/harmony/scripts/dev-server-routes-check.sh

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec bun run "${HERE}/dev-server-routes-check.ts"
