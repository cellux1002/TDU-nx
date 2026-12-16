# OpenTDU on Nintendo Switch 1 — port plan (working document)

Status: **plan (historical)** — kept as the design/porting notes written before the port was built; see
`STATE.md` and `README.md` for the current state. Every claim below marked *(verified)* was checked against the
code or the release binary, not assumed.

## Target

Native homebrew NRO for a modchipped Switch 1 (Erista or Mariko), running on Horizon via Atmosphère, launched in
**title takeover** mode. Renderer: OpenTDU's existing Vulkan renderer, unchanged, on Mesa's **NVK** driver
(`danfromtico/mesa-switch`, loaderless `libvulkan.a`). No Linux, no box64, no emulation of the game's code.

Bring-your-own-data: the user's own TDU PC 1.66A install is copied to the SD card. Nothing from the game goes into
the repository.

## Why this is the right shape

*(verified)* The engine touches SDL in 23 files, and everything platform-specific about the window is inside
`source/system/ed_sys.cpp` (411 lines). Vulkan is reached through the standard SDL path
(`SDL_Vulkan_GetInstanceExtensions` at `render_device.cpp:4180`, `SDL_Vulkan_CreateSurface` at `render_device.cpp:4912`),
so **a Switch-capable SDL3 + a working Vulkan driver needs zero renderer changes**. The renderer asks for Vulkan 1.2
minimum and prefers MAILBOX → IMMEDIATE → FIFO present modes (`render_device.cpp:5021`), all of which Horizon's VI
surface answers with FIFO.

*(verified)* Release v0.2 ships `pso_library.bin` (`opentdu_data/`), i.e. a pre-built pipeline/shader cache, so the
renderer already has the machinery to persist pipelines — it just needs to be pointed at `sdmc:/`.

*(verified)* `source/unix/entry_point.cpp` is 72 lines and does nothing but resolve the working directory and call
`TestDrive::InitAndRun(argv, argc)`. A `source/switch/entry_point.cpp` is a copy of that with a libnx `main`.

## Platform facts that decide the design

Taken from nfsmw-nx `docs/platform-notes.md` (someone measured this on the console; do not re-derive it):

- Homebrew gets **~3.2 GB heap**, ~1.4–1.5 GB of it budgetable to the GPU. `svcGetInfo(UsedMemorySize)` reports the
  whole heap, so it can't be used as a free-memory gauge.
- **3 of 4 cores** usable (core mask `0x7`), 1020 MHz at stock. Handheld GPU starts at 307.2 MHz; the program may ask
  for an official 460.8 MHz config (`0x92220008`).
- Threads only yield to same-priority threads at priority **0x3B**. `std::thread::detach()` closes the app.
- Presentation limits: **one Vulkan queue, three swapchain images, FIFO and IMMEDIATE only**.
- NVK: fence checks and queue submits are syscalls; GPU allocations are slow and capped in number.
- Horizon caps the number of memory mappings, and libnx has **one** exception stack for the whole process.

## Work items, in dependency order

### M0 — toolchain + console round-trip
- devkitA64 + libnx + `switch-*` portlibs installed on the build box.
- `hello-switch` NRO (libnx, clears the screen, prints heap + clock info) built and run from the SD card by the user.
- **Exit:** the user sees the framebuffer test on the console and can report the values.

### M1 — Vulkan spike on hardware (the risk that decides the project)
- Build the NVK SDK out of `danfromtico/mesa-switch` (Docker route or the Linux route from nfsmw-nx
  `docs/building-linux.md`), producing `libvulkan.a` + headers for devkitA64.
- `vulkan-spike`: minimal NRO, `vk_icd`-less: `vkCreateInstance` → `VkViSurfaceCreateInfoNN` on
  `nwindowGetDefault()` → clear colour → present, plus a dump of `VkPhysicalDeviceProperties`,
  `VK_EXT_memory_budget`, and the format/extension list OpenTDU needs (`VK_EXT_extended_dynamic_state`,
  `VK_EXT_shader_demote_to_helper_invocation`, `VK_EXT_hdr_metadata`, ASTC/HDR formats).
- **Exit:** coloured frames on the console, log written to `sdmc:/switch/opentdu/vk-spike.log`.

### M2 — SDL3 with a Switch backend
- Fork SDL3 on top of `p-sam/SDL` branch `switch-sdl-3.4.12-audout` (video via NWindow, audio via audout, HID
  pads — the PPSSPP stack), then add what OpenTDU needs and upstream lacks:
  - `SDL_Switch_CreateVulkanSurface()` → `vkCreateViSurfaceNN` (upstream SDL3 has no Switch video driver at all *
    (verified: upstream `src/video` has `n3ds`, `vita`, no `switch`)).
  - Vulkan entry points resolved through the driver's `vkGetInstanceProcAddr` — there is **no loader and no
    `libvulkan.so`** on Horizon, so `volkInitialize()` (dlopen) must become `volkInitializeCustom(...)`.
- **Exit:** SDL test app creates an SDL window and presents through Vulkan on hardware.

### M3 — the engine compiles and links for Horizon
- Add a `switch` platform branch to `CMakeLists.txt` (`OTDU_SWITCH`, devkitA64 toolchain file, `-march=armv8-a+crc+crypto
  -mtune=cortex-a57 -mtp=soft`), NRO target + romfs (`opentdu_data`, 60 MB), `source/switch/entry_point.cpp`.
- Third-party for Horizon: SDL (our fork), imgui (SDL3 backend), zlib, Jolt, asio, volk, VMA, cityhash, stb, minimp3,
  opus. Turn **off** for v1: `OTDU_CRASH_REPORTER` (libnx owns exceptions), the mod importer host tool, online/voice.
- Compile out x86-only code paths; `source/x86_pointer_emulation.cpp` needs review (it emulates x86 pointer
  truncation for the original game's 32-bit assumptions — must be a no-op or a shim on aarch64).
- **Exit:** `opentdu.nro` links, `nm` shows `_start` at `0x0`, and it reaches `main()` on hardware.

### M4 — filesystem + first frames
- libnx has no `chdir`, and the engine opens assets with **relative** paths (`std::ifstream` in
  `source/filesystem/file_direct_access.cpp`). Introduce one asset-root prefix in that module
  (`sdmc:/switch/opentdu/`) instead of touching every call site; keep `opentdu_data` in romfs and read game data
  from the SD card.
- Saves/settings to `sdmc:/switch/opentdu/saves/`.
- **Exit:** first launch asset-extraction screen completes on the console; the menu draws.

### M5 — playable loop
- Input: the game's own binding layer (keyboard/mouse) gets a Switch pad profile; UI navigation with the pad and
  touch. `source/input/devices/*` is where SDL keyboard/mouse/joystick are consumed.
- Threads: create once, never `detach()`, everything at priority 0x3B.
- Clocks: request the 460.8 MHz GPU config in handheld; leave docked alone.
- **Exit:** freeride at a stable frame rate with the pipeline cache warm.

### M6 — performance
- Measure with the console in title takeover, GPU at stock docked 768 MHz. Streaming off the SD card (UHS) is the
  first suspect for stutter, not the GPU; the pipeline cache must live on the SD card or first-visit stalls return
  every boot.

## Build topology

- **Build box:** this WSL machine (devkitA64 + cross compilers, no GPU) produces the NROs. The user's M4 Mac is
  optional for local iteration (Docker Desktop + `devkitpro/devkita64`), but nothing depends on it.
- **Transfer:** user copies the NRO to `sdmc:/switch/opentdu/`, runs it in title takeover, sends back
  `opentdu.log` and a screenshot.
- **Iteration loop:** I change code here → build → hand over the NRO → user runs → log comes back. Nothing gets
  flashed to the console beyond the SD card.

## Open questions to settle before M3

1. Does `opentdu_data` (60 MB romfs) plus the game's loose files fit the read patterns the engine expects, or does it
   want a writable directory for the extraction step? (Check `gs_boot_datas.cpp` / `gs_dirty_disk.cpp`.)
2. How much of asio/opus is reachable without the online subsystem initialised — can it be compiled out cleanly?
3. `x86_pointer_emulation.cpp`: which behaviour actually depends on it (probably the original game's 32-bit pointer
   tricks in the AI/world code)?

## Licences

OpenTDU's repository has **no licence file** (GitHub reports none), which limits redistribution of a patched
binary but not personal builds. `mesa-switch`/NVK is Mesa-derived (MIT for NVK, with the Horizon backend added);
Mesa's licence terms apply to the static driver linked into the NRO. Keep game data out of anything published.
