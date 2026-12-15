#!/usr/bin/env bash
# TDU-nx — build the Switch NRO inside the devkitA64 container.
#
# Requirements on the host: Docker (Docker Desktop on macOS/Windows).
# Nothing else is installed on the host — the toolchain lives in the image.
#
#   scripts/build.sh
#
# Result: build/bin/tdu-nx.nro
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

DOCKER="${DOCKER:-docker}"
IMAGE="${IMAGE:-tdu-nx-build}"

# Build (or reuse) the toolchain image.
"$DOCKER" build -q -t "$IMAGE" -f docker/Dockerfile .

"$DOCKER" run --rm \
    -v "$ROOT":/src -w /src \
    "$IMAGE" \
    bash /src/scripts/in-container-build.sh
