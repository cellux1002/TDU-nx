<div align="center">

# TDU-nx

**Test Drive Unlimited on the Nintendo Switch — native AArch64 port**

[![Platform](https://img.shields.io/badge/platform-Nintendo%20Switch%201-e60012?style=flat-square&logo=nintendoswitch&logoColor=white)](#requirements)
[![Status](https://img.shields.io/badge/status-fully%20playable-2ea44f?style=flat-square)](#status)
[![Version](https://img.shields.io/badge/version-v0.2.1-1f6feb?style=flat-square)](#status)
[![Graphics](https://img.shields.io/badge/graphics-Vulkan%20NVK-5c2d91?style=flat-square&logo=vulkan&logoColor=white)](#how-it-works)

</div>

> An unofficial, non-commercial fan port of *Test Drive Unlimited* (PC, MC 1.66A),
> built on top of the [OpenTDU](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited)
> source port. **Not** an emulator: the game is recompiled from the OpenTDU C++17
> source tree for Horizon OS (devkitA64 / libnx) and rendered with Vulkan (NVK).
> No x86 translation happens at runtime.

---

## Status

> **Playable — the entire game works end to end**
>
> **This project is still in development - expect bugs**
>
> - Boots, plays the intro videos, opens the main menu (touch + `swkbd` work)
> - **New Game**: intro cinematics → character select → tutorial → shop /
>   house / car → first race → home screen — everything renders, interiors included
> - **FreeRide** drives with the Switch controller at ~20–30 fps on Switch 1 (on stock clocks)
> - Saves: standard TDU `ProfileList.dat` + per-profile folders (PC saves can be
>   copied over)
>
> **Recommendation:** a CPU and GPU overclock is recommended until performance
> is improved further.

---

## Requirements

- A modded **Nintendo Switch 1** with Atmosphère — launch the NRO in
  **title takeover** (hold **R** while launching hbmenu) for a 3+ GB heap.
- Your own legal copy of **Test Drive Unlimited (PC, MC 1.66A)**.
- The **latest OpenTDU release** — grab the Windows x64 Vulkan zip from
  [OpenTDU releases](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/releases)
  (it contains the `opentdu_data` folder the port needs).

---

## Quick start

1. Download the latest `tdu-nx.nro` from the
   [GitHub releases](https://github.com/cellux1002/TDU-nx/releases) and copy it
   to `sdmc:/switch/tdu-nx.nro`. I suggest you keep an eye out for new releases, as the updates will frequent in this current stage of development.
2. Create the folder `sdmc:/switch/tdu-nx/` on the SD card.
3. Copy your **Test Drive Unlimited 1.66A** installation into
   `sdmc:/switch/tdu-nx/`.
4. Extract the latest OpenTDU release into `sdmc:/switch/tdu-nx/` as well, so
   its `opentdu_data/` folder sits next to the TDU data.
5. Launch `tdu-nx.nro` from hbmenu in **title takeover mode** (hold **R**).

> **Don't panic:** on boot the screen stays black for around 30 seconds while
> the shader cache and game data load — it is not frozen.

### SD card layout

```
sdmc:/switch/tdu-nx.nro                                  the NRO
sdmc:/switch/tdu-nx/                                     TDU 1.66A install + opentdu_data
sdmc:/switch/tdu-nx/Test Drive Unlimited/savegame/       profiles and saves
    ProfileList.dat                                      copy your PC saves here
    <profileName>/                                        per-profile save data
```

> The game data is never included — copy your own TDU 1.66A install and the
> `opentdu_data` folder.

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
| Pause menu | **Plus** (Start) — quick tap |
| Options / main menu | **Hold Plus** (Start) for ~0.35 s |
| Head look | **Right stick** |
| Touch | drives the Flash UI pointer |

> Face buttons follow SDL's XInput-style positions: south = A (Switch **B**),
> east = B (Switch **A**), west = X (Switch **Y**), north = Y (Switch **X**).

The bindings come from `opentdu_data/controllers/default_gamepad.ini`
(the OpenTDU `Gamepad` template) and can be adjusted there.

---

## In-game debug overlay

Hold **D-Pad Up + R3** (right stick click) to open a controller-driven overlay.
Navigate with the D-pad / left stick, **A** to select, **B** (or Resume) to
close. The game pauses while the overlay is open (toggleable).

| Overlay item | Notes |
|---|---|
| Switch game mode (FreeRide, Garage, Living, …) | — |
| Pause while overlay is open | toggleable |
| Freeze time | — |
| Game mode debug tools (free-ride car picker, teleport) | — |
| Full debug menu (services, timers, …) | — |
| Reapply input template | — |

The overlay navigates with **A = confirm, B = cancel**, matching the Switch
labels.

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

- Performance varies (≈20–30 fps in FreeRide; the first world load is slow
  as sectors stream from the SD card). Max overclock does achieve stable 60fps at native handheld resolution.
- Flash UI still shows **PC keyboard glyphs** — native Switch button glyphs
  are not in yet.
- Some audio banks are missing (`CarVSTConfig.xmb`) — some cars are silent.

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
| `tools/` | host-only tools (asset extractor, shader packer, vmf tools, …) |
| `BUILD.md` | build and push instructions |

---

## Credits & legal

- A huge thank you to the **OpenTDU team and contributors**
  ([opentestdriveunlimited/OpenTestDriveUnlimited](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited)) —
  this port would not exist without their reverse-engineering and source port
  of Test Drive Unlimited.
- **Test Drive Unlimited** is a trademark of its respective owners (Atari /
  Eden Games). This project is a non-commercial fan port.
- **No game assets are included.** You need your own legal copy of Test Drive
  Unlimited (PC, MC 1.66A) — the game reads its data files from the SD card.
- Vendored third-party code keeps its own licenses (`third_party/`).
- The original OpenTDU documentation remains in [README-OpenTDU.md](README-OpenTDU.md).
