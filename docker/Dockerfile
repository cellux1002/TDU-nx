# TDU-nx build container — devkitA64 toolchain + cmake/ninja.
#
# Everything the Switch build needs lives inside this image, so the host
# stays clean (no /opt/devkitpro, no brew packages): delete the image and
# nothing is left behind.
#
#   docker build -t tdu-nx-build -f docker/Dockerfile .
FROM devkitpro/devkita64:latest

RUN apt-get update \
    && apt-get install -y --no-install-recommends cmake ninja-build python3 \
    && rm -rf /var/lib/apt/lists/*
