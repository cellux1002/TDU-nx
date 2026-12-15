#!/usr/bin/env bash
# TDU-nx — push build/bin/tdu-nx.nro to the Switch via nxlink (netloader).
#
# Put the Switch in netloader first: hbmenu -> B -> Y ("waiting for nxlink").
#
#   scripts/push.sh [switch-ip] [--no-stdio]     (default 192.168.0.28)
#
# No host networking needed: the container runs in the default Docker network,
# reaches the Switch on the LAN (outbound), and the stdio port 28771 is
# published back to the Mac for the Switch's reverse connection (nxlink -s).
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

if [ "$STDIO" = 1 ]; then
  "$DOCKER" run --rm -p 28771:28771 \
      -v "$ROOT":/src -w /src/build/bin \
      "$IMAGE" \
      nxlink -a "$SWITCH_IP" -s tdu-nx.nro
else
  "$DOCKER" run --rm \
      -v "$ROOT":/src -w /src/build/bin \
      "$IMAGE" \
      nxlink -a "$SWITCH_IP" tdu-nx.nro
fi
