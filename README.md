# TDU-nx

Unofficial **Nintendo Switch** port of *Test Drive Unlimited* (PC, MC 1.66A),
built on top of the [OpenTDU](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited)
source port.

> **Work in progress.** Current state: boots to the game, plays the intro
> video and reaches the login screen (CD-key dialog, touch input, soft
> keyboard). Not playable yet.

## Credits & legal

- **OpenTDU** — the community source port this project builds on
  (<https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited>).
  This is an independent fork; it is **not** affiliated with, endorsed by
  or supported by the OpenTDU team.
- Test Drive Unlimited is a trademark of its respective owners (Atari /
  Eden Games). This project is a non-commercial fan port.
- **No game assets are included.** You need your own legal copy of Test
  Drive Unlimited (PC, MC 1.66A) — the game reads its data files from the
  SD card.
- Vendored third-party code keeps its own licenses (`third_party/`).

## Requirements

- A modded Switch 1 running Atmosphère (launch in title takeover for a
  3+ GB heap).
- Your TDU 1.66A installation copied to the SD card (see layout below).
- For building: Docker Desktop — see [BUILD.md](BUILD.md).

## SD card layout

```
sdmc:/switch/tdu-nx.nro                              (this project's build)
sdmc:/switch/tdu-nx/                                 (whole TDU install, your files)
sdmc:/switch/tdu-nx/opentdu_data/shader_cache.bin    (prebuilt shader cache)
sdmc:/switch/tdu-nx/boot.log  crash.log              (written by the app)
```

## Building

See [BUILD.md](BUILD.md) — the whole toolchain runs inside a Docker image;
nothing is installed on the host.

## Switch-specific pieces

- `source/switch/` — libnx entry point (`entry_point.cpp`), POSIX shims
  (`posix_compat.cpp`: pipe() over loopback UDP, crash handler writing a
  raw-fs `crash.log`), `switch_dbg.h` (direct nxlink debug channel).
- Renderer: Mesa **NVK** (Vulkan) linked statically as `libvulkan.a`
  (`nvk-sdk/`, built from the `mesa-switch` fork) — no loader on Horizon.
- Window/surface/audio: **SDL3** fork with the Switch video driver + Vulkan
  surface (`third_party/SDL`, vendored), `SDL_HINT_TOUCH_MOUSE_EVENTS=1`
  so touch drives the flash UI pointer.
- The original OpenTDU docs remain in `README-OpenTDU.md`.
