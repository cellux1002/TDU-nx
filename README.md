<div align="center">

# TDU-nx

**Test Drive Unlimited on the Nintendo Switch — native AArch64 port**

[![Platform](https://img.shields.io/badge/platform-Nintendo%20Switch%201-e60012?style=flat-square&logo=nintendoswitch&logoColor=white)](#requirements)
[![Status](https://img.shields.io/badge/status-playable-2ea44f?style=flat-square)](#status)
[![Version](https://img.shields.io/badge/version-v0.1-1f6feb?style=flat-square)](#status)
[![Graphics](https://img.shields.io/badge/graphics-Vulkan%20NVK-5c2d91?style=flat-square&logo=vulkan&logoColor=white)](#how-it-works)

</div>

> An unofficial, non-commercial fan port of *Test Drive Unlimited* (PC, MC 1.66A),
> built on top of the [OpenTDU](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited)
> source port. **Not** an emulator: the game is recompiled from the OpenTDU C++17
> source tree for Horizon OS (devkitA64 / libnx) and rendered with Vulkan (NVK).
> No x86 translation happens at runtime.

---

## Status

> **Playable — New Game works end to end**
>
> - Boots, plays the intro videos, opens the main menu (touch + `swkbd` work)
> - **New Game**: intro cinematics → character select → tutorial → shop /
>   house / car → first race → home screen — everything renders, interiors included
> - **FreeRide** drives with the Switch controller at ~20–30 fps on Switch 1
> - Saves: standard TDU `ProfileList.dat` + per-profile folders (PC saves can be
>   copied over)

---

## Features

- Native Switch NRO (`tdu-nx.nro`) — devkitA64 toolchain, libnx, statically
  linked **NVK** Vulkan driver
- Vendored SDL3 fork with Horizon video/audio/Vulkan-surface drivers
- Reads your own TDU 1.66A install from the SD card (banks, Flash UI, videos,
  audio, cars, world)
- Switch controller mapped to driving controls (OpenTDU `Gamepad` template) +
  touch input for the Flash UI
- Switch software keyboard (`swkbd`) for text fields
- Controller-driven in-game debug overlay (hold **L3+R3**)
- Detailed on-device logging over nxlink

---

## Requirements

- A modded **Nintendo Switch 1** with Atmosphère — launch the NRO in
  **title takeover** (hold **R** while launching hbmenu) for a 3+ GB heap.
- Your own legal copy of **Test Drive Unlimited (PC, MC 1.66A)** copied to the SD card.
- To build: **Docker Desktop** — see [BUILD.md](BUILD.md).

---

## Quick start

Prebuilt `tdu-nx.nro` builds are attached to the
[GitHub releases](https://github.com/cellux1002/TDU-nx/releases); the game
data is never included — copy your own TDU 1.66A install to the SD card.

```bash
# 1. Build (Docker only — nothing installed on the host)
./scripts/build.sh                 # -> build/bin/tdu-nx.nro

# 2. Copy build/bin/tdu-nx.nro to sdmc:/switch/tdu-nx.nro and
#    your TDU 1.66A install to sdmc:/switch/tdu-nx/   (see layout below)

# 3. Launch from hbmenu in title takeover mode
```

To push straight to a Switch in hbmenu's netloader (hbmenu → **B** → **Y**):

```bash
./scripts/push.sh                  # default IP 192.168.0.28
./scripts/push.sh 192.168.0.29     # or pass the IP
```

### Optional: boot overrides

Skip the menus and start a mode (and optionally a profile) directly:

```bash
PUSH_ARGS="-gm 1 -profile KSAYWOOD" ./scripts/push.sh
```

- `-gm <N>` — game-mode override (`1` = FreeRide, `11` = Living, `24` = Login,
  `26` = Intro)
- `-profile <name>` — load this profile from `savegame/ProfileList.dat`
  directly (names are listed in the log if the profile isn't found)

---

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

---

## Controls (Switch controller)

| Action | Button |
|---|---|
| Accelerate | **ZR** |
| Brake / reverse | **ZL** |
| Steer | **Left stick** (or D-pad) |
| Handbrake | **A** (south face button) |
| Gear up / down | **RB / LB** |
| Camera | **Y** (north face button) |
| Look back | **B** (east face button) |
| Horn | **L3** (left stick click) |
| Map | **Minus** (Back) |
| Pause menu | **Plus** (Start) |
| Head look | **Right stick** |
| Touch | drives the Flash UI pointer |

> Face buttons follow SDL's XInput-style positions: south = A (Switch **B**),
> east = B (Switch **A**), west = X (Switch **Y**), north = Y (Switch **X**).

The bindings come from `opentdu_data/controllers/default_gamepad.ini`
(the OpenTDU `Gamepad` template) and can be adjusted there.

---

## In-game debug overlay

Hold **L3 + R3** (both stick clicks) for ~0.35 s — or press **F1** — to open
a controller-driven overlay. Navigate with the D-pad / left stick, **A** to
select, **B** (or Resume) to close. The game pauses while the overlay is open
(toggleable).

| Overlay item | Keyboard shortcut |
|---|---|
| Switch game mode (FreeRide, Garage, Living, …) | — |
| Pause while overlay is open | — |
| Freeze time | F2 |
| Game mode debug tools (free-ride car picker, teleport) | F3 |
| Full debug menu (services, timers, …) | F11 |
| Reapply input template | — |

The keyboard shortcuts still work when a keyboard is attached. The overlay
navigates with **A = confirm, B = cancel**, matching the Switch labels.

---

## How it works

- **Platform**: devkitA64 / libnx / Atmosphère (Horizon OS). The entry point
  and POSIX shims live in `source/switch/` (all guarded by `OTDU_SWITCH`).
- **Renderer**: Mesa **NVK** (Vulkan) linked statically as `libvulkan.a`
  (no loader on Horizon); shaders are precompiled to SPIR-V and their PSOs
  built at runtime.
- **Window / audio / input**: vendored SDL3 fork with a Switch backend
  (`third_party/SDL`), including touch → mouse synthesis for the Flash UI.
- **Char signedness**: the decompiled game code assumes x86's signed `char`
  (bank directory trie, UTF-8 helpers, colour transforms), so the Switch
  target is built with `-fsigned-char`.

---

## Known limitations

- Flash UI still shows **PC keyboard glyphs** (replacing them with Switch
  button glyphs is planned).
- Touch input stops responding after closing the Switch software keyboard.
- Some audio banks are missing (`CarVSTConfig.xmb`) — some cars are silent.
- Performance varies (≈20–30 fps in FreeRide; the first world load is slow
  as sectors stream from the SD card).

---

## Project layout

| Path | Role |
|---|---|
| `source/` | OpenTDU engine (core, render, flash, game, world, physics, audio, …) |
| `source/switch/` | Switch platform glue — libnx entry point, POSIX shims, debug channel |
| `third_party/SDL` | vendored SDL3 fork (Switch video/audio/Vulkan surface) |
| `third_party/` | other dependencies (Jolt, binkdec, imgui, …; submodules need `--recurse-submodules`) |
| `nvk-sdk/` | NVK Vulkan driver (`libvulkan.a` + headers, not in git) |
| `resources/` | shaders, controller templates, tools data |
| `scripts/` | `build.sh`, `push.sh`, `lan-relay.py`, in-container build |
| `docker/` | build container image |
| `docs/switch/` | Switch port state (`STATE.md`) and plan (`PORT-PLAN.md`) |
| `tools/` | asset extractor, shader packer, … (host-only) |

---

## Credits & legal

- **OpenTDU** — the community source port this project builds on
  ([opentestdriveunlimited/OpenTestDriveUnlimited](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited)).
  This is an independent fork; it is **not** affiliated with, endorsed by or
  supported by the OpenTDU team.
- **Test Drive Unlimited** is a trademark of its respective owners (Atari /
  Eden Games). This project is a non-commercial fan port.
- **No game assets are included.** You need your own legal copy of Test Drive
  Unlimited (PC, MC 1.66A) — the game reads its data files from the SD card.
- Vendored third-party code keeps its own licenses (`third_party/`).
- The original OpenTDU documentation remains in [README-OpenTDU.md](README-OpenTDU.md).
