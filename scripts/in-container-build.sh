#!/usr/bin/env bash
# Runs INSIDE the devkitA64 container — see scripts/build.sh.
set -euo pipefail

cd /src

cmake -S . -B build-switch -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DOTDU_SWITCH=ON \
    -DOTDU_GFX_API=OTDU_VULKAN \
    -DOTDU_NVK_SDK=/src/nvk-sdk

ninja -C build-switch -j "${NINJA_JOBS:-$(nproc)}" opentdu

cd build/bin
nacptool --create "TDU-nx" "cellux1002" "0.2.0" tdu-nx.nacp
elf2nro tdu-nx.elf tdu-nx.nro --nacp=tdu-nx.nacp

echo "==> build/bin/tdu-nx.nro"
ls -l tdu-nx.nro
