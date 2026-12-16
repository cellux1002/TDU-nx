# TDU-nx — agent notes (Nintendo Switch port)

Unofficial Switch port of Test Drive Unlimited (MC 1.66A), built on OpenTDU.
Layout, history and Switch notes: `docs/switch/STATE.md`, `docs/switch/PORT-PLAN.md`.

## Build

```bash
./scripts/build.sh
```

- Runs inside the Docker image `tdu-nx-build` (Dockerfile in `docker/`);
  nothing is installed on the host. Result: `build/bin/tdu-nx.nro`.
- Optional limits (MacBook Air heat): `DOCKER_CPU=2 NINJA_JOBS=2 ./scripts/build.sh`.
- Do not run two builds at the same time.
- Needs `nvk-sdk/` next to the source tree (untracked, ~126 MB) — see BUILD.md.

## Push to the Switch

**The Switch must be in hbmenu's netloader: a human has to press
hbmenu → B → Y ("waiting for nxlink"). An agent cannot do that step.**

Then:

```bash
./scripts/push.sh                 # default Switch IP 192.168.0.28
./scripts/push.sh 192.168.0.29    # or pass the IP
```

- Starts a small python TCP relay on the Mac (`scripts/lan-relay.py`) and runs
  `nxlink` in the container via `host.docker.internal`.
- On success it prints `starting server` / `server active ...` and streams the
  app's live log (stdout/stderr) until the app exits (Ctrl+C stops it).
- `Invalid response` → the Switch is not on the B→Y screen: press B→Y again.
- `--no-stdio` = upload without the log stream.
- Push only after a successful build.

## What lives where

- `source/switch/` — libnx entry point, POSIX shims, debug helpers. All Switch
  changes are guarded with `OTDU_SWITCH`.
- `third_party/SDL` — vendored SDL3 fork (Switch video/audio, Vulkan surface).
- `nvk-sdk/` — loaderless NVK `libvulkan.a` + headers (untracked).
- SD card layout: `sdmc:/switch/tdu-nx.nro` + `sdmc:/switch/tdu-nx/` (TDU data).
- Version: the port has its own version (`TDU_NX_VERSION` in
  `source/tdu_instance.cpp` + `TDU_NX_NACP_VERSION` in
  `scripts/in-container-build.sh`), independent of upstream OpenTDU.
- Switch builds use `-fsigned-char` (CMakeLists, `OTDU_SWITCH` block): the
  decompiled code assumes x86 signed `char` (bank directory trie, UTF-8,
  Flash colour transforms). Don't remove it.
- Diagnostics are kept on purpose (switch-only `GMIntro dbg`, rate-limited
  cinematic-loader warnings) — useful for ongoing hardware bring-up.
