#!/usr/bin/env bash
# TDU-nx — push build/bin/tdu-nx.nro to the Switch via nxlink (netloader).
#
# Put the Switch in netloader first: hbmenu -> B -> Y ("waiting for nxlink").
#
#   scripts/push.sh [switch-ip]        (default 192.168.0.28)
#
# On Docker Desktop, enable  Settings > Resources > Network > Enable host
# networking  once, so the container can reach the Switch on the LAN.
# The live log stream (nxlink -s) is printed to this terminal.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SWITCH_IP="${1:-${SWITCH_IP:-192.168.0.28}}"
DOCKER="${DOCKER:-docker}"
IMAGE="${IMAGE:-tdu-nx-build}"

"$DOCKER" run --rm --net=host \
    -v "$ROOT":/src -w /src/build/bin \
    "$IMAGE" \
    nxlink -a "$SWITCH_IP" -s tdu-nx.nro
