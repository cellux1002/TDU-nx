#!/usr/bin/env bash
# TDU-nx — push build/bin/tdu-nx.nro to the Switch via nxlink (netloader).
#
# Put the Switch in netloader first: hbmenu -> B -> Y ("waiting for nxlink").
#
#   scripts/push.sh [switch-ip] [--no-stdio]     (default 192.168.0.28)
#
# Docker Desktop's default network cannot reach the LAN (and its "host
# networking" option needs a Docker account sign-in), so push.sh starts a
# small TCP relay on the Mac (python3, stdlib):
#
#   container --host.docker.internal:28280--> relay -> Switch:28280
#
# The Switch sees the Mac's IP as the nxlink host and connects back to
# Mac:28771 (published into the container) for the live log (nxlink -s).
# If the stdio stream does not connect, try:  scripts/push.sh --no-stdio
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DOCKER="${DOCKER:-docker}"
IMAGE="${IMAGE:-tdu-nx-build}"

SWITCH_IP="${SWITCH_IP:-192.168.0.28}"
STDIO=1
for arg in "$@"; do
  case "$arg" in
    --no-stdio) STDIO=0 ;;
    *) SWITCH_IP="$arg" ;;
  esac
done

# TCP relay on the Mac: 0.0.0.0:28280 -> <switch>:28280
python3 "$ROOT/scripts/lan-relay.py" 28280 "$SWITCH_IP" 28280 &
RELAY_PID=$!
trap 'kill $RELAY_PID 2>/dev/null || true' EXIT
sleep 0.3

ARGS_OPT=""
if [ -n "${PUSH_ARGS:-}" ]; then
  ARGS_OPT="--args"
fi

if [ "$STDIO" = 1 ]; then
  "$DOCKER" run --rm -p 28771:28771 \
      -v "$ROOT":/src -w /src/build/bin \
      "$IMAGE" \
      nxlink -a host.docker.internal -s $ARGS_OPT ${PUSH_ARGS:+"$PUSH_ARGS"} tdu-nx.nro
else
  "$DOCKER" run --rm \
      -v "$ROOT":/src -w /src/build/bin \
      "$IMAGE" \
      nxlink -a host.docker.internal $ARGS_OPT ${PUSH_ARGS:+"$PUSH_ARGS"} tdu-nx.nro
fi
