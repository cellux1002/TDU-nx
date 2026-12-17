# Open Test Drive Unlimited (OpenTDU)
[![Windows (x86_x64)](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/actions/workflows/build_windows.yml/badge.svg)](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/actions/workflows/build_windows.yml) [![Linux (x86_64)](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/actions/workflows/build_linux.yml/badge.svg)](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/actions/workflows/build_linux.yml) [![macOS (arm64)](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/actions/workflows/build_darwin.yml/badge.svg)](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/actions/workflows/build_darwin.yml)

Source port of Test Drive Unlimited PC (TDU) (MC 1.66A)

The goal of this project is to create a new client fixing various issues encountered on modern systems (AI, rendering, security, etc.) as well as providing cross-platform compatibility.

**This project is not a replacement for the game (you still need to own a legal copy); and does not provide any game assets!**

<img src="/screenshots/carshowcase_exige.jpg" alt="GMCarShowcase" width="256" height="144"> <img src="/screenshots/worldviewer_3.jpg" alt="GMSandbox" width="256" height="144"> <img src="/screenshots/freeride.jpg" alt="GMFreeride" width="256" height="144"> <img src="/screenshots/login.jpg" alt="GMLogin" width="256" height="144"> <img src="/screenshots/cinviewer.jpg" alt="GMCinViewer" width="256" height="144"> <img src="/screenshots/boattour.jpg" alt="GMBoatTour" width="256" height="144"> <img src="/screenshots/living.jpg" alt="GMLiving" width="256" height="144"> <img src="/screenshots/garage.jpg" alt="GMGarage" width="256" height="144"> <img src="/screenshots/cockpit.jpg" alt="GMFreeride (cockpit)" width="256" height="144"> 

## Status
This project is feature complete. Only debug leftovers and proprietary SDK code (e.g. Havok or Gamespy SDK) were omitted.

Regular updates/screenshots can be found in this [thread](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/discussions/175).

## Playing

### Requirements
* A legal copy of Test Drive Unlimited (PC)
* GPU supporting Vulkan 1.2 (or newer)
* *Windows 7/8:* use the `Win7` builds with the latest Microsoft Visual C++ Redistributable installed
* *Windows 10 or newer* with the latest Microsoft Visual C++ Redistributable installed
* *Linux* x86_64 (glibc 2.35 or newer; e.g. Ubuntu 22.04, Debian 12)
* *macOS 11* or newer (Apple Silicon)

### Download
Latest stable binary can be found here: [https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/releases/tag/v0.2](https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/releases/tag/v0.2).

Nightly binaries are also available here: [https://github.com/opentestdriveunlimited/opentestdriveunlimited/releases](https://github.com/opentestdriveunlimited/opentestdriveunlimited/releases). 

### Installation
Extract the archive to your TestDriveUnlimited folder.
*macOS:* make sure to unquarantine the application prior first run (`xattr -dr com.apple.quarantine OpenTDU.app`),

#### TDU Platinum installation (optional)
TDU Platinum can be installed as a standalone mod (main benefits: automatically handles `-bigbnk`, does not overwrite your original installation). Using `opentdu_modinstaller`, select the extracted TDU Platinum archive and follow the instructions on screen. Once installed, the mod can be enabled or disabled in the mod manager (from the main menu, Options > OpenTDU > Mods).

If two enabled local packs supply the same file, the later section in `opentdu_data/mods/mods.ini` wins. Place the Platinum section first and a sound or race replacement below it. Both packs still supply their other files.

#### Xbox360 DLC installation
Using `opentdu_modinstaller`, select your XboxLive DLC backup (STFS binary) and follow the instructions on screen. Once installed, the mod can be enabled or disabled in the mod manager (from the main menu, Options > OpenTDU > Mods).

### Save/log/crashlog location
| Platform | User data folder |
| ----------- | ----------- |
| Windows | `%USERPROFILE%\Documents\Test Drive Unlimited\` |
| Linux | `~/Test Drive Unlimited/` |
| macOS | `~/Library/Application Support/Test Drive Unlimited/` |

| File/folder name | Content |
| ----------- | ----------- |
| `opentdu.log` | Game log (note: can be redirected using `-log`) |
| `crashes/` | Crash reports |
| `cache/generated/` | Assets generated on first launch (extracted .ini files, patched UI movies, far impostors, etc.) |
| `cache/pso_cache.bin` | Vulkan PSO cache |

## Building
Only needed if you want to modify or contribute to OpenTDU.

### Dependencies
* CMake (3.15 or newer)
* C++17 compiler (eg. clang; gcc or MSVC)
* Vulkan SDK (1.3.204.0 or newer)

### Build instructions
1. Clone the code using: `git clone --recursive git@github.com:opentestdriveunlimited/OpenTestDriveUnlimited.git`
2. Run the build script for your host platform (`build_win.bat x64` for **Windows** or `build_unix.sh` for **Linux or macOS**)

## Command Line Arguments
### Debug
| Command | Description |
| ----------- |  ----------- |
| -fps | Enable FPS counter |
| -pos | Enable debug position text overlay |
| -break_on_assert_failure | Trigger debug breakpoint on assert failure |
| -disable_assert | Disable assert log/debug break |
| -norunlock | Disable single game instance run lock |
| -car (id) | Override the local player car in world game modes (e.g. freeride) with a car database ID |
| -silent | Disable logging (stdout, outpudebug and file) | 
| -log (path) | Redirect game logs to a specific file (default: opentdu.log in the user data folder) |
| -nolog | Disable logging to file (note: does not disable stdout/outputdebug) |
| -logtransient | Write transient log to file |
| -verbose | Enable verbose (aka Debug) logging. Adds significant runtime overhead |
| -nofocuspause | Disable automatic pause trigger on window focus loss (eg. after Alt+Tab). Useful for data capture (like GPU frame capture) |
| -notraffic | Disable AI traffic (all GMs) |
| -tod (hh:mm) | Set initial time of the day (note: does not freeze weather clock) |

### Game
| Command | Description |
| ----------- |  ----------- |
| -gm (id) | Launch game with a specific game mode (see eGameMode) |
| -worldviewer | Launch world viewer |
| -carshowcase | Launch car showcase (alias for '-gm 7') |
| -cinviewer | Launch cinematic viewer (alias for '-gm 20') |
| -freeride | Launch freeride (alias for '-gm 1') |
| -login | Launch login screen (alias for '-gm 24') |
| -profile (name) | Launch game with a specific profile (must match savegame name) |
| -bigbnk (body,interior,rims,traffic) | Expand the vehicle display pool for mods with large banks (default: 12.25, 25, 2.25, 4.25 MiB) |


### Video
| Command | Description |
| ----------- |  ----------- |
| -w | Enable windowed mode |
| -vbl (value) | Set target vsync blank |
| -vk_enable_validation_layer | Create Vulkan render device with validation layer enabled |
| -maxfps (fps) | Set framecap (0: unlimited) (default: 0) |
| -vanilla_loginscreen | Disable 3D realtime login menu (fallbacks to the original login screen) |
| -safemode | Fallbacks to the lowest graphics presets possible |

### Online
| Command | Description |
| ----------- |  ----------- |
| -orb | Override ORB address for online login |
| -nopub | Disable GSPub |

## Debug Shortcuts
- F1 - Engine debug menu (services + managers)
- F2 - Pause simulation
- F3 - Active game mode debug menu
- F5 - Toggle remastered graphics
