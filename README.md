# TDU-nx

Unofficial **Nintendo Switch** port of *Test Drive Unlimited* (PC, MC 1.66A),
built on top of the [OpenTDU](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited)
source port.

This is a **native AArch64 port** — the game is recompiled from the OpenTDU
C++17 source tree for Horizon OS and rendered with Vulkan (NVK). It is not
an emulator and requires no x86 translation at runtime.

> **Status: playable in FreeRide.** The game boots, plays the intro bumpers,
> reaches the main menu (with touch input and the Switch software keyboard),
> and can be driven in FreeRide with a controller (20–30 fps on Switch 1).
> See [Known limitations](#known-limitations).

## Features

- Native Switch build (`tdu-nx.nro`) — devkitA64/libnx toolchain,
  NVK Vulkan driver linked statically, vendored SDL3 with a Horizon
  video/audio driver.
- Full game data support: reads your TDU 1.66A installation from the SD card
  (banks, flash UI, videos, audio, cars, world sectors).
- Controller input (Switch controller mapped to the driving controls via the
  OpenTDU `Gamepad` input template) and touch-screen input for the Flash UI.
- Switch software keyboard (`swkbd`) for text fields.
- Save games: uses the standard TDU `ProfileList.dat` + per-profile folders;
  PC save files can be copied to the console.

## Requirements

- A modded **Switch 1** with Atmosphère (launch the NRO in **title takeover**
  for a 3+ GB heap).
- Your own legal copy of **Test Drive Unlimited (PC, MC 1.66A)** copied to the
  SD card.
- For building: Docker Desktop — see [BUILD.md](BUILD.md).

## SD card layout

```
sdmc:/switch/tdu-nx.nro                                  the build output
sdmc:/switch/tdu-nx/                                     TDU 1.66A install (your files)
sdmc:/switch/tdu-nx/opentdu_data/shader_cache.bin        prebuilt shader cache
sdmc:/switch/tdu-nx/opentdu_data/controllers/default_gamepad.ini
sdmc:/switch/tdu-nx/Test Drive Unlimited/savegame/       profiles and saves
    ProfileList.dat
    <profileName>/                                        per-profile save data
sdmc:/switch/tdu-nx/boot.log  crash.log                   written by the app
```

## Running

1. Copy the files above to the SD card (see [BUILD.md](BUILD.md) for details).
2. Launch `sdmc:/switch/tdu-nx.nro` from the Homebrew Menu in **title takeover**
   mode (hold R on a game/icon while launching hbmenu).
3. The game plays the intro videos and opens the main menu.

> **Note:** The main menu's *New Game* path (the intro cinematic / tutorial)
> is not working yet. To play now, start **FreeRide** directly from a command
> line override, e.g. with a profile:
>
> ```
> nxlink --args "-gm 1 -profile <profileName>" tdu-nx.nro
> ```
>
> `./scripts/push.sh` supports this via `PUSH_ARGS`, e.g.
> `PUSH_ARGS="-gm 1 -profile default" ./scripts/push.sh`.
> `-gm` values come from the OpenTDU game-mode list (`1` = FreeRide,
> `11` = Living, …). Without a profile, omit `-profile`.

### Controls (Switch controller)

| Action | Button |
|--------|--------|
| Accelerate | ZR (right trigger) |
| Brake / reverse | ZL (left trigger) |
| Steer | Left stick (or D-pad) |
| Handbrake | A (south face button) |
| Gear up / down | RB / LB |
| Camera | Y (north face button) |
| Look back | B (east face button) |
| Horn | L3 (left stick click) |
| Map | Minus (Back) |
| Pause menu | Plus (Start) |
| Head look | Right stick |
| Touch | drives the Flash UI pointer |

Face buttons follow SDL's XInput-style positions: south = A (Switch B),
east = B (Switch A), west = X (Switch Y), north = Y (Switch X).

The bindings come from `opentdu_data/controllers/default_gamepad.ini` (the
OpenTDU `Gamepad` template) and can be adjusted there.

### In-game debug overlay

Hold **L3 + R3** (both stick clicks) for ~0.35 s — or press **F1** — to open
a controller-driven overlay. Navigate with the D-pad / left stick, **A** to
select, **B** (or Resume) to close. It pauses the game while open (toggleable)
and offers:

- **Switch game mode** (FreeRide, Garage, Living, …)
- **Freeze time** (F2), **Game mode debug tools** (F3), **Full debug menu** (F11)
- **Reapply input template** (re-runs the gamepad binding)

The keyboard shortcuts (F1/F2/F3/F11) still work when a keyboard is attached.

## Building

See [BUILD.md](BUILD.md) — the whole toolchain runs inside a Docker image;
nothing is installed on the host.

```bash
./scripts/build.sh        # -> build/bin/tdu-nx.nro
./scripts/push.sh         # push to a Switch in netloader (hbmenu B → Y)
```

## Known limitations

- **New Game → intro** hangs (world sector streaming stalls in `GMIntro`).
  Use the FreeRide game-mode override (see above) to play.
- Some Flash UI colours are off (highlight amber is over-saturated).
- Touch input stops responding after closing the Switch software keyboard.
- Some audio banks are missing (`CarVSTConfig.xmb`) — some cars are silent.
- Performance varies (≈20–30 fps in FreeRide; first world load is slow as
  sectors/banks stream from the SD card).

## Project layout

| Path | Role |
|------|------|
| `source/` | OpenTDU engine (core, render, flash, game, world, physics, audio, …) |
| `source/switch/` | Switch platform glue — libnx entry point, POSIX shims, debug channel |
| `third_party/SDL` | vendored SDL3 fork (Switch video/audio/Vulkan surface) |
| `third_party/` | other vendored dependencies (Jolt, binkdec, …) |
| `nvk-sdk/` | NVK Vulkan driver (`libvulkan.a` + headers, not in git) |
| `resources/` | shaders, controller templates, tools data |
| `scripts/` | `build.sh`, `push.sh`, `lan-relay.py`, in-container build |
| `docker/` | build container image |
| `docs/switch/` | Switch port state and plan notes |
| `tools/` | asset extractor, shader packer, … (host-only) |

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
- The original OpenTDU docs remain in [README-OpenTDU.md](README-OpenTDU.md).
