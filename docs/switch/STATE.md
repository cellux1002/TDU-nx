# OpenTDU → Switch 1 port — session state (handoff file)

> **Status (current):** v0.1 — playable on Switch 1. New Game works end to end
> (intro cinematics, character select, tutorial, first race, home) and FreeRide
> drives with the controller (~20–30 fps). Build with `./scripts/build.sh`
> (Docker), push with `./scripts/push.sh`; `PUSH_ARGS="-gm 1 -profile <name>"`
> skips straight into a game mode. See `README.md` for controls and known
> limitations, and the newest entries at the bottom of this file for what
> changed since the original WSL-era notes below.

Read this first, then `upstream/docs/switch/PORT-PLAN.md`. Written so any agent/model can resume without the chat history.

## Machine

- Build box: WSL Ubuntu 26.04 on DESKTOP-4NC809I, user `bot`, 6 cores / 5 GB RAM (build with `-j2`).
- Root in this WSL is obtained with `cd /mnt/c && /mnt/c/Windows/System32/wsl.exe -u root -d Ubuntu -e /bin/bash <script>`
  (sudo needs a password; the wsl.exe route works and was already used to install apt packages and devkitPro).
- devkitPro at `/opt/devkitpro` (devkitA64, libnx, portlibs). `export DEVKITPRO=/opt/devkitpro`.
- There is **no Docker** here. Everything is built natively/non-container.

## Layout

- `TDU-nx/` — the repo (branch **`switch`**; was `otdu-nx/upstream` until the TDU-nx rename).
- `mesa-switch/` — `danfromtico/mesa-switch` (Mesa 26.3.1 + Horizon/NVK), built in `builddir-native` + `builddir-switch`.
- `sdl-switch/` — `p-sam/SDL` branch `switch-sdl-3.4.12-audout` (SDL3 with libnx video/audio/HID). Base for M2.
- `nvk-sdk/` — staging prefix the spike links against (`lib/libvulkan.a`, `include/vulkan/*.h`). Not created yet.
- `m0/` — console round-trip NRO (`m0.nro`), built and given to the user.
- `vk-spike/` — M1 Vulkan spike source (`source/main.c`) + Makefile pointed at `nvk-sdk/`. Not built yet.
- Scripts: `build_nvk.sh` (whole NVK pipeline, idempotent), `build_spirvtools_root.sh <tag>`,
  `mesa_prep_root.sh` (wrappers/headers/stub libs), `stage_nvk_sdk.sh` (staging + symbol check).
- Build log: `nvk-build.log`.

## Where the build stands

1. devkitPro + libnx installed; `m0.nro` builds (AArch64, `_start` at 0x0) and runs on the user's console.
2. **m0 problem:** the user's run printed `could not mount sdmc`. New build of `m0.nro` prints
   `fsInitialize` and `fsdevMountSdmc` result codes separately and tolerates `0x2ee202`; the user was asked for those
   two codes plus heap/applet type/hardware/firmware. **Waiting on that.**
3. NVK build: **done, but the first cross build had a Rust-target bug.** Without `MESA_SWITCH_RUST_TARGET=aarch64-unknown-linux-gnu`
   the Rust parts (`libnil.a`/`libnak_rs.a`/`libnvk_rs.a`) compiled as x86-64, so the merged `libvulkan.a` contained
   host objects and linking vk-spike failed with `Relocations in generic ELF (EM: 62)`. `build_nvk.sh` now sets that
   env var, adds `rustup target add aarch64-unknown-linux-gnu`, and always wipes+rebuilds `builddir-switch`. Rebuild
   was launched (`nvk-build.log`). After it: `./stage_nvk_sdk.sh`, then `cd vk-spike && make`.

## Status

**M0 done, M1 PASSED.** `vk-spike.nro` ran on the user's console (title takeover): Vulkan instance, `VK_NN_vi_surface`, swapchain and a 240-frame clear-colour loop all succeeded — `NVIDIA Tegra X1 (GM20B)`, API 1.4.363, FIFO+IMMEDIATE, 3 swapchain images, B8G8R8A8 only, `VK_EXT_texture_compression_astc_hdr` absent (harmless), **60 fps locked**. g_fail = 0. The driver is staged at `nvk-sdk/lib/libvulkan.a` (merged, aarch64); `vk-spike` links against it with
`-lvulkan -lexpat -lz -lzstd -lm -lstdc++ -lpthread -lrt -ldl -lutil -lnx`.

**Next: M2 done, M3 in progress.** SDL3 (`sdl-switch/`, p-sam `switch-sdl-3.4.12-audout` branch) now cross-compiles for devkitA64 **with Vulkan surface support added** — `build-switch/libSDL3.a` (19 MB) builds with `SDL_VULKAN=ON`. The patch adds `src/video/switch/SDL_switchvulkan.{c,h}` (loaderless `vk_icdGetInstanceProcAddr` → `vkCreateViSurfaceNN` on `nwindowGetDefault()`, registers the 5 Vulkan hooks, and makes `SWITCH_CreateWindow` skip EGL for `SDL_WINDOW_VULKAN`), plus CMake: `NINTENDO_SWITCH` added to the `SDL_VULKAN` `dep_option` and `SDL_VIDEO_VULKAN` set in the switch block.

**M3 DONE — the engine cross-compiles AND links into a Switch NRO.** `build/bin/OpenTDU.nro` (30 MB, stripped from a 491 MB debug ELF; `build/bin/OpenTDU.elf`). Entry point 0x0, standard devkitA64 `_start` stub (same as the working m0/vk-spike NROs), build ID matches the ELF. Commit `4060213`.

**M3 compile/link fixes (commits `97b631e` + `4060213`):**
1. **Jolt** — `JPH_PLATFORM_BLUE` in `third_party/JoltPhysics/Jolt/Core/PlatformBlue.h` (libnx mutex/rwlock/condvar/svcGetSystemTick, wrapped in `extern "C"` — libnx kernel headers rely on switch.h's guard), `#include <alloca.h>`. (Submodule working tree, gitlink dirty.)
2. **Switch takes `OTDU_UNIX`** POSIX path (`-DOTDU_SWITCH -DOTDU_UNIX`); `unix/entry_point.cpp` excluded via `OTDU_UNIX && !OTDU_SWITCH`.
3. **newlib feature macros** — `_POSIX_C_SOURCE=200809L _DEFAULT_SOURCE __LINUX_ERRNO_EXTENSIONS__` + `ASIO_DISABLE_SERIAL_PORT`.
4. **Compat headers in `source/switch/`** (added to include path): `sys/uio.h`, `sys/un.h`, `signal.h`, `net/if.h`, `netinet/in.h`, `dlfcn.h`, `byteswap.h`. `posix_compat.cpp` implements readv/writev (via recvmsg/sendmsg), if_indextoname/if_nametoindex stubs, dlopen/dlsym/dlclose stubs, and pthread_sigmask/pipe/sysconf/pause/waitpid/execvp stubs.
5. **libbinkdec built from source** (portable C/C++, no x86 asm) — `add_subdirectory` + link `binkdec_static`; real Bink FMV, not a stub.
6. **cityhash `config.h`** written (aarch64, little-endian, HAVE_BUILTIN_EXPECT).
7. **Loaderless volk** — `render_device.cpp` resolves `vkGetInstanceProcAddr` via `vk_icdGetInstanceProcAddr(NULL, "vkGetInstanceProcAddr")` and calls `volkInitializeCustom()` (returns void, not VkResult). `pthread_setname_np` guarded out.
8. **Link fixes** — `target_link_directories(opentdu PRIVATE nvk-sdk/lib)` (the old `link_directories` ran after `add_executable` so it was ignored); `-Wl,--allow-multiple-definition` because NVK's merged `libvulkan.a` and portlibs `libEGL.a`/`libglapi.a` are both full Mesa (734 shared util/mesa/glsl symbols — EGL's GL path is never called, so first-definition-wins is safe).

**M4a DONE (commit `a032174`).** Switch entry point now: `fsInitialize` + `fsdevMountSdmc` (devoptab mount → fopen/std::filesystem work), `chdir(sdmc:/switch/opentdu)` (implemented `chdir()` over newlib's devoptab `chdir_r` hook — newlib for devkitA64 omits it), and an on-screen console boot banner (hex result codes + `InitAndRun` exit code). NRO rebuilt: `build/bin/OpenTDU.nro` (31,588,408 bytes). Verified: ELF 14:35, contains the new strings, BUILD_RC=0.

**Shader cache BUILT (M4c, platform-agnostic SPIR-V).** Desktop configure in `build-data/` + `opentdu_rebuilt_shaders` target → `build/bin/opentdu_data/shader_cache.bin` (57,405,528 bytes, 18,290 shaders / 2,811 modules). Needs `glslang-tools` (installed 16.2.0). Sent to user alongside the NRO.

**M4b (user action, in flight):** user copies TDU Gold 1.66A install to `sdmc:/switch/opentdu/`, drops `shader_cache.bin` into `sdmc:/switch/opentdu/opentdu_data/`, runs in title takeover, returns a console photo and/or `opentdu.log`. Layout:
```
sdmc:/switch/OpenTDU.nro
sdmc:/switch/opentdu/{TestDriveUnlimited.exe, Euro/, ...}   (whole TDU install)
sdmc:/switch/opentdu/opentdu_data/shader_cache.bin
```
Note: `$HOME` is unset on Horizon, so `RetrieveUserDataFolder` returns false → `opentdu.log` + saves resolve to the CWD (`sdmc:/switch/opentdu/`).

1. Confirm `libvulkan.a` exists: `ls mesa-switch/builddir-switch/src/nouveau/vulkan/libvulkan.a`; then `./stage_nvk_sdk.sh`
   and read the symbol report (does `libvulkan.a` carry the whole driver, or must other archives be merged?).
2. Build the spike: `cd vk-spike && make -j4`; send `vk-spike.nro` to the user; they run it in **title takeover** and
   return `sdmc:/switch/opentdu/vk-spike.log`. This answers the project's central question.
3. M2: fork SDL3 from `sdl-switch`, add a Vulkan surface path (`vkCreateViSurfaceNN` on `nwindowGetDefault()`), because
   upstream SDL3 has no Switch video driver; then patch OpenTDU's `volkInitialize()` (dlopen-based) to
   `volkInitializeCustom(vkGetInstanceProcAddr)` — Horizon has no loader and no `libvulkan.so`.
4. M3: `switch` branch of CMake + `source/switch/entry_point.cpp` + asset-root prefix in
   `source/filesystem/file_direct_access.cpp`.

## Facts already verified (do not re-derive)

- Window layer = `source/system/ed_sys.cpp` only (411 lines, SDL3). Vulkan reached through
  `SDL_Vulkan_GetInstanceExtensions` (`render_device.cpp:4180`) and `SDL_Vulkan_CreateSurface` (`:4912`) → renderer
  needs no changes if SDL3 can make a VI surface.
- Present modes preferred MAILBOX → IMMEDIATE → FIFO (`render_device.cpp:5021`); Horizon supports FIFO + IMMEDIATE,
  one queue, three swapchain images.
- Engine requires Vulkan ≥1.2 (`:657`), requests apiVersion 1.3 (`:4195`).
- NVK's conformance gate is `#ifndef __SWITCH__` (`nvk_physical_device.c:1593`) → no
  `NVK_I_WANT_A_BROKEN_VULKAN_DRIVER` needed on hardware.
- Only `vk_icdGetInstanceProcAddr` is exported by the driver: resolve `vkGetInstanceProcAddr` through it.
- `source/x86_pointer_emulation.cpp` is platform-neutral (emulates the game's 32-bit pointers on any 64-bit target).
- Release v0.2 ships `opentdu_data/pso_library.bin` → the renderer already persists a pipeline cache; point it at SD.

## 2026-12-14 progress (Switch port boots to the intro video!)

- Engine init gets all the way through: BaseServices → FirstRunSetup → GSFlash init → **GMVideoBumper**
  (Atari.bik + EDEN/TDU intro plays FULLSCREEN HD, slow ~few FPS) → initializeGameServices up to
  `Service : Scenaric` (crashes there, pending crash.log analysis).
- Fixed today: OTDU_LOG_* enabled on OTDU_SWITCH; GetAvailableVirtualMemory 4GiB; RetrieveUserDataFolder
  Switch branch (sdmc:/switch/opentdu/Test Drive Unlimited/); sdmc:/ paths treated absolute in
  FileIterator::findFirstMatch; FileDirectAccess::FolderPathFromWide (no codecvt); GSConfig parse paths;
  head tracking disabled on Switch; import of crash logging via SwDbg markers.
- Crash handler: do NOT printf/socket-write in __libnx_exception_handler (bsd sessionmgr mutex →
  svcBreak “User Break”, loses the original crash). Writes only sdmc:/switch/opentdu/crash.log.
  Anchors: handler=&__libnx_exception_handler, main → base = main_runtime − 0x14860 (changes per build).
- Fixed null/UB crashes: BankCommonFlash::initialize material filename without '\' (strrchr NULL+1 →
  far=0x1, strncpy); getMaterialAtIndex(0) null; bank_flash strncpy clamps; GSFlash::setViewport
  (onConfigurationChanged→FUN_0099a740 for in-use-but-not-loaded bank, player null); GSFlash::tick
  (Unknown3 font resource, Loaded branch peVar5); GameMode::drawLoadingScreen peVar15.
- Known quirks: GENERAL.bnk (HiRes) has “Unhandled tag ID 20” → bank_flash load() destroys player but
  still returns Loaded → “loaded bank with no flash player” (guarded, continues). “Unknown flash movie
  LOG_IN” warning. Movie audio ring overflow warn (444 frames). Transfer to Switch is flaky/slow
  (nxlink over ssh -L via Mac; retransmits; retry with B→Y).
- Debug helpers: SwDbg/SwMem in source/switch/switch_dbg.h (direct nxlink fd write + [MEM] every ~2 s);
  watchdog 30 min (exit(0) to hbmenu); nxlink push via push-nro.sh 192.168.0.28 --no-build --stdio --wait-sec 1200.
- Next: crash at Service : Scenaric (scenarics/Packs/*.bnk load); then perf (few FPS during video).
- Versioning rule: keep 0.x / milestone tags (M1..M5...) — 1.0.0 only when the game at least roughly works.
- Audio works on the intro videos (bink audio). Atari.bik plays ~60 FPS; the EDEN/TDU bumper is choppy but audio is normal.

## 2026-12-15 (early morning) — M6: login screen (CD-key) + attract video

- Init completes: 52/52 services; game mode switches to LOGIN; CD-key screen shows,
  attract cinematic plays at 60 fps, Switch OS keyboard opens on the text field.
- Fixes: pipe() via loopback UDP socketpair (asio), file read clamp (newlib over-EOF gcount=0),
  flash: keep player on unhandled tags, BitsLossless draw null-guard, material ID parse
  (names are `fla_0133` without extension; chained names -> use strchr('_') + end-of-string),
  diagnostics for XIXT header / material IDs / 2db names.
- Open: CONFIGPC/OPENTDU texture names decode to garbage for most entries (only 5/79 IDs
  ok: 334,392,512,683,811); GENERAL 52/73 bound. Flash text renders as black bars
  (font atlas/material path); UI colors green/yellow/red instead of proper textures.
- Commit: 7f8b243 M6.

## 2026-12-15 — M7: flash UI textures bind; TDU login screen (CD-key dialog) renders

- Root cause of broken UI: 2DB texture entries with EMPTY Filename (len 22+ entries in
  GENERAL, most of CONFIGPC, all 11 of LOG_IN) -> material ID stays 0 -> BitsLossless tag
  unbound. Fix: pair leftover 0x14 tags with ID==0 materials by order (dict idx ascending
  <-> texture order) in BankFlash::load (OTDU_SWITCH). All 169 pairs bound -> screen correct.
- Remaining cosmetic: small "F" icon top-left; dialog frame bright green (couple of pairs
  may be swapped, or OPENTDU-generated movie quirk).
- Commits: a4688fd (M7) on top of 7f8b243 (M6).


## 2026-12-15 — M8 + TDU-nx rename

- M8 (b60b17e): SDL_HINT_TOUCH_MOUSE_EVENTS=1 (Switch driver forced 0) -> touch drives
  flash cursor/click; swkbd re-arm on text focus (kTextFocus) and on click on a field
  (FUN_0044a4c0 -> SwitchFlashTextInputArm -> SDL_StartTextInput if inactive).
  Known issue: after closing swkbd, touch stops responding (state not reset after the
  inline applet) — to investigate.
- TDU-nx rename: window title, login /:Version, GetVersion(), boot banner; SD paths
  sdmc:/switch/opentdu -> sdmc:/switch/tdu-nx; ELF name tdu-nx.elf; NRO tdu-nx.nro.
- Repo standalone: SDL/JoltPhysics/cityhash vendored (no private submodule forks);
  Docker build (docker/Dockerfile = devkitpro/devkita64 + cmake/ninja), scripts/build.sh,
  scripts/push.sh (nxlink --net=host), .vscode/tasks.json, BUILD.md, README.md;
  OTDU_NVK_SDK default = <repo>/nvk-sdk.
- Working dir moved: /home/bot/TDU-nx (repo root), nvk-sdk inside. Old work area
  (/home/bot/otdu-nx: mesa-switch, sdl-switch, push-nro.sh for WSL pushes) stays.
- Next: new GitHub repo TDU-nx (user), Mac setup (Docker Desktop + host networking),
  fix touch-after-swkbd, F cursor sprite / green highlight textures (ORDER-PAIR swaps).

## 2026-12-16 — driving in FreeRide on Switch

- Flash colour fix (fc806ad6): FUN_00442940 read the CXForm multiply term as signed
  int16; bright "blow-out-to-white" terms (>= 0x8000) wrapped negative, tinting the
  white menu highlight green. Read unsigned (8.8) -> highlight white. (Known residual:
  selected-item amber shows too saturated/yellow — MulTerm[2] is 0 in the data; deferred.)
- Boot straight into the game to bypass the intro hang: OpenTDU CLI `-gm <N>`
  (1 = FREE RIDE, 11 = LIVING) and `-profile <name>`; push.sh gained PUSH_ARGS env
  (`PUSH_ARGS="-gm 1 -profile default"` passes nxlink --args).
  Example: `PUSH_ARGS="-gm 1 -profile default" ./scripts/push.sh`.
- Arg parser (ca3b4ad6): token-based over all argv entries (nxlink/netloader splits
  --args into separate argv tokens, so `-gm 1 -profile default` failed before).
- Input (069eb34d, ca3b4ad6): joystick hotplug RequestRebind was never called for
  joysticks connected at init -> template never applied when booting without a profile;
  and GetSelected returned null without a stored selection. Now RequestRebind at the end
  of GSDevice::init and auto-select the first matching template. `-profile <name>`
  also loads the per-profile OpenTDU.ini `[Input] Template.*` selection.
- VFS (a829d626): FileExists used throwing std::filesystem::exists/status/file_size;
  a car gauge name "??" (Gauges/??.bnk) threw filesystem_error and terminated the app.
  Use error_code overloads -> false -> HudGaugesBank falls back to Hud01.bnk.
- Result: `PUSH_ARGS="-gm 1 -profile default" ./scripts/push.sh` boots into FreeRide
  with the Ford GT / test car, controller drives (RT accelerate, LT brake, left stick
  steer), ~20-30 fps.
- Still open: New Game -> GM_Intro hangs (streaming stuck: GMIntro dbg streamed=0
  curState=-1 after forceRecenter, sectors do load Area-6-7 but tick never completes);
  the profile "default" car gauge filename is "??" (data/save oddity); flash highlight
  amber still oversaturated.

## 2026-12-16 — controller debug overlay

- GSDebug: controller-first ImGui overlay ("TDU-nx"), toggled by holding L3+R3
  (~350 ms) or F1. Pauses the game while open (toggleable "Pause while overlay is
  open"), navigated with D-pad/left stick, A select, B/Resume close
  (io.ConfigNavSwapGamepadButtons = true on Switch matches Switch A/B labels).
- Overlay contents: version/profile/game mode readout; "Switch game mode" combo
  (requestExit + setNextGameMode); Freeze time (F2); Game mode debug tools (F3 —
  freeride car picker + teleport); Full debug menu (F11); "Reapply input template"
  (gpPlayerData->reapplyInputBindings()).
- DeviceJoystick::isGamepadButtonDown(): raw SDL_GetGamepadButton read, independent
  of the device enabled flag (input is suppressed while the overlay has focus).
- F11 = legacy "Debug Menu" (was F1); F1 now toggles the overlay.

## 2026-12-16 — New Game intro works (-fsigned-char)

- Root cause of the GMIntro hang: on AArch64 `char` is unsigned by default, but
  the decompiled game code assumes x86 signed char. The bank directory trie
  decoder (BankDirectoryRecurse / FUN_00622332 in filesystem/bank.cpp) tests
  `char cVar1 < '\0'` to tell folder nodes from file leaves — always false on
  ARM, so every `getEntry(name)` lookup failed (garbage directory names) and
  the intro cinematic's .sce scene could not be found:
  `EntityCinematic::createTDUInterface()` returned false -> `pPendingCinematic`
  never started (`GMIntro dbg ... streamed=1 ... cin=1` but no cinematic).
- Fix: build the Switch target with `-fsigned-char` (CMake OTDU_SWITCH block).
  Same fix also covers other signed-char checks (flash UTF-8 helpers).
- Verified on hardware: New Game -> intro cinematics (state 1..6) -> SHOP ->
  FreeRide -> MAP/ESTATES/LOBBY/MISSION tutorial flow.
- Diagnostics: detailed `GMIntro dbg` (every 30 ticks, Switch only) incl.
  sector/area/streaming state, ready-check/started SwDbg lines and rate-limited
  warnings in EntityCinematic / CinResCollection (RATE-LIMITED by 120 calls).
- scripts/push.sh: fix empty PUSH_ARGS array unbound-variable error (bash 3.2 on macOS).
- StreamingManager gained isStreamingActive()/isDebugJumpPending() accessors (diag).

## 2026-12-16 — New Game end-to-end + repo tidy

- Verified on hardware after the -fsigned-char fix: New Game -> intro cinematic
  (sc 01..finish) -> avatar choice -> tutorial -> shop/house/car -> first race ->
  home; interiors and colours render normally. The flash colour "amber/green"
  issue was also a signed-char sign-extension bug and is fixed by the same flag.
- Diagnostics kept for ongoing bring-up (switch-only unless noted):
  * GMIntro::tick: `GMIntro dbg ...` every 120 ticks (state, bank slots,
    streaming/sector/area state, spot loading, pending cinematic).
  * GMIntro: `GMIntro: cinematic ready check ...` / `... started` (SwDbg, only
    when the result changes).
  * EntityCinematic / CinResCollection: rate-limited (1/120) failure warnings
    (createInterface, load, buildSourceMedia, parseSourceScene, ...).
- Repo tidy: README.md rewritten (badges, status, controls, overlay, layout);
  BUILD.md updated (submodules, -fsigned-char, build wiring); upstream GitHub
  workflows (.github/workflows) removed (upstream CI only, does not apply to
  this fork); push.sh empty-PUSH_ARGS fix.

## 2026-12-16 — stutter tracing + sector-shift optimisations

- HitchTrace: per-frame ring of named marks (`Source/core/frame_hitch_tracker.*`;
  dumped as `HitchTrace:` after `Hitch:`), `ScopedHitchTrace` RAII helper.
  Marks in main loop, world tick/streaming, physics, file instanciation,
  render flush, GPU uploads, traffic spawn.
- `-skipintro`: skips the boot bumpers (bEnableMovie=false) and new-game
  intro (gbNewGameSkipIntro). Vanilla login background: `-vanilla_loginscreen`.
  `-notraffic` (upstream) disables traffic spawns for isolation testing.
- Sector-shift stutter fixes (measured 1470->~60-100 ms per shift frame,
  traffic off):
  * Sector bank prefetch (`world/sector_bank_prefetch.*`): background thread
    reads the 3 lead sector bank files + spot banks (by lead cell) ahead of the
    shift; `Bank::loadBankWithMemory` consumes the buffer instead of SD read.
  * Single stat() in FileExists (Switch), single VFS lookup in async loadBank.
  * Jolt: batched AddBodies/RemoveBodies for sector collision, road phantoms,
    scenery bodies; deferred DestroyBodies of scenery bodies (128/frame);
    hashcode lookup caches in HavokFactoryData and Render3DD.
  * `removeSceneryInstances`: single-pass compaction (was O(n^2) vector erase).
  * Traffic: `VehicleTraffic::setupHiearchy/setupAttachments`: one hash map per
    hierarchy instead of HiearchyNode::findChild linear chain walks.
  * flushPendingFileInstanciation: sleep-yield (0.1 ms) on Switch.
- Still open: per-sector bank instanciate (Jolt HeightFieldShape build 43 ms,
  road MeshShape build 15-110 ms), area reshuffle sync area bank loads,
  occasional AI bot spawn (280 ms) / avatar clothes bank parse (370 ms).

## 2026-12-17 — background HeightFieldShape prebuild

- The terrain Jolt HeightFieldShape (~43 ms pure CPU) used to build on the
  main thread inside the physics step (posted from SectorBank::instanciate via
  postToPhysicsTick), stalling every shift into a new cell (the origin-keyed
  12-entry shape cache only helped on revisit).
- `GSPhysics::buildHeightfieldShape` now builds the shape on the
  InstanciationWorker thread (SectorBank::instanciate already runs there with
  the heightmap descriptor in hand), keyed by the same streaming cell key as
  the collision prebuild. The main thread consumes it via
  `tryTakeHeightfieldShape` (creates the static body only) and falls back to
  the synchronous `addHeightfield` when the cell has authored tile holes (their
  trim probes the physics world, unsafe off the main thread).
- Refactor: `addHeightfield` (Switch) now delegates the pure build to the
  shared `buildHeightfieldShapeImpl`, so the synchronous and background paths
  cannot drift. Non-Switch builds are unchanged.
- Validated on-device (FreeRide): `hf.shapebuild` / `bank.physics.hf` no longer
  fire on any shift frame; the `.shk` / `.roadshk` / road-ground are all served
  by the background prebuild (the `road.meshbuild` marks seen in the trace are
  the prebuild worker leaking into the shared HitchTrace ring buffer, not
  main-thread stalls).
- Sector-unload: `RoadPhantomManager::removeSectorRoadPhantoms` now defers its
  `DestroyBodies` to `pendingBodyDestroys` (32/frame), matching the scenery /
  collision-bodies deferral (`removeSceneryInstances` / `removeSectorCollision`
  were already batched + deferred).
- Still open (from the FreeRide trace): a traffic-car spawn is a ~785-835 ms
  hitch (`ai.bubble` / `traf.hier.findchild`). The mark brackets trivial code
  (`displayInstances.resize(22)` + 22 hash lookups), so the cost is concurrency
  during the spawn burst (bank load + recursive `FileCollection3D` hierarchy
  instantiate + physics), not a single algorithmic bug. `-notraffic` isolates
  it; a correct fix likely needs traffic-hierarchy warm-up/caching.
- Builds: `./scripts/build.sh`; test pushes: `PUSH_ARGS="-skipintro -vanilla_loginscreen [-notraffic]" ./scripts/push.sh`.

## 2026-12-17 (later) — render flush / traffic-spawn root cause

- Static geometry-buffer pool in `RenderDevice` (`cbfa08bb`): keyed by
  type/size/stride/flags, recycle via the retire list, mutex-guarded across
  render/submit threads, bounded at 1024, drained at teardown. Caller tags
  (`geo.vb/ib/hmap`, `drawlist.name`, `hmap.*`, `imp.far.*`, `instance.buf`)
  added to `gpu.buf`.
- Draw-list names in the trace showed the ~54 `TallGrassBlock`/`MngImpostor`
  buffer allocs are a ONE-TIME FreeRide init burst, not the recurring stutter.
- The recurring stutter is a **traffic-car spawn** (`spawn.*` / `ai.bubble`).
  `Spawn installVehicle` timing proves it: warm re-spawn = 16-29 ms total,
  cold (new car model) = 388-718 ms, split ~80-90% "display"
  (`VehicleTraffic::instantiate`) vs "physics+sound".
- The "display" cost is `setupHiearchy` -> `FileCollection3D::instantiate`
  (recursive) confirmed by `traf.hier.findchild` = 634-966 ms on cold spawns,
  with `Resource3DD::initialize` (parseFile) + lazy `buildLookupCaches` +
  `Instance::initialize` per spawn. The bank itself is already async-loaded +
  GPU-resource-preloaded (`updateLoadingTemplates` -> `preloadVehicleResources`).
- Traffic model templates now load concurrently (up to 3, was 1) to warm banks
  faster (`b2bb258d`).
- REMAINING (the fix): warm/cache the per-model traffic hierarchy so the first
  spawn of each model is cheap. The parsed `Render3DD`/`Collection3D` and the
  instantiated `HiearchyNode`/`Instance` tree are per-`VehicleTraffic` and get
  addSetupToGraph(per-vehicle shader) + transform mutation, so naive sharing is
  unsafe; needs a scratch-instantiate warm-up (warms global allocator slabs +
  3DD parse + lookup caches) at template-load time, or a deeper shared-resource
  refactor.

## 2026-12-18 — upstream stutter fixes merged + spawn profiler

- Fetched upstream OpenTestDriveUnlimited `main` (fork point `b343b0f3`,
  ~4 days behind) and cherry-picked the post-fork stutter/hitch fixes:
  * `a55161f2` World/File — mismatched blocking/async streaming p-code.
  * `26b23f4b` File — bad p-code for file streaming (memory padding).
  * `b99c5b25` File — removed exception throws in file lookup.
  * `e42f006f` Core — audio-thread lock contention + mutex-wait instrumentation
    (`gMutexWaitCallback`, `file_collection_3d` gCollectionMutex).
  Conflicts resolved keeping both our Switch optimizations (prefetch/prebuild/
  deferral/hip) and upstream's correctness fixes.
- Added a Switch-only traffic-spawn micro-profiler (`source/switch/
  spawn_profiler.{h,cpp}`) + `SpawnProfiler car=...` SwDbg line: breaks the
  cold-spawn `display` phase into cacheBuild/findHash/init/alloc/lockWait.
  On-device it showed findHash/init/alloc/lockWait are all ~0 us on the cold
  spawn — the cost is NOT the hierarchy instantiate nor mutex contention.
- Merged-build comparison (before ~/tmp/fr5.txt vs after ~/tmp/fr_merge.txt):
  * worst frame 1672 -> 1289 ms; worst flush.record 6136 -> 4047 ms;
    cold traffic spawn 1617 -> 555 ms (car 2034), 412 ms (car 2032).
  * upstream's new `lock wait` metric: 0.0 ms almost everywhere (max 26.9 once)
    -> lock contention is no longer a factor.
  * Remaining stutter now: `flush.prepare` up to 961 ms (new #1 spike, the
    `prepareForNextFrame` path — likely the hitch log write over nxlink
    blocking, needs confirmation), single-thread blocking file reads (437 ms,
    async 184 ms), residual `flush.record`.
- Open items (maintainer hints):
  * Jolt worker threads: Switch uses 0 workers (hardware_concurrency()==0).
    `-jolt_threads N` knob exists; enabling crashed LOGIN attract per comment.
  * Parallel async I/O: blocked by `ThreadRoutine` holding `gpFilemapMutex`
    for the whole read + `gUnknownMutex` around it — adding workers alone
    would serialize on those mutexes; needs lock-scope restructure.

## 2026-12-18 — Jolt-worker crash: stronger Switch crash dump

- Atmosphere's crash reports don't capture NRO homebrew faults: the reports on
  the SD card were `nim` (`0100000000000025`) and `hbloader`
  (`0100a00019de0000`, zero registers/stack) — the homebrew host process, not
  `tdu-nx`. No report exists with our PC/LR.
- `OTDU_CRASH_REPORTER` (desktop crash reporter) can't be enabled on Switch:
  libnx/devkitA64 has no `sigaction()`/`sigaltstack`/`backtrace`/`ucontext_t`/
  `dladdr`. The Switch path is the libnx weak hook
  `__libnx_exception_handler(ThreadExceptionDump*)` in
  `source/switch/posix_compat.cpp` (already present, writes raw fs).
- Strengthened it (for Jolt-worker crash diagnosis):
  * override `__nx_exception_stack`/`_size` to 32 KB (libnx default 1 KB);
  * dump all 29 GPRs + pc/lr/fp/sp/far/esr/pstate + crash thread id
    (`svcGetThreadId(CUR_THREAD_HANDLE)`) + `handler`/`main` anchors;
  * frame-pointer backtrace (up to 32 frames, guarded by `svcQueryMemory`) —
    the build has no `-fomit-frame-pointer`, so x29 chains are intact;
  * single `fsFileWrite` (append) to `sdmc:/switch/tdu-nx/crash.log`.
  * `mainTid` is logged in the boot log for comparison with the crash tid.
- How to symbolize a report (ELF = `build/bin/tdu-nx.elf`, PIE):
  `base = main_runtime(from report) - main_symbol(nm)`;
  `addr2line -e tdu-nx.elf -f -C -a <addr - base>` (subtract 4 from return
  addresses for exact call sites, or just accept function-level names).

### 2026-12-18 — Jolt-worker crash ROOT CAUSE: stack overflow, fixed

- Crash dump (new handler) showed: faulting tid != mainTid (Jolt worker),
  data abort at `EPAPenetrationDepth::GetPenetrationDepthStepEPA<AddConvexRadius,
  TriangleConvexSupport>` prologue: `sub sp, sp, #0x8560` (34 KB frame), then
  `stp x29, x30, [sp]` faults with `far == sp` (translation fault, level 3).
  Backtrace: ProcessBodyPair -> JobFindCollisions -> CollideConvexVsTriangles ->
  MeshShape -> RotatedTranslated/StaticCompound/MutableCompound ->
  OffsetCenterOfMass -> InternalEdgeRemovingCollector -> TDUSimCollideBodyVsBody
  -> JobSystemThreadPool::ThreadMain.
- Cause: libnx's `__syscall_thread_create` default thread stack is 128 KB
  (`if (!stack_size) stack_size = 128*1024;`). `std::thread` (used by Jolt's
  `JobSystemThreadPool`) passes stack_size 0, so the worker got a 128 KB stack,
  and Jolt's deep collision recursion + 34 KB EPA frame overflows it. The main
  physics thread doesn't crash because the main stack is much larger.
- Fix: `-Wl,--wrap=__syscall_thread_create` (CMake Switch link options) +
  `__wrap___syscall_thread_create` in `source/switch/posix_compat.cpp`: when
  stack_size == 0, use 1 MB (same as `kPosixStackReserve` in core/thread.cpp).
  Verified in ELF: `pthread_create` -> `bl __wrap___syscall_thread_create`
  (mov x5, #0x100000; csel x4; b __syscall_thread_create).

## 2026-12-18 — maintainer recommendations: Jolt default 1 worker + parallel async I/O

- Jolt workers now default to 1 on Switch (`gs_physics.cpp`, `#if OTDU_SWITCH : 1`),
  now that the stack-overflow crash is fixed (1 MB default std::thread stack via
  `--wrap=__syscall_thread_create`). `-jolt_threads N` still overrides.
  Verified on hardware: with the 1-worker default (`-jolt_threads 1`) the game
  goes LOGIN -> LIVING -> GARAGE -> FREE RIDE and stays there.
- Parallel async file I/O (gs_file.h/.cpp):
  * single `pWorkerThread`/`workerThreadContext` replaced by a pool
    (`workerContexts` + `workerThreads`), `kNumAsyncWorkers` = 2 on Switch
    (1 elsewhere). `syncAsyncWorkerThread()` now reaps all finished workers,
    then dispatches queued requests to every idle worker (`bDispatched` bit
    on AsyncFileOpen prevents double dispatch).
  * `ThreadRoutine`: narrowed `gpFilemapMutex` to copying the FileMap fields
    (bNeedName, Context) before the read; dropped the `gUnknownMutex` around
    the read (only the compressed path had shared state, and that already has
    its own DAT_00feaef8.Mutex) — otherwise every worker serialized on one lock.
  * `hasPendingAsyncRequests`/`isAsyncDeviceBusy`/`cancelAsyncRequest` updated
    for the pool; `flushPendingAsync` now `ThreadYield()`s in its wait loop.
  * `~GSFile` leaks worker contexts (like the old worker pointer) so a parked
    thread never touches freed memory at exit.

## 2026-12-18 — deep dive: async I/O + remaining big stutter (after Jolt/async commit 329cf0e3)

### Findings from the two Free Ride logs (/tmp/push_default.log, /tmp/push_jolt3.log)
- **The dedicated physics thread is running** (`gPhysicsThreadPriority != PTM_Off`
  from config): the trace shows `phys.update/phys.step` marks every ~11 ms
  (100 Hz) interleaved with main-thread work, and `GSPhysics::tick` is cheap
  (only `phys.deferred`), i.e. the sub-step loop is skipped.
- **HitchTrace was not main-thread-filtered**: the physics thread's
  `phys.update`/`phys.step` marks filled the 256-slot frame trace ring, pushing
  out the main-thread marks (e.g. the 5942 ms frame's trace ends at ~1.3 s with
  only phys marks → can't see what consumed the 6 s `flush.record`).
  `HitchTrace` now checks `gbHitchMainThread` (set in `HitchTraceBeginFrame`).
- **`physics steps N (X ms, max Y ms)` in the hitch line counts the physics
  thread's steps during the frame window**, not main-thread work (535 steps x
  ~2.3 ms in the 5942 ms frame is just the physics thread ticking at 90 Hz).
  Don't read it as main-thread physics cost.
- **Biggest Free Ride frame is `flush.record`** (`pFrameGraph->submitDrawCommands`):
  5942 ms frame = record 6059 ms; 5124 ms frame = prepare 5044 ms; 1403 ms frame
  = record 4808 ms + blocking reads 440 ms. PSO builds/uploads/buffers were 0
  in the big frame. No per-node / PostFX / removeDynamicDrawCommands tracing
  existed there → added `ScopedHitchTrace` per render node + removeDynamic.
- The 1403 ms frame trace shows ~40 repeated `sector.tick`/`world.tick`/
  `Service : World`/`Service : Device` at ~6-7 ms each without `begin`/`tick.end`
  marks — a tight loop of `stepLogic` outside `GameMode::mainLoop` (the
  transition/loading loops in gm_base.cpp call stepLogic+flushDrawCommands).
- Async I/O: blocking reads only in one frame (3 reads / 440 ms); async total
  ~288-399 ms in the same frame; `flushPendingAsync` marks 60-353 ms (it busy-
  waits for the worker pool; now yields).

### Next instrumentation to add (this commit)
- `HitchTrace` main-thread filter (done).
- FrameGraph: trace each render node by name + removeDynamicDrawCommands (done).
- Still to check: whether the 6 s `flush.record` is inside a specific node
  (PostFX vs RenderScene vs env-map/reflection) once the next session logs.

### 2026-12-18 — instrumented Free Ride session (main-thread HitchTrace filter + per-node traces)

- HitchTrace is now main-thread-only (`gbHitchMainThread`); the trace ring is no
  longer flooded by the physics thread (~100 Hz `phys.update/phys.step`).
- Traces from this session (Free Ride, 64 hitch frames):
  * **573 ms frame**: `spawn.display.begin` 7.6 -> `traf.hier.findchild` 513.6 ms
    -> `spawn.display.end` 522.6 -> `spawn.physics` 36.6 ms. Same spawn logged by
    SpawnProfiler: `car=2003 total 551.7 | display 515.0 | cacheBuild 36 us`.
    `traf.hier.instantiate`/`mapbuild` were <2 ms; the 513 ms is in the
    `setupHiearchy` loop: 42 `FindNodeInHierarchyMap` lookups + `OTDU_LOG_WARN`
    for 7 missing nodes ("Failed to find node ..."), each logged twice (nxlink
    tee + stdout-as-nxlink). The same warnings in a fast spawn (car=2012, 15 ms
    display) cost nothing -> the cost is the blocking nxlink write (Wi-Fi), not
    the lookups. Slow spawns in this session: 551, 444, 345, 315, 312, 282,
    248, 183, 182, 173, 95, 85 ms total — all display phase.
  * **1361 ms frame**: `blocking file reads 3 (417.8 ms)` + `async 5 (254.9 ms)`.
    Trace gap 150.4 -> 597.5 ms (447 ms) with no marks = the blocking reads
    (inside `bank.content` -> `GSFile::loadFileRaw`).
  * **1020 ms frame**: `instanciated 1 (288.8 ms)` + `flush.prepare 635.2 ms`.
    Note `prepare` is `RenderContext::prepareForNextFrame()` which includes
    `FrameHitchTrackerOnFrameEnd()` -- i.e. the hitch log lines (multi-KB trace
    line) are written *inside* the prepare timer, over blocking nxlink writes.
    -> `flush.prepare` spikes are very likely nxlink log-write stalls.
  * flush.record: 501/591 ms in some frames; per-node traces (`pNode->getName()`
    / removeDynamicDrawCommands, 2 ms threshold) did not show a dominant node in
    those traces.
- Logging is blocking: `WriteImpl` does `write(g_nxlinkFd)` + `printf` (stdout is
  nxlink too -> duplicated on the wire) + `fprintf+fflush` to the SD log file.
  A single log line can stall 10-40 ms on Wi-Fi. Hits during spawn (warnings)
  and hitch trace lines.

### 2026-12-18 — stutter fixes from the instrumented session (4 items)

1. **Non-blocking nxlink logging** (`entry_point.cpp`): after `nxlinkStdio()`
   the socket was put in O_NONBLOCK. Every OTDU_LOG line + SwDbg writes
   synchronously to that TCP socket; over Wi-Fi the send buffer fills and
   write() blocks the main thread for tens of ms per line -> the traffic-spawn
   "display" 500 ms spikes (the 7 missing-node warnings per spawn) and the
   `flush.prepare` spikes (multi-KB Hitch+HitchTrace lines were logged inside
   the FlushPrepareUs timer).
2. **No duplicate nxlink output** (`logger.cpp`): on Switch the direct tee
   already writes the line and stdout is also the nxlink socket
   (nxlinkStdio dup2) -> printf sent every line twice. printf now skipped on
   Switch.
3. **Missing traffic-node warnings logged once per process** (`vehicle_traffic.cpp`):
   `Failed to find node ...` was logged per spawn per missing primitive.
4. **Hitch log emission out of `FlushPrepareUs`** (`render_context.cpp` /
   `ed_render.cpp`): `FrameHitchTrackerOnFrameEnd()` moved from
   `RenderContext::prepareForNextFrame()` to right after the prepare timer, so
   `flush.prepare` no longer includes the hitch log writes.
   Also `loadFileRaw` now logs blocking reads >= 30 ms with the filename to
   identify the 418 ms blocking reads seen during bank content loading.

### 2026-12-18 — STUTTER ELIMINATED: Switch logging disabled

On-device verification (Free Ride, same route, logging fully off): **no
stutters at all**. The stutter was caused by the Switch logging itself:
- every `OTDU_LOG_*` line did a synchronous `write()` to the nxlink socket
  (Wi-Fi) + `fprintf+fflush` to the SD log file (`opentdu.log`), and
- `SwDbg` (VFS/file/init tracing, ~30k lines/session) wrote straight to the
  nxlink socket, plus the throttled `[MEM]` report.

Logging disabled on Switch (kept compilable, no output):
- `GlobalLogger::WriteImpl` -> early return on `OTDU_SWITCH`; `StartLogFile()`
  skipped (no SD log file); `printf` removed (stdout is nxlink too).
- `Switch_dbg.h`: `SwDbg` is a no-op (no `[MEM]` heap report either).
- `entry_point.cpp`: `bootlog`/`nxstream` no-ops (no `boot.log`/nxlink writes);
  `nxlinkStdio()` is still called so nxlink upload still works, socket stays
  O_NONBLOCK.
- `tdu_instance.cpp`: raw `MARK:` nxlink writes removed.
- `file_direct_access.cpp`: fileExists exception debug writes removed (the
  graceful catch stays).
- `spawn_profiler.h`: `SPAWN_PROFILE_*` macros no-op.
- Hitch tracking machinery no-op on Switch (`frame_hitch_tracker.h/.cpp`):
  `ScopedHitchTimer`, `AddHitchCount`/`AddHitchBytes`, `ScopedHitchTrace`,
  `HitchTrace`, `HitchTraceBeginFrame`, `FrameHitchTrackerOnFrameEnd` (and
  the mutex-wait callback).
- Kept: the crash dump handler (`crash.log`, crash path only) and
  abort/assert messages.
- Earlier same-batch fixes still in: single `Failed to find node` warning per
  process, hitch-log emission moved out of `flush.prepare`, `loadFileRaw` slow
  blocking-read log, createVehicle sub-timers (`veh.*`, inert without logging).

IMPORTANT: do not re-enable Switch logging in normal builds.
