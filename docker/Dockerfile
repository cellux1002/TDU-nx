# TDU-nx build container — devkitA64 toolchain + cmake/ninja.
#
# Everything the Switch build needs lives inside this image, so the host
# stays clean (no /opt/devkitpro, no brew packages): delete the image and
# nothing is left behind.
#
#   docker build -t tdu-nx-build -f docker/Dockerfile .
FROM devkitpro/devkita64:latest

RUN apt-get update \
    && apt-get install -y --no-install-recommends cmake ninja-build python3 python3-cairosvg \
    && rm -rf /var/lib/apt/lists/*

# Horizon has no -lrt / -ldl / -lutil and devkitPro ships none; a few link
# lines still reference them (SDL3 / Rust-std heritage). Provide empty stub
# archives, same as the original WSL setup (mesa_prep_root.sh).
RUN cd /tmp \
    && echo 'void __stub_lib(void) {}' > stub.c \
    && /opt/devkitpro/devkitA64/bin/aarch64-none-elf-gcc -c stub.c -o stub.o \
    && for L in dl rt util; do \
         /opt/devkitpro/devkitA64/bin/aarch64-none-elf-ar rcs \
           /opt/devkitpro/portlibs/switch/lib/lib$L.a stub.o; \
       done
