# TDU-nx — build & push (Docker, nothing installed on the host)

Everything the build needs (devkitA64 toolchain, libnx, portlibs, cmake,
ninja) lives inside a Docker image. The host only needs **Docker Desktop**
(≥ 4.34, free for personal use). To remove everything later:
`docker rmi tdu-nx-build` and uninstall Docker Desktop — nothing else is
left behind.

> **TL;DR**
> ```bash
> git clone --recurse-submodules <repo-url> ~/TDU-nx && cd ~/TDU-nx
> # put nvk-sdk/ into the repo root (see below)
> ./scripts/build.sh          # -> build/bin/tdu-nx.nro
> ./scripts/push.sh           # Switch in netloader: hbmenu -> B -> Y
> ```

## One-time setup

1. **Docker Desktop** — <https://www.docker.com/products/docker-desktop/>
   Install and start it once. No account/sign-in and no special network
   settings are needed for building or pushing.

2. **Clone the repo**

   ```bash
   git clone --recurse-submodules <repo-url> ~/TDU-nx
   cd ~/TDU-nx
   ```

   A few dependencies under `third_party/` (imgui, zlib, opus, ...) are git
   submodules — use `--recurse-submodules`, or `git submodule update --init`
   after a plain clone.

3. **Put `nvk-sdk/` next to the source tree** (not in git — a binary
   dependency, 126 MB):

   ```
   ~/TDU-nx/nvk-sdk/lib/libvulkan.a
   ~/TDU-nx/nvk-sdk/include/vulkan/...
   ```

   This is the loaderless NVK prefix (static `libvulkan.a` + Vulkan headers)
   built from the `mesa-switch` fork. It is not in git; copy or unpack it
   into the repo root. The build finds it automatically (`OTDU_NVK_SDK`
   defaults to `<repo>/nvk-sdk`).

## Build

```bash
./scripts/build.sh
```

or in VS Code: **⌘⇧B** (task "TDU-nx: Build").

- First run builds the toolchain image (~1–2 min, ~2 GB).
- Then configures `build-switch/` and builds `build/bin/tdu-nx.elf`.
- Converts to `build/bin/tdu-nx.nro` (`nacptool` + `elf2nro`).
- Incremental rebuilds only recompile changed files.
- Optional CPU/job limits (keeps laptops cool): `DOCKER_CPU=2 NINJA_JOBS=2 ./scripts/build.sh`.
- Do not run two builds at the same time (they share `build-switch/`).

The Switch target is compiled with **`-fsigned-char`** (set in `CMakeLists.txt`,
`OTDU_SWITCH` block): the decompiled game code assumes x86's signed `char`
(bank directory trie, UTF-8 helpers, colour transforms) while AArch64 `char`
is unsigned by default. Do not remove it — the intro/asset lookups break.

## Push to the Switch

1. On the Switch: hbmenu → **B** → **Y** ("waiting for nxlink").
2. ```bash
   ./scripts/push.sh 192.168.0.28
   ```
   or VS Code task "TDU-nx: Push to Switch" (or "Build & Push").

The NRO is streamed to the Switch and launched; the live log follows in
the terminal (`nxlink -s`). If the push says `Invalid response`, the
Switch is not in netloader — press B → Y again.

The game also writes `sdmc:/switch/tdu-nx/opentdu.log` (and `crash.log`) on
the SD card, and a few `OTDU_SWITCH` diagnostics print `GMIntro dbg ...`
lines over the stream while the intro is running.

### Boot arguments

`PUSH_ARGS` is passed to nxlink `--args`, e.g. to jump straight into
FreeRide with a profile:

```bash
PUSH_ARGS="-gm 1 -profile default" ./scripts/push.sh
```

- `-gm <N>` — OpenTDU game-mode override (`1` = FreeRide, `11` = Living,
  `24` = Login, `26` = Intro).
- `-profile <name>` — load this profile from `savegame/ProfileList.dat`
  instead of going through the login screen.

## SD card layout (on the Switch)

```
sdmc:/switch/tdu-nx.nro                       the build output
sdmc:/switch/tdu-nx/                          TDU Gold 1.66A install (your files)
sdmc:/switch/tdu-nx/opentdu_data/shader_cache.bin
sdmc:/switch/tdu-nx/opentdu_data/controllers/default_gamepad.ini
sdmc:/switch/tdu-nx/Test Drive Unlimited/savegame/ProfileList.dat
sdmc:/switch/tdu-nx/Test Drive Unlimited/savegame/<profileName>/
sdmc:/switch/tdu-nx/boot.log  crash.log
```

The game data is **not** part of the repository — you need your own copy
of Test Drive Unlimited.

## How the build is wired

- `scripts/build.sh` builds/reuses the `tdu-nx-build` image, mounts the repo
  at `/src` and runs `scripts/in-container-build.sh`.
- `scripts/in-container-build.sh` holds the exact CMake configure line
  (`-DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DOTDU_SWITCH=ON
  -DOTDU_GFX_API=OTDU_VULKAN -DOTDU_NVK_SDK=/src/nvk-sdk`) and runs
  `ninja opentdu`, then `nacptool` + `elf2nro` -> `build/bin/tdu-nx.nro`.
- `docker/Dockerfile` = `devkitpro/devkita64:latest` + cmake / ninja /
  python3 and stub `libdl.a`/`librt.a`/`libutil.a` archives.

## Notes

- The image is `devkitpro/devkita64:latest` (multi-arch: linux/arm64 — runs
  natively on Apple Silicon) + `cmake ninja-build python3`.
- Same image/scripts work on Windows (Docker Desktop) too.
- `scripts/push.sh` starts a tiny TCP relay on the Mac (python3) at
  `:28280` → Switch:28280 and points the container's nxlink at
  `host.docker.internal`, because Docker Desktop's default network cannot
  reach the LAN (its host-networking option needs a Docker account).
  Port 28771 is published for the `nxlink -s` log stream; `--no-stdio`
  pushes without logs.
- `scripts/build.sh` → `scripts/in-container-build.sh` holds the exact cmake
  configure line.
