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

# NACP title version — keep in sync with TDU_NX_VERSION in
# source/tdu_instance.cpp (shown in-game as "TDU-nx v0.2.1").
TDU_NX_NACP_VERSION="0.2.1"

cd build/bin
nacptool --create "TDU-nx" "cellux1002" "$TDU_NX_NACP_VERSION" tdu-nx.nacp
elf2nro tdu-nx.elf tdu-nx.nro --nacp=tdu-nx.nacp \
    --icon=/src/resources/switch/icon.jpg

echo "==> build/bin/tdu-nx.nro"
ls -l tdu-nx.nro
