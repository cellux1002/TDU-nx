cmake_minimum_required( VERSION 3.15 )
cmake_policy( VERSION 3.15 )
if ( POLICY CMP0147 )
    cmake_policy( SET CMP0147 NEW )
endif()

project( OpenTestDriveUnlimited )

set_property( GLOBAL PROPERTY USE_FOLDERS ON )

set( OTDU_BASE_FOLDER "${CMAKE_SOURCE_DIR}" )
if ( CMAKE_SYSTEM_NAME STREQUAL "iOS" )
    set( OTDU_IOS TRUE )
    if ( CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator" )
        set( OTDU_IOS_SDK "iphonesimulator" )
    else()
        set( OTDU_IOS_SDK "iphoneos" )
    endif()
    set( OTDU_BIN_FOLDER "${OTDU_BASE_FOLDER}/build/bin_${OTDU_IOS_SDK}" )
    set( OTDU_HOST_TOOLS_FOLDER "${OTDU_BASE_FOLDER}/build/bin" CACHE PATH "Folder holding the host build of the OpenTDU tools" )
else()
    set( OTDU_IOS FALSE )
    set( OTDU_BIN_FOLDER "${OTDU_BASE_FOLDER}/build/bin" )
endif()
set( OTDU_SRC_FOLDER "${OTDU_BASE_FOLDER}/source" )
set( OTDU_RSC_FOLDER "${OTDU_BASE_FOLDER}/resources" )
set( OTDU_THIRDPARTY_FOLDER "${OTDU_BASE_FOLDER}/third_party" )

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_CXX_EXTENSIONS OFF)

set( CMAKE_RUNTIME_OUTPUT_DIRECTORY  ${OTDU_BIN_FOLDER} )
set( CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG ${OTDU_BIN_FOLDER} )
set( CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE ${OTDU_BIN_FOLDER} )
set( CMAKE_RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL ${OTDU_BIN_FOLDER} )
set( CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${OTDU_BIN_FOLDER} )

set( OTDU_DEVBUILD ON CACHE BOOL "Build with developer features (logging, devmenu, etc.)" )
set( OTDU_VERBOSE_LOG OFF CACHE BOOL "Enable verbose logging. May slow down the client" )
set( OTDU_USE_LIBBINKDEC ON CACHE BOOL "Use libbinkdec for .bik playback" )
set( OTDU_USE_SDL ON CACHE BOOL "Use SDL for window management" )
set( OTDU_USE_IMGUI ON CACHE BOOL "Use imgui for debug gui" )
set( OTDU_USE_JOLT ON CACHE BOOL "Use Jolt for physics" )
set( OTDU_TARGET_WIN7 OFF CACHE BOOL "Target legacy Windows 7 (Win32/x64) API level" )
set( OTDU_BUILD_DATA ON CACHE BOOL "Compile the shader cache and pack the built-in mods (platform agnostic)" )
set( OTDU_SERVER_ONLY OFF CACHE BOOL "Only build the online server" )
set( OTDU_SWITCH OFF CACHE BOOL "Build for Nintendo Switch (Horizon, devkitA64)" )

if ( OTDU_SWITCH )
    set( OTDU_CRASH_REPORTER OFF CACHE BOOL "" FORCE )
    set( OTDU_BUILD_DATA OFF CACHE BOOL "" FORCE )
    # Build libbinkdec from source (see Bink Decoder section below).
    set( OTDU_USE_LIBBINKDEC ON CACHE BOOL "" FORCE )
    set( OTDU_NVK_SDK "${OTDU_BASE_FOLDER}/nvk-sdk" CACHE PATH "Loaderless NVK SDK prefix (contains lib/libvulkan.a)" )
    # The decompiled game code assumes x86 'char' is signed (bank directory
    # trie, UTF-8 helpers compare chars < 0). AArch64 'char' is unsigned by
    # default, which breaks those paths.
    add_compile_options( -fsigned-char )
    # newlib hides POSIX decls (posix_memalign, strcasecmp, ...) unless this is set.
    add_compile_definitions( _POSIX_C_SOURCE=200809L _DEFAULT_SOURCE )
    # Horizon has no serial ports; asio's serial_port code pulls <termios.h>
    # (whose sys/termios.h newlib doesn't ship for aarch64-none-elf).
    add_compile_definitions( ASIO_DISABLE_SERIAL_PORT )
    # newlib hides Linux-only errnos (ESHUTDOWN etc.) behind this; asio needs them.
    add_compile_definitions( __LINUX_ERRNO_EXTENSIONS__ )
    # Vulkan headers come from SDL's bundled khronos headers (no Vulkan SDK on Horizon).
    include_directories( "${OTDU_THIRDPARTY_FOLDER}/SDL/src/video/khronos" )
    # Our <sys/uio.h> shim and other switch compat headers.
    include_directories( "${OTDU_SRC_FOLDER}/switch" )
    # Tee every engine log line to stdout so the nxlink console streams it live.
    # Only logger.cpp needs it — avoids a full-rebuild compile-definition change.
    set_source_files_properties( "${OTDU_SRC_FOLDER}/core/logger.cpp"
        PROPERTIES COMPILE_DEFINITIONS OTDU_LOG_STDOUT )
endif()

if ( MSVC )
    # Disable constexpr mutex ctor to allow backcompatibility with older versions of MSVC C++ redist
    # (see https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/issues/601)
    # Note: must stay at the top of the build script (to make sure this is applied to 3rd party libs too)
    add_compile_definitions( _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR )
endif()

if ( APPLE )
    set( OTDU_APPLE_BUNDLE ON CACHE BOOL "Build OpenTDU as an application bundle (OpenTDU.app)" )
    if ( OTDU_IOS AND NOT OTDU_APPLE_BUNDLE )
        message( FATAL_ERROR "iOS builds require OTDU_APPLE_BUNDLE" )
    endif()
endif()

if ( ${OTDU_DEVBUILD} )
    set( OTDU_CRASH_REPORTER_DEFAULT OFF )
else()
    set( OTDU_CRASH_REPORTER_DEFAULT ON )
endif()
set( OTDU_CRASH_REPORTER ${OTDU_CRASH_REPORTER_DEFAULT} CACHE BOOL "Enable crash dump and generate separate debug symbols at compile time" )

set( OTDU_GFX_API "OTDU_VULKAN" CACHE STRING "Graphics backend to target" )
set_property(CACHE OTDU_GFX_API PROPERTY STRINGS OTDU_VULKAN )
add_definitions( -D"${OTDU_GFX_API}" )

if ( ${OTDU_DEVBUILD} )
    add_definitions( -DOTDU_DEVBUILD )
    add_compile_definitions( OTDU_RSC_FOLDER_PATH="${OTDU_RSC_FOLDER}" )
endif()

if ( ${OTDU_VERBOSE_LOG} )
    add_definitions( -DOTDU_VERBOSE_LOG )
endif()

if ( ${OTDU_USE_LIBBINKDEC} )
    add_definitions( -DOTDU_USE_LIBBINKDEC )
endif()

if ( ${OTDU_USE_SDL} )
    add_definitions( -DOTDU_USE_SDL )

    set(SDL_DUMMYCAMERA OFF)
    set(SDL_EXAMPLES_LINK_SHARED OFF)
    set(SDL_TESTS_LINK_SHARED OFF)
    set(SDL_RENDER_GPU OFF)
    set(SDL_RENDER_METAL OFF)
    set(SDL_RENDER_VULKAN OFF)
    set(SDL_RENDER_D3D11 OFF)
    set(SDL_RENDER_D3D12 OFF)
    if ( NOT OTDU_SWITCH )
        set(SDL_OPENGL OFF)
        set(SDL_OPENGLES OFF)
    endif()
    if ( OTDU_SWITCH )
        set(SDL_VULKAN ON)
    endif()
    set(SDL_METAL OFF)
    set(SDL_SHARED OFF)
    set(SDL_STATIC ON)

    if ( NOT OTDU_SERVER_ONLY )
        add_subdirectory( "${OTDU_THIRDPARTY_FOLDER}/SDL" EXCLUDE_FROM_ALL )
        if ( MSVC )
            target_compile_options( SDL3-static PRIVATE /MP )
        endif()
    endif()
endif()

# Opus (player voice chat)
if ( NOT OTDU_SERVER_ONLY )
    set( OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE )
    set( OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE )
    set( OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE )
    set( OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE )
    set( OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE )
    add_subdirectory( "${OTDU_THIRDPARTY_FOLDER}/opus" EXCLUDE_FROM_ALL )
endif()

if ( ${OTDU_USE_IMGUI} )
    add_definitions( -DOTDU_USE_IMGUI )
endif()

if ( ${OTDU_USE_JOLT} )
    add_definitions( -DOTDU_USE_JOLT )

    set(JPH_USE_DX12 OFF)
    set(JPH_USE_MTL OFF)
    set(JPH_USE_VK OFF)
    set(JPH_BUILD_SHARED_LIBS OFF)
    set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF)
    set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF)

    # Enable Jolt debug renderer in debug builds only.
    set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF)
    set(DEBUG_RENDERER_IN_DISTRIBUTION OFF)

    if ( OTDU_TARGET_WIN7 )
        # Disable unsupported SIMD instruction sets on Win7 
        foreach( OTDU_JOLT_ISA USE_SSE4_1 USE_SSE4_2 USE_AVX USE_AVX2 USE_AVX512 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD )
            set( ${OTDU_JOLT_ISA} OFF )
        endforeach()
    endif()

    if ( NOT OTDU_SERVER_ONLY )
        add_subdirectory( "${OTDU_THIRDPARTY_FOLDER}/JoltPhysics/Build" EXCLUDE_FROM_ALL )
        target_compile_definitions( Jolt PUBLIC "$<$<CONFIG:Debug>:JPH_DEBUG_RENDERER>" )
        if ( OTDU_SWITCH )
            # Horizon: use Jolt's console path (Jolt/Core/PlatformBlue.h).
            target_compile_definitions( Jolt PUBLIC JPH_PLATFORM_BLUE )
        endif()
    endif()
endif()

set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} ${OTDU_BASE_FOLDER}/cmake_modules)

find_package(Git)
if (GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
                    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                    OUTPUT_VARIABLE OTDU_COMMIT_HASH)
    string(STRIP "${OTDU_COMMIT_HASH}" OTDU_COMMIT_HASH) # Remove trailing newline
    add_definitions( -DOTDU_COMMIT_HASH="${OTDU_COMMIT_HASH}" )

    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --is-shallow-repository
                    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                    OUTPUT_VARIABLE OTDU_GIT_SHALLOW
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-list --count HEAD
                    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                    OUTPUT_VARIABLE OTDU_BUILD_NUMBER
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
    if ( OTDU_GIT_SHALLOW STREQUAL "true" OR NOT OTDU_BUILD_NUMBER MATCHES "^[0-9]+$" )
        message( WARNING "Shallow or missing git history: build number set to 0 (use a full clone, e.g. fetch-depth: 0 in CI)" )
        set( OTDU_BUILD_NUMBER 0 )
    endif()
else()
    add_definitions( -DOTDU_COMMIT_HASH="???" )
    set( OTDU_BUILD_NUMBER 0 )
endif()
add_definitions( -DOTDU_BUILD_NUMBER="${OTDU_BUILD_NUMBER}" )
message( STATUS "OpenTDU build number: ${OTDU_BUILD_NUMBER}" )

# CMake Modules
include( ${OTDU_BASE_FOLDER}/cmake_modules/ide_filters.cmake )
if ( APPLE )
    include( ${OTDU_BASE_FOLDER}/cmake_modules/apple_bundle.cmake )
endif()

if ( WIN32 )
    add_definitions( -DOTDU_WIN32 )
elseif ( OTDU_IOS )
    add_definitions( -DOTDU_UNIX -DOTDU_MACOS -DOTDU_IOS )
elseif ( APPLE )
    add_definitions( -DOTDU_UNIX -DOTDU_MACOS )
elseif ( OTDU_SWITCH )
    # Horizon is POSIX (pthread/fopen/time/locale via newlib), so take the unix path
    # for the core/platform code and add OTDU_SWITCH for the switch-specific bits.
    add_definitions( -DOTDU_SWITCH -DOTDU_UNIX )
else()
    add_definitions( -DOTDU_UNIX )
endif()

if( MSVC )
    add_definitions( -DOTDU_MSVC -D_CRT_SECURE_NO_WARNINGS -D_SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING )
elseif( ${CMAKE_CXX_COMPILER_ID} STREQUAL "Clang" OR ${CMAKE_CXX_COMPILER_ID} STREQUAL "AppleClang" )
    add_definitions( -DOTDU_CLANG )
elseif( ${CMAKE_CXX_COMPILER_ID} STREQUAL "GNU" )
    add_definitions( -DOTDU_GCC )
else()
    message("WARNING: Unknown compiler; project might fail to compile!")
endif()

include_directories( "${OTDU_SRC_FOLDER}" )
include_directories( "${OTDU_THIRDPARTY_FOLDER}" )

include_directories( "${OTDU_THIRDPARTY_FOLDER}/cityhash/" )
include_directories( "${OTDU_THIRDPARTY_FOLDER}/cityhash/src/" )

include_directories( "${OTDU_THIRDPARTY_FOLDER}/eigen" )
include_directories( "${OTDU_THIRDPARTY_FOLDER}/eigen/unsupported" ) # Required for EulerAngles calc
add_definitions( -DEIGEN_MAX_ALIGN_BYTES=16 )

include_directories( SYSTEM "${OTDU_THIRDPARTY_FOLDER}/asio/include" )
add_definitions( -DASIO_STANDALONE -DASIO_NO_DEPRECATED )

if ( OTDU_SERVER_ONLY )
    include_directories( "${OTDU_THIRDPARTY_FOLDER}/SDL/include" ) # pch.h includes SDL3/SDL.h unconditionally
    add_subdirectory( server )
    return()
endif()

file( GLOB OTDU_SRC "${OTDU_SRC_FOLDER}/tdu_instance.cpp"
                    "${OTDU_SRC_FOLDER}/gs_pub.cpp"
                    "${OTDU_SRC_FOLDER}/ai/gs_ai.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_map.cpp"
                    "${OTDU_SRC_FOLDER}/ai/roadmap_upgrader.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_iterator.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_shape.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_config.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_bot_manager.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_cop_manager.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_bot_personality.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_debug_race.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_debug_draw.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_nav_opponent.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_nav_cinematic.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_nav_trainer.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_oriented_box.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_pool_traffic.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_sim_bubble.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_spawn_request.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_locomotion.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_nav_path.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_opt_path.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_path_optimiser.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_obstacles.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_behaviour.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_controller.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_ctrl_gps.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_nav_traffic.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_fsm.cpp"
                    "${OTDU_SRC_FOLDER}/ai/pid_ctrl.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_vehicle.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_pedestrians.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_game_session.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_pool.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_path.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_buckets.cpp"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_query.cpp"
                    "${OTDU_SRC_FOLDER}/audio/gs_audio.cpp"
                    "${OTDU_SRC_FOLDER}/audio/vehicle/gs_vehicle_sound.cpp"
                    "${OTDU_SRC_FOLDER}/audio/gs_ambiance.cpp"
                    "${OTDU_SRC_FOLDER}/audio/ambiance_environment.cpp"
                    "${OTDU_SRC_FOLDER}/audio/radio/gs_radio.cpp"
                    "${OTDU_SRC_FOLDER}/audio/radio/gs_radio_pc.cpp"
                    "${OTDU_SRC_FOLDER}/audio/radio/radio_mp3_reader.cpp"
                    "${OTDU_SRC_FOLDER}/audio/radio/radio_station.cpp"
                    "${OTDU_SRC_FOLDER}/audio/radio/radio_stream_player.cpp"
                    "${OTDU_SRC_FOLDER}/audio/radio/radio_title.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/audio_sound_resource.cpp"
                    "${OTDU_SRC_FOLDER}/core/arg_parser.cpp"
                    "${OTDU_SRC_FOLDER}/core/logger.cpp"
                    "${OTDU_SRC_FOLDER}/core/crash_reporter.cpp"
                    "${OTDU_SRC_FOLDER}/core/crash_reporter_unix.cpp"
                    "${OTDU_SRC_FOLDER}/core/crash_reporter_win32.cpp"
                    "${OTDU_SRC_FOLDER}/core/event.cpp"
                    "${OTDU_SRC_FOLDER}/core/mutex.cpp"
                    "${OTDU_SRC_FOLDER}/core/thread.cpp"
                    "${OTDU_SRC_FOLDER}/core/frame_hitch_tracker.cpp"
                    "${OTDU_SRC_FOLDER}/core/notifier.cpp"
                    "${OTDU_SRC_FOLDER}/core/hash/sha256.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/gs_playerdata.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/user_profile.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/opentdu_settings.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/opentdu_flags.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/local_player_data.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/driver.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/achievement_checks.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/achievements_data.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/achievement_popup.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/player_save.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_car_reserve.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_ebay_state.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_garage.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_input_bindings.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_avatar.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_extra_challenges.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_item_table.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_mailbox.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_news.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_ranking.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_road_discovery.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/saved_string_table.cpp"
                    "${OTDU_SRC_FOLDER}/flash/gs_flash.cpp"
                    "${OTDU_SRC_FOLDER}/flash/bank/bank_common_flash.cpp"
                    "${OTDU_SRC_FOLDER}/flash/bank/bank_flash.cpp"
                    "${OTDU_SRC_FOLDER}/flash/mng_fade.cpp"
                    "${OTDU_SRC_FOLDER}/flash/mng_flash.cpp"
                    "${OTDU_SRC_FOLDER}/flash/modal_message_box.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_player.cpp"
                    "${OTDU_SRC_FOLDER}/flash/entities/flash_list.cpp"
                    "${OTDU_SRC_FOLDER}/flash/entities/flash_list_parameters.cpp"
                    "${OTDU_SRC_FOLDER}/flash/audio/flash_sounds.cpp"
                    "${OTDU_SRC_FOLDER}/flash/audio/gps_voice.cpp"
                    "${OTDU_SRC_FOLDER}/flash/mng_flash_localize.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_hud.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_gps.cpp"
                    "${OTDU_SRC_FOLDER}/game/bookmark/mng_bookmark.cpp"
                    "${OTDU_SRC_FOLDER}/game/bookmark/flash_list_bookmark.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_base.cpp"
                    "${OTDU_SRC_FOLDER}/game/game_cheats.cpp"
                    "${OTDU_SRC_FOLDER}/game/gm_base.cpp"
                    "${OTDU_SRC_FOLDER}/game/gm_scene.cpp"
                    "${OTDU_SRC_FOLDER}/game/gm_world.cpp"
                    "${OTDU_SRC_FOLDER}/game/boat_tour/gm_boat_tour.cpp"
                    "${OTDU_SRC_FOLDER}/game/jail/gm_jail.cpp"
                    "${OTDU_SRC_FOLDER}/game/online_replay/gm_online_replay.cpp"
                    "${OTDU_SRC_FOLDER}/game/demo/gm_demo_base.cpp"
                    "${OTDU_SRC_FOLDER}/game/demo/gm_intro_demo.cpp"
                    "${OTDU_SRC_FOLDER}/game/demo/gm_outro_demo.cpp"
                    "${OTDU_SRC_FOLDER}/game/map/gm_map.cpp"
                    "${OTDU_SRC_FOLDER}/game/map/mng_map_viewer.cpp"
                    "${OTDU_SRC_FOLDER}/game/map/mng_trac_road.cpp"
                    "${OTDU_SRC_FOLDER}/game/map/map_screenshot_bank.cpp"
                    "${OTDU_SRC_FOLDER}/game/estates/mng_houses.cpp"
                    "${OTDU_SRC_FOLDER}/game/estates/flash_list_houses.cpp"
                    "${OTDU_SRC_FOLDER}/game/club/flash_list_club.cpp"
                    "${OTDU_SRC_FOLDER}/game/club/gm_club.cpp"
                    "${OTDU_SRC_FOLDER}/game/club/mng_club.cpp"
                    "${OTDU_SRC_FOLDER}/game/club/scene_club.cpp"
                    "${OTDU_SRC_FOLDER}/game/estates/gm_estates.cpp"
                    "${OTDU_SRC_FOLDER}/game/drive_in/drive_in_challenge_list.cpp"
                    "${OTDU_SRC_FOLDER}/game/drive_in/gm_drive_in.cpp"
                    "${OTDU_SRC_FOLDER}/game/drive_in/scene_drive_in.cpp"
                    "${OTDU_SRC_FOLDER}/game/goodies/gm_goodies.cpp"
                    "${OTDU_SRC_FOLDER}/game/estates/scene_estates.cpp"
                    "${OTDU_SRC_FOLDER}/game/cinviewer/gm_cin_viewer.cpp"
                    "${OTDU_SRC_FOLDER}/game/cinviewer/flash_list_cin_viewer.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_flash_gm.cpp"
                    "${OTDU_SRC_FOLDER}/game/gs_base.cpp"
                    "${OTDU_SRC_FOLDER}/game/gs_intro_pool.cpp"
                    "${OTDU_SRC_FOLDER}/game/cinematic/cinematic_entity.cpp"
                    "${OTDU_SRC_FOLDER}/game/game_mechanism.cpp"
                    "${OTDU_SRC_FOLDER}/game/leaderboards_manager.cpp"
                    "${OTDU_SRC_FOLDER}/game/game_mechanism_player.cpp"
                    "${OTDU_SRC_FOLDER}/game/entity_mechanism.cpp"
                    "${OTDU_SRC_FOLDER}/game/game_object.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/gs_scenaric.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/scenaric_bank.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/avatar_manager.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/spots.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/mng_spots.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/event_parameters.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/ige_file.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/parameters/game_parameter.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/ik_offset_db.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/extra_challenge_cine_bank.cpp"
                    "${OTDU_SRC_FOLDER}/game/first_run_setup/gm_first_run_setup.cpp"
                    "${OTDU_SRC_FOLDER}/game/pso_collector/mng_pso_collector.cpp"
                    "${OTDU_SRC_FOLDER}/game/video_bumper/gm_video_bumper.cpp"
                    "${OTDU_SRC_FOLDER}/game/video_bumper/mng_video_bumper.cpp"
                    "${OTDU_SRC_FOLDER}/movie/mng_movie.cpp"
                    "${OTDU_SRC_FOLDER}/movie/gs_movie.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_ingame_menu.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_pedestrians.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_logo_display.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_net_resource.cpp"
                    "${OTDU_SRC_FOLDER}/game/car_showcase/flash_list_car_showcase.cpp"
                    "${OTDU_SRC_FOLDER}/game/car_showcase/mng_flash_car_showcase.cpp"
                    "${OTDU_SRC_FOLDER}/game/car_showcase/mng_showcase_car_control.cpp"
                    "${OTDU_SRC_FOLDER}/game/car_showcase/gm_car_showcase.cpp"
                    "${OTDU_SRC_FOLDER}/game/avatar_showcase/gm_avatar_showcase.cpp"
                    "${OTDU_SRC_FOLDER}/game/dressing/avatar_catalog_scene.cpp"
                    "${OTDU_SRC_FOLDER}/game/dressing/gm_dressing.cpp"
                    "${OTDU_SRC_FOLDER}/game/shop/flash_list_trade_in.cpp"
                    "${OTDU_SRC_FOLDER}/game/shop/gm_shop.cpp"
                    "${OTDU_SRC_FOLDER}/game/shop/mng_color_palette.cpp"
                    "${OTDU_SRC_FOLDER}/game/shop/scene_shop.cpp"
                    "${OTDU_SRC_FOLDER}/game/shop/shop_logic.cpp"
                    "${OTDU_SRC_FOLDER}/game/test_car/gm_test_car.cpp"
                    "${OTDU_SRC_FOLDER}/game/ai_trainer/gm_ai_trainer.cpp"
                    "${OTDU_SRC_FOLDER}/game/instant_challenge/gm_instant_challenge.cpp"
                    "${OTDU_SRC_FOLDER}/game/instant_challenge/mng_gme.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_time.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_instant_challenge.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_eliminator.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_penalty.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_out_of_zone.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_speed_gauge.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_speed_radar.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_race_hud.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/gm_mission.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/custom_race.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/map_cursor.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/mission_extra_challenge.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/mission_info.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/mng_blck_rds.cpp"
                    "${OTDU_SRC_FOLDER}/game/mission/mng_nav_path_display.cpp"
                    "${OTDU_SRC_FOLDER}/game/lobby/gm_lobby.cpp"
                    "${OTDU_SRC_FOLDER}/game/lobby/gm_lobby_base.cpp"
                    "${OTDU_SRC_FOLDER}/game/lobby/lobby_cameras.cpp"
                    "${OTDU_SRC_FOLDER}/game/lobby/lobby_list_games.cpp"
                    "${OTDU_SRC_FOLDER}/game/lobby/lobby_list_parameters.cpp"
                    "${OTDU_SRC_FOLDER}/game/lobby/lobby_list_vehicles.cpp"
                    "${OTDU_SRC_FOLDER}/game/lobby/mng_lobby.cpp"
                    "${OTDU_SRC_FOLDER}/game/lobby/mng_custom_race.cpp"
                    "${OTDU_SRC_FOLDER}/game/login/gm_login.cpp"
                    "${OTDU_SRC_FOLDER}/game/first_person_mode.cpp"
                    "${OTDU_SRC_FOLDER}/game/interior_interactors.cpp"
                    "${OTDU_SRC_FOLDER}/game/first_person_pointer.cpp"
                    "${OTDU_SRC_FOLDER}/game/scene_interior.cpp"
                    "${OTDU_SRC_FOLDER}/game/living/gm_living.cpp"
                    "${OTDU_SRC_FOLDER}/game/intro/gm_intro.cpp"
                    "${OTDU_SRC_FOLDER}/game/garage/gm_garage.cpp"
                    "${OTDU_SRC_FOLDER}/game/garage/scene_garage.cpp"
                    "${OTDU_SRC_FOLDER}/game/aftermarket/gm_aftermarket.cpp"
                    "${OTDU_SRC_FOLDER}/game/aftermarket/scene_aftermarket.cpp"
                    "${OTDU_SRC_FOLDER}/game/garage/flash_list_garage.cpp"
                    "${OTDU_SRC_FOLDER}/game/scene_car_park.cpp"
                    "${OTDU_SRC_FOLDER}/game/living/scene_living.cpp"
                    "${OTDU_SRC_FOLDER}/game/living/mng_collection.cpp"
                    "${OTDU_SRC_FOLDER}/game/living/mng_rankings.cpp"
                    "${OTDU_SRC_FOLDER}/game/living/flash_ranking_table.cpp"
                    "${OTDU_SRC_FOLDER}/game/living/mng_spot_picture.cpp"
                    "${OTDU_SRC_FOLDER}/game/living/trading_menu.cpp"
                    "${OTDU_SRC_FOLDER}/game/living/scene_trading.cpp"
                    "${OTDU_SRC_FOLDER}/game/living/flash_list_ebay.cpp"
                    "${OTDU_SRC_FOLDER}/game/freeride/gm_freeride.cpp"
                    "${OTDU_SRC_FOLDER}/game/freeride/mng_map_screenshot.cpp"
                    "${OTDU_SRC_FOLDER}/game/freeride/mng_screenshots.cpp"
                    "${OTDU_SRC_FOLDER}/game/freeride/mng_fr_meeting_ic.cpp"
                    "${OTDU_SRC_FOLDER}/game/freeride/mng_photo_mode.cpp"
                    "${OTDU_SRC_FOLDER}/game/freeride/photo_mode_effect.cpp"
                    "${OTDU_SRC_FOLDER}/game/freeride/flash_list_spots.cpp"
                    "${OTDU_SRC_FOLDER}/game/sandbox/gm_sandbox.cpp"
                    "${OTDU_SRC_FOLDER}/game/sandbox/camera_path_editor.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/base_entity.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_actor.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/local_player.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_life_set.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_cinematic.cpp"
                    "${OTDU_SRC_FOLDER}/game/cinematic/cin_res_collection.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_zone.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_spot_mesh.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_weather_desc.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_traffic_light.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_pedestrian.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_passenger.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_convoy.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_transporter.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_hitch_hiker.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_shopping_girl.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_driver.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_extra_challenge.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_aircraft.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_boat.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_interior.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_car_player.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_convoy.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_transporter.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_check_point.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_passenger_goodies.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_hitch_hiker.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_shopping_girl.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_aircraft_materials.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_itac.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_boat_tour.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_anm_set.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_flag.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_house_data.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_music_desc.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_pos_cam.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_shop_data.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_camera.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_locked_barrier.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_sound_emitter.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_sound_density.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_321go.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_aircraft_path.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_boat_path.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_pnj.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_micro.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_pedestrian_resources.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_volume.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/mng_actor.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/mng_dbg_scnrc.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/mng_life_set.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_factory.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/serialized_entities.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/bank_scene_arrays.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/bank_vehicle.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/car_desc.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/car_state.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_base.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_car_colors.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_car_common.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_car_state.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_car_display.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_brand_car.cpp"
                    "${OTDU_SRC_FOLDER}/game/gs_subtitles.cpp"
                    "${OTDU_SRC_FOLDER}/game/cinematic/gs_cinematics.cpp"
                    "${OTDU_SRC_FOLDER}/game/cinematic/cinematic_music_emitter.cpp"
                    "${OTDU_SRC_FOLDER}/game/cinematic/cinematic_voice_emitter.cpp"
                    "${OTDU_SRC_FOLDER}/game/cinematic/mng_cinematics.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_music.cpp"
                    "${OTDU_SRC_FOLDER}/game/mng_rental.cpp"
                    "${OTDU_SRC_FOLDER}/physics/gs_cloth_system.cpp"
                    "${OTDU_SRC_FOLDER}/game/avatar/gs_avatar.cpp"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_configuration.cpp"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_clothes.cpp"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_pool.cpp"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_part.cpp"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_layer.cpp"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_bnk.cpp"
                    "${OTDU_SRC_FOLDER}/game/gs_tutorial.cpp"
                    "${OTDU_SRC_FOLDER}/game/tutorial_hint.cpp"
                    "${OTDU_SRC_FOLDER}/input/gs_device.cpp"
                    "${OTDU_SRC_FOLDER}/database/gs_database.cpp"
                    "${OTDU_SRC_FOLDER}/database/port_strings.cpp"
                    "${OTDU_SRC_FOLDER}/system/gs_system.cpp"
                    "${OTDU_SRC_FOLDER}/system/gs_keyboard_pc.cpp"
                    "${OTDU_SRC_FOLDER}/system/gs_pc_options.cpp"
                    "${OTDU_SRC_FOLDER}/system/flash_list_keymap.cpp"
                    "${OTDU_SRC_FOLDER}/debug/gs_console.cpp"
                    "${OTDU_SRC_FOLDER}/debug/gs_debug.cpp"
                    "${OTDU_SRC_FOLDER}/debug/gs_profile.cpp"
                    "${OTDU_SRC_FOLDER}/debug/debug_streaming.cpp"
                    "${OTDU_SRC_FOLDER}/debug/debug_object_picker.cpp"
                    "${OTDU_SRC_FOLDER}/debug/debug_car_picker.cpp"
                    "${OTDU_SRC_FOLDER}/debug/debug_graph.cpp"
                    "${OTDU_SRC_FOLDER}/debug/ed_debug_text.cpp"
                    "${OTDU_SRC_FOLDER}/config/gs_config.cpp"
                    "${OTDU_SRC_FOLDER}/config/audio.cpp"
                    "${OTDU_SRC_FOLDER}/config/device.cpp"
                    "${OTDU_SRC_FOLDER}/config/fx.cpp"
                    "${OTDU_SRC_FOLDER}/config/game.cpp"
                    "${OTDU_SRC_FOLDER}/config/physics.cpp"
                    "${OTDU_SRC_FOLDER}/config/radio.cpp"
                    "${OTDU_SRC_FOLDER}/config/replay.cpp"
                    "${OTDU_SRC_FOLDER}/config/system.cpp"
                    "${OTDU_SRC_FOLDER}/online/gs_online.cpp"
                    "${OTDU_SRC_FOLDER}/online/p2p_car.cpp"
                    "${OTDU_SRC_FOLDER}/online/p2p_freeride_mgr.cpp"
                    "${OTDU_SRC_FOLDER}/online/game_session_online.cpp"
                    "${OTDU_SRC_FOLDER}/online/p2p_game_service.cpp"
                    "${OTDU_SRC_FOLDER}/online/p2p_net_stats.cpp"
                    "${OTDU_SRC_FOLDER}/online/p2p_replication_stats.cpp"
                    "${OTDU_SRC_FOLDER}/online/p2p_news_popup.cpp"
                    "${OTDU_SRC_FOLDER}/online/replay_server_manager.cpp"
                    "${OTDU_SRC_FOLDER}/online/online_services.cpp"
                    "${OTDU_SRC_FOLDER}/online/lobby_network_service.cpp"
                    "${OTDU_SRC_FOLDER}/online/lobby_session_client.cpp"
                    "${OTDU_SRC_FOLDER}/online/spectator_controller.cpp"
                    "${OTDU_SRC_FOLDER}/online/ranking_request.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_socket.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_dbgcom.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_proxy_protocol.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_proxy.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_rpc.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_action.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_netbuffer.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_resource_orb.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_config.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_session_master.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_ranking.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_check.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_friends.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_ebay.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_news.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_team.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_custom_challenge.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_replay_stream.cpp"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_gps_tracker.cpp"
                    "${OTDU_SRC_FOLDER}/core/crypto/blowfish.cpp"
                    "${OTDU_SRC_FOLDER}/physics/gs_physics.cpp"
                    "${OTDU_SRC_FOLDER}/physics/jolt_debug_renderer.cpp"
                    "${OTDU_SRC_FOLDER}/physics/gs_physicsfx.cpp"
                    "${OTDU_SRC_FOLDER}/physics/physics_config.cpp"
                    "${OTDU_SRC_FOLDER}/physics/physics_dynamic_controller.cpp"
                    "${OTDU_SRC_FOLDER}/physics/physics_factory.cpp"
                    "${OTDU_SRC_FOLDER}/physics/replay.cpp"
                    "${OTDU_SRC_FOLDER}/physics/havok/havok_container.cpp"
                    "${OTDU_SRC_FOLDER}/physics/havok/havok_packfile.cpp"
                    "${OTDU_SRC_FOLDER}/physics/havok/havok_heightfield_agent.cpp"
                    "${OTDU_SRC_FOLDER}/physics/havok/havok_to_jolt.cpp"
                    "${OTDU_SRC_FOLDER}/render/gs_render.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/gs_camera.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_base.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_game.cpp"
                    "${OTDU_SRC_FOLDER}/render/2dm.cpp"
                    "${OTDU_SRC_FOLDER}/render/2db.cpp"
                    "${OTDU_SRC_FOLDER}/render/bitmap_helpers.cpp"
                    "${OTDU_SRC_FOLDER}/render/3dd.cpp"
                    "${OTDU_SRC_FOLDER}/render/3dg.cpp"
                    "${OTDU_SRC_FOLDER}/render/uva.cpp"
                    "${OTDU_SRC_FOLDER}/render/frustum.cpp"
                    "${OTDU_SRC_FOLDER}/render/material.cpp"
                    "${OTDU_SRC_FOLDER}/render/material_upgrader.cpp"
                    "${OTDU_SRC_FOLDER}/render/scene_upgrader.cpp"
                    "${OTDU_SRC_FOLDER}/render/geometry_upgrader.cpp"
                    "${OTDU_SRC_FOLDER}/render/mng_number.cpp"
                    "${OTDU_SRC_FOLDER}/render/mng_font_players.cpp"
                    "${OTDU_SRC_FOLDER}/render/mng_env_map.cpp"
                    "${OTDU_SRC_FOLDER}/render/mng_cam_gps.cpp"
                    "${OTDU_SRC_FOLDER}/render/mng_shadow.cpp"
                    "${OTDU_SRC_FOLDER}/render/mng_reflection.cpp"
                    "${OTDU_SRC_FOLDER}/render/render_scene.cpp"
                    "${OTDU_SRC_FOLDER}/render/render_file.cpp"
                    "${OTDU_SRC_FOLDER}/render/render_target.cpp"
                    "${OTDU_SRC_FOLDER}/render/texture_cache.cpp"
                    "${OTDU_SRC_FOLDER}/render/draw_list.cpp"
                    "${OTDU_SRC_FOLDER}/render/file_collection_2d.cpp"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_binary_cache.cpp"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_default.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_flash.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_lighting.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_terrain.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_paint.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_paint_normalmapped.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_paint_normalmapped2.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_materials.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_materials_worldspace.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_materials_tangentspace.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_uva.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_billboards.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_world_roads.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_skinning.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_world_buildings.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_world.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_world_foliage.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_impostors.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_weather_water.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_shadow.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_weather_sun.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_avatar.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_weather_clouds.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_interior.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_tire_skids.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_world_flags.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_details.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_traffic.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_ocean.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_dirt.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_postfx.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_bink.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_vehicle_common.inl"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_noise.inl"
                    "${OTDU_SRC_FOLDER}/render/postfx/gs_postfx.cpp"
                    "${OTDU_SRC_FOLDER}/render/gs_noise.cpp"
                    "${OTDU_SRC_FOLDER}/render/setup_node.cpp"
                    "${OTDU_SRC_FOLDER}/render/frame_graph.cpp"
                    "${OTDU_SRC_FOLDER}/render/particles/gs_particles.cpp"
                    "${OTDU_SRC_FOLDER}/render/particles/particle_instance.cpp"
                    "${OTDU_SRC_FOLDER}/render/particles/particle_file.cpp"
                    "${OTDU_SRC_FOLDER}/render/particles/particle_simulation.cpp"
                    "${OTDU_SRC_FOLDER}/render/particles/particle_sparkles.cpp"
                    "${OTDU_SRC_FOLDER}/render/particles/vehicle_particles.cpp"
                    "${OTDU_SRC_FOLDER}/render/vulkan/render_device.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/postfx_stack.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/postfx_instance.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/postfx_node.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/postfx_renderer.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_texture_sample.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_downscale.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_blit.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_blur.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_desaturate.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_fake_dof.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_glow_pause.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_hdri.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_luminance_filter.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_radial_blur.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_modulate.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_tonemap.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_light_streak.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_cubemap_to_sphere.cpp"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_envmap_scene.cpp"
                    "${OTDU_SRC_FOLDER}/win32/entry_point.cpp"
                    "${OTDU_SRC_FOLDER}/unix/entry_point.cpp"
                    "${OTDU_SRC_FOLDER}/switch/entry_point.cpp"
                    "${OTDU_SRC_FOLDER}/switch/posix_compat.cpp"
                    "${OTDU_SRC_FOLDER}/switch/spawn_profiler.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/gs_file.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/bank.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/binary.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/gs_boot_datas.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/file_handle.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/virtual_file_system.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/gs_dirty_disk.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/virtual_file_system.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/file_path_register.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/host_path.cpp"
                    "${OTDU_SRC_FOLDER}/world/gs_world.cpp"
                    "${OTDU_SRC_FOLDER}/world/otdu_lights.cpp"
                    "${OTDU_SRC_FOLDER}/world/details/gs_details.cpp"
                    "${OTDU_SRC_FOLDER}/world/details/tdu_detail.cpp"
                    "${OTDU_SRC_FOLDER}/world/details/road_patch.cpp"
                    "${OTDU_SRC_FOLDER}/world/details/birds.cpp"
                    "${OTDU_SRC_FOLDER}/world/details/papers.cpp"
                    "${OTDU_SRC_FOLDER}/world/details/particles.cpp"
                    "${OTDU_SRC_FOLDER}/world/gs_world_streaming.cpp"
                    "${OTDU_SRC_FOLDER}/world/streaming_manager.cpp"
                    "${OTDU_SRC_FOLDER}/world/sector_bank_prefetch.cpp"
                    "${OTDU_SRC_FOLDER}/world/spot_stream.cpp"
                    "${OTDU_SRC_FOLDER}/world/sector_manager.cpp"
                    "${OTDU_SRC_FOLDER}/world/sector_geometry.cpp"
                    "${OTDU_SRC_FOLDER}/world/area_geometry.cpp"
                    "${OTDU_SRC_FOLDER}/world/world_level.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_zone.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_panel.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_clouds_plane.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_background.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_electrical_network.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_road_network.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_impostor.cpp"
                    "${OTDU_SRC_FOLDER}/world/far_impostors.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_ocean.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_sun_flare.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_sector_name.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_tall_grass.cpp"
                    "${OTDU_SRC_FOLDER}/world/mng_world.cpp"
                    "${OTDU_SRC_FOLDER}/world/ppl.cpp"
                    "${OTDU_SRC_FOLDER}/world/gs_pedestrians.cpp"
                    "${OTDU_SRC_FOLDER}/world/avatar_common_bnk.cpp"
                    "${OTDU_SRC_FOLDER}/world/gs_aircraft.cpp"
                    "${OTDU_SRC_FOLDER}/world/gs_boat.cpp"
                    "${OTDU_SRC_FOLDER}/world/gs_mng_resources.cpp"
                    "${OTDU_SRC_FOLDER}/world/world_listener.cpp" 
                    "${OTDU_SRC_FOLDER}/world/weather/weather_desc.cpp"
                    "${OTDU_SRC_FOLDER}/world/weather/weather_config.cpp"
                    "${OTDU_SRC_FOLDER}/world/weather/weather_gust.cpp"
                    "${OTDU_SRC_FOLDER}/world/weather/gs_weather.cpp"
                    "${OTDU_SRC_FOLDER}/world/pst.cpp"
                    "${OTDU_SRC_FOLDER}/gs_cd_key.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/audio_dispatcher_playback.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_backend_sdl3.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_memory.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_object.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_reverb.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_stream_entry.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_sample.cpp"
                    "${OTDU_SRC_FOLDER}/audio/implementation/pipeline_spatial.cpp"
                    "${OTDU_SRC_FOLDER}/audio/vehicle/gs_vehicle_sound_model.cpp"
                    "${OTDU_SRC_FOLDER}/audio/vehicle/vst_physics_wrapper.cpp"
                    "${OTDU_SRC_FOLDER}/core/ed_store.cpp"
                    "${OTDU_SRC_FOLDER}/core/ed_xmb.cpp"
                    "${OTDU_SRC_FOLDER}/core/markup.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/mng_car_alpha.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/mng_car_tire_skid.cpp"
                    "${OTDU_SRC_FOLDER}/player_data/save_game_manager.cpp"
                    "${OTDU_SRC_FOLDER}/render/instance.cpp"
                    "${OTDU_SRC_FOLDER}/render/serialized_skinned_model.cpp"
                    "${OTDU_SRC_FOLDER}/render/animation/animation.cpp"
                    "${OTDU_SRC_FOLDER}/render/animation/anim_state.cpp"
                    "${OTDU_SRC_FOLDER}/render/animation/anim_expression.cpp"
                    "${OTDU_SRC_FOLDER}/game/scenaric/game_intro_tutorial.cpp"
                    "${OTDU_SRC_FOLDER}/x86_pointer_emulation.cpp"
                    "${OTDU_SRC_FOLDER}/render/render_buckets.cpp"
                    "${OTDU_SRC_FOLDER}/render/scene_renderer.cpp"
                    "${OTDU_SRC_FOLDER}/render/geometry_buffer.cpp" 
                    "${OTDU_SRC_FOLDER}/render/heightmap_renderer.cpp"
                    "${OTDU_SRC_FOLDER}/render/text_renderer.cpp"
                    "${OTDU_SRC_FOLDER}/core/ed_base.cpp"
                    "${OTDU_SRC_FOLDER}/render/ed_render.cpp"
                    "${OTDU_SRC_FOLDER}/render/render_context.cpp"
                    "${OTDU_SRC_FOLDER}/render/state_cache.cpp"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_types.cpp"
                    "${OTDU_SRC_FOLDER}/render/vulkan/pso_factory.cpp"
                    "${OTDU_SRC_FOLDER}/render/vulkan/pso_library.cpp"
                    "${OTDU_SRC_FOLDER}/render/vulkan/render_pass_manager.cpp"
                    "${OTDU_SRC_FOLDER}/movie/ed_movie.cpp"
                    "${OTDU_SRC_FOLDER}/movie/bink_movie.cpp"
                    "${OTDU_SRC_FOLDER}/movie/bink_audio_stream.cpp"
                    "${OTDU_SRC_FOLDER}/input/ed_dev.cpp"
                    "${OTDU_SRC_FOLDER}/render/vulkan/sampler_heap_manager.cpp"
                    "${OTDU_SRC_FOLDER}/render/vulkan/resource_binder.cpp"
                    "${OTDU_SRC_FOLDER}/render/vulkan/gamma_ramp_pass.cpp"
                    "${OTDU_SRC_FOLDER}/game/police_state.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/file_direct_access.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/file_map.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/mod_installer.cpp"
                    "${OTDU_SRC_FOLDER}/filesystem/mod_manager.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_transition.cpp"
                    "${OTDU_SRC_FOLDER}/core/tcb_spline.cpp"
                    "${OTDU_SRC_FOLDER}/core/format.cpp"
                    "${OTDU_SRC_FOLDER}/system/ed_sys.cpp"
                    "${OTDU_SRC_FOLDER}/gs_timer.cpp"
                    "${OTDU_SRC_FOLDER}/flash/mng_flash_counter.cpp"
                    "${OTDU_SRC_FOLDER}/game/login/mng_flash_login.cpp"
                    "${OTDU_SRC_FOLDER}/game/login/login_world_scene.cpp"
                    "${OTDU_SRC_FOLDER}/game/login/cin_builder.cpp"
                    "${OTDU_SRC_FOLDER}/flash/entities/flash_panel.cpp"
                    "${OTDU_SRC_FOLDER}/flash/entities/flash_slider.cpp"
                    "${OTDU_SRC_FOLDER}/system/mng_options.cpp"
                    "${OTDU_SRC_FOLDER}/system/mng_opentdu_options.cpp"
                    "${OTDU_SRC_FOLDER}/system/opentdu_video_settings.cpp"
                    "${OTDU_SRC_FOLDER}/system/opentdu_gameplay_settings.cpp"
                    "${OTDU_SRC_FOLDER}/system/opentdu_mods_settings.cpp"
                    "${OTDU_SRC_FOLDER}/system/options_widget_page.cpp"
                    "${OTDU_SRC_FOLDER}/config/weather.cpp"
                    "${OTDU_SRC_FOLDER}/word/weather/weather_desc.cpp"
                    "${OTDU_SRC_FOLDER}/config/leaderboards.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_resource.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/ed_flash.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_sprite.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_display_list.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_dictionary.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_stack.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_action_script_vars.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_tags.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_transform.cpp"
                    "${OTDU_SRC_FOLDER}/flash/flash_mouse.cpp"
                    "${OTDU_SRC_FOLDER}/flash/flash_callbacks_register.cpp"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_action.cpp"
                    "${OTDU_SRC_FOLDER}/flash/flash_global_materials.cpp"
                    "${OTDU_SRC_FOLDER}/online/ed_net_gamespy_manager.cpp"
                    "${OTDU_SRC_FOLDER}/online/ed_net_voice.cpp"
                    "${OTDU_SRC_FOLDER}/input/input_device.cpp"
                    "${OTDU_SRC_FOLDER}/input/input_templates.cpp"
                    "${OTDU_SRC_FOLDER}/input/head_tracking.cpp"
                    "${OTDU_SRC_FOLDER}/input/devices/mouse.cpp"
                    "${OTDU_SRC_FOLDER}/input/devices/keyboard.cpp" 
                    "${OTDU_SRC_FOLDER}/input/devices/joystick.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_first_person.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_mouse.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_focus_object.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_bike_driver.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_cinematic.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_gme.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_gps.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_path.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_replay_road.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_road_follow.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_showcase.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_steady_cam.cpp"
                    "${OTDU_SRC_FOLDER}/online/mng_chat.cpp"
                    "${OTDU_SRC_FOLDER}/debug/gs_imgui.cpp"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_vehicle.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_traffic.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_controller.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_car.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_bike.cpp"
                    "${OTDU_SRC_FOLDER}/render/file_collection_3d.cpp"
                    "${OTDU_SRC_FOLDER}/render/hiearchy_node.cpp"
                    "${OTDU_SRC_FOLDER}/render/hierarchy_geometry.cpp"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_resource.cpp"
                    "${OTDU_SRC_FOLDER}/debug/mng_debug_hud.cpp"
                    "${OTDU_SRC_FOLDER}/physics/road_phantom_manager.cpp"
                    "${OTDU_SRC_FOLDER}/physics/vehicle/physics_vehicle.cpp"
                    "${OTDU_SRC_FOLDER}/physics/vehicle/physics_vehicle_debug_draw.cpp"
                    "${OTDU_SRC_FOLDER}/physics/vehicle/physics_vehicle_replay.cpp"
                    "${OTDU_SRC_FOLDER}/physics/vehicle/vehicle_simulation.cpp"
                    "${OTDU_SRC_FOLDER}/physics/vehicle/bike_roll_limit_constraint.cpp")

file( GLOB OTDU_INC "${OTDU_SRC_FOLDER}/tdu_instance.h"
                    "${OTDU_SRC_FOLDER}/gs_pub.h"
                    "${OTDU_SRC_FOLDER}/shared.h"
                    "${OTDU_SRC_FOLDER}/ai/gs_ai.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_map.h"
                    "${OTDU_SRC_FOLDER}/ai/roadmap_upgrader.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_iterator.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_shape.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_config.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_oriented_box.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_pool_traffic.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_sim_bubble.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_spawn_request.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_locomotion.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_bot_manager.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_cop_manager.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_bot_personality.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_debug_race.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_debug_draw.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_race.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_nav_opponent.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_nav_cinematic.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_nav_trainer.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_nav_path.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_opt_path.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_path_optimiser.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_obstacles.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_behaviour.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_controller.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_ctrl_gps.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_veh_nav_traffic.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_fsm.h"
                    "${OTDU_SRC_FOLDER}/ai/pid_ctrl.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_vehicle.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_pedestrians.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_game_session.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_pool.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_path.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_buckets.h"
                    "${OTDU_SRC_FOLDER}/ai/ai_road_query.h"
                    "${OTDU_SRC_FOLDER}/audio/gs_audio.h"
                    "${OTDU_SRC_FOLDER}/audio/vehicle/gs_vehicle_sound.h"
                    "${OTDU_SRC_FOLDER}/audio/gs_ambiance.h"
                    "${OTDU_SRC_FOLDER}/audio/ambiance_environment.h"
                    "${OTDU_SRC_FOLDER}/audio/radio/gs_radio.h"
                    "${OTDU_SRC_FOLDER}/audio/radio/gs_radio_pc.h"
                    "${OTDU_SRC_FOLDER}/audio/radio/radio_listener.h"
                    "${OTDU_SRC_FOLDER}/audio/radio/radio_mp3_reader.h"
                    "${OTDU_SRC_FOLDER}/audio/radio/radio_station.h"
                    "${OTDU_SRC_FOLDER}/audio/radio/radio_stream_player.h"
                    "${OTDU_SRC_FOLDER}/audio/radio/radio_title.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/audio_sound_resource.h"
                    "${OTDU_SRC_FOLDER}/core/arg_parser.h"
                    "${OTDU_SRC_FOLDER}/core/logger.h"
                    "${OTDU_SRC_FOLDER}/core/crash_reporter.h"
                    "${OTDU_SRC_FOLDER}/core/crash_reporter_internal.h"
                    "${OTDU_SRC_FOLDER}/core/event.h"
                    "${OTDU_SRC_FOLDER}/core/mutex.h"
                    "${OTDU_SRC_FOLDER}/core/thread.h"
                    "${OTDU_SRC_FOLDER}/core/frame_hitch_tracker.h"
                    "${OTDU_SRC_FOLDER}/core/notifier.h"
                    "${OTDU_SRC_FOLDER}/core/assert.h"
                    "${OTDU_SRC_FOLDER}/core/locale.h"
                    "${OTDU_SRC_FOLDER}/core/hash/crc32.h"
                    "${OTDU_SRC_FOLDER}/core/hash/crc64.h"
                    "${OTDU_SRC_FOLDER}/core/hash/tdu_concat.h"
                    "${OTDU_SRC_FOLDER}/core/hash/sha256.h"
                    "${OTDU_SRC_FOLDER}/core/crypto/tea.h"
                    "${OTDU_SRC_FOLDER}/core/crypto/blowfish.h"
                    "${OTDU_SRC_FOLDER}/core/crypto/blowfish_constants.inl"
                    "${OTDU_SRC_FOLDER}/core/random/bcpl.h"
                    "${OTDU_SRC_FOLDER}/core/response_curve.h"
                    "${OTDU_SRC_FOLDER}/core/time.h"
                    "${OTDU_SRC_FOLDER}/core/units.h"
                    "${OTDU_SRC_FOLDER}/core/color.h"
                    "${OTDU_SRC_FOLDER}/core/popup_callback.h"
                    "${OTDU_SRC_FOLDER}/player_data/gs_playerdata.h"
                    "${OTDU_SRC_FOLDER}/player_data/local_player_data.h"
                    "${OTDU_SRC_FOLDER}/player_data/driver.h"
                    "${OTDU_SRC_FOLDER}/player_data/achievement_checks.h"
                    "${OTDU_SRC_FOLDER}/player_data/achievements_data.h"
                    "${OTDU_SRC_FOLDER}/player_data/achievement_popup.h"
                    "${OTDU_SRC_FOLDER}/player_data/player_data_interface.h"
                    "${OTDU_SRC_FOLDER}/player_data/player_save.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_car_reserve.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_avatar.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_extra_challenges.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_item_table.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_mailbox.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_news.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_ranking.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_road_discovery.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_string_table.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_ebay_state.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_garage.h"
                    "${OTDU_SRC_FOLDER}/player_data/saved_input_bindings.h"
                    "${OTDU_SRC_FOLDER}/flash/gs_flash.h"
                    "${OTDU_SRC_FOLDER}/flash/bank/flash_bank_resources.h"
                    "${OTDU_SRC_FOLDER}/flash/movie_player.h"
                    "${OTDU_SRC_FOLDER}/flash/modal_message_box.h"
                    "${OTDU_SRC_FOLDER}/flash/mng_flash.h"
                    "${OTDU_SRC_FOLDER}/flash/mng_fade.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_player.h"
                    "${OTDU_SRC_FOLDER}/flash/entities/flash_list.h"
                    "${OTDU_SRC_FOLDER}/flash/entities/flash_list_parameters.h"
                    "${OTDU_SRC_FOLDER}/flash/entities/flash_entity.h"
                    "${OTDU_SRC_FOLDER}/flash/bank/bank_flash.h"
                    "${OTDU_SRC_FOLDER}/flash/bank/bank_common_flash.h"
                    "${OTDU_SRC_FOLDER}/flash/audio/flash_sounds.h"
                    "${OTDU_SRC_FOLDER}/flash/audio/gps_voice.h"
                    "${OTDU_SRC_FOLDER}/flash/mng_flash_localize.h"
                    "${OTDU_SRC_FOLDER}/game/cinematic/cinematic_entity.h"
                    "${OTDU_SRC_FOLDER}/game/game_mechanism.h"
                    "${OTDU_SRC_FOLDER}/game/leaderboards_manager.h"
                    "${OTDU_SRC_FOLDER}/game/game_mechanism_player.h"
                    "${OTDU_SRC_FOLDER}/game/entity_mechanism.h"
                    "${OTDU_SRC_FOLDER}/game/game_object.h"
                    "${OTDU_SRC_FOLDER}/game/gm_base.h"
                    "${OTDU_SRC_FOLDER}/game/gm_scene.h"
                    "${OTDU_SRC_FOLDER}/game/gm_world.h"
                    "${OTDU_SRC_FOLDER}/game/boat_tour/gm_boat_tour.h"
                    "${OTDU_SRC_FOLDER}/game/jail/gm_jail.h"
                    "${OTDU_SRC_FOLDER}/game/online_replay/gm_online_replay.h"
                    "${OTDU_SRC_FOLDER}/game/demo/gm_demo_base.h"
                    "${OTDU_SRC_FOLDER}/game/demo/gm_intro_demo.h"
                    "${OTDU_SRC_FOLDER}/game/demo/gm_outro_demo.h"
                    "${OTDU_SRC_FOLDER}/game/map/gm_map.h"
                    "${OTDU_SRC_FOLDER}/game/map/mng_map_viewer.h"
                    "${OTDU_SRC_FOLDER}/game/map/mng_trac_road.h"
                    "${OTDU_SRC_FOLDER}/game/map/map_screenshot_bank.h"
                    "${OTDU_SRC_FOLDER}/game/estates/mng_houses.h"
                    "${OTDU_SRC_FOLDER}/game/estates/flash_list_houses.h"
                    "${OTDU_SRC_FOLDER}/game/club/flash_list_club.h"
                    "${OTDU_SRC_FOLDER}/game/club/gm_club.h"
                    "${OTDU_SRC_FOLDER}/game/club/mng_club.h"
                    "${OTDU_SRC_FOLDER}/game/club/scene_club.h"
                    "${OTDU_SRC_FOLDER}/game/estates/gm_estates.h"
                    "${OTDU_SRC_FOLDER}/game/drive_in/drive_in_challenge_list.h"
                    "${OTDU_SRC_FOLDER}/game/drive_in/gm_drive_in.h"
                    "${OTDU_SRC_FOLDER}/game/drive_in/scene_drive_in.h"
                    "${OTDU_SRC_FOLDER}/game/goodies/gm_goodies.h"
                    "${OTDU_SRC_FOLDER}/game/estates/scene_estates.h"
                    "${OTDU_SRC_FOLDER}/game/cinviewer/gm_cin_viewer.h"
                    "${OTDU_SRC_FOLDER}/game/cinviewer/flash_list_cin_viewer.h"
                    "${OTDU_SRC_FOLDER}/game/mng_flash_gm.h"
                    "${OTDU_SRC_FOLDER}/game/gs_base.h"
                    "${OTDU_SRC_FOLDER}/game/material_types.h"
                    "${OTDU_SRC_FOLDER}/game/gs_intro_pool.h"
                    "${OTDU_SRC_FOLDER}/game/mng_base.h"
                    "${OTDU_SRC_FOLDER}/game/mng_hud.h"
                    "${OTDU_SRC_FOLDER}/game/mng_gps.h"
                    "${OTDU_SRC_FOLDER}/game/bookmark/mng_bookmark.h"
                    "${OTDU_SRC_FOLDER}/game/bookmark/flash_list_bookmark.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/gs_scenaric.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/scenaric_bank.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/local_player.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/avatar_manager.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/spots.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/mng_spots.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/event_parameters.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/ige_file.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/parameters/game_parameter.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/ik_offset_db.h"
                    "${OTDU_SRC_FOLDER}/game/first_run_setup/gm_first_run_setup.h"
                    "${OTDU_SRC_FOLDER}/game/pso_collector/mng_pso_collector.h"
                    "${OTDU_SRC_FOLDER}/game/video_bumper/gm_video_bumper.h"
                    "${OTDU_SRC_FOLDER}/game/video_bumper/mng_video_bumper.h"
                    "${OTDU_SRC_FOLDER}/movie/mng_movie.h"
                    "${OTDU_SRC_FOLDER}/movie/gs_movie.h"
                    "${OTDU_SRC_FOLDER}/game/freeride/gm_freeride.h"
                    "${OTDU_SRC_FOLDER}/game/freeride/mng_map_screenshot.h"
                    "${OTDU_SRC_FOLDER}/game/freeride/mng_screenshots.h"
                    "${OTDU_SRC_FOLDER}/game/freeride/mng_fr_meeting_ic.h"
                    "${OTDU_SRC_FOLDER}/game/freeride/mng_photo_mode.h"
                    "${OTDU_SRC_FOLDER}/game/freeride/photo_mode_effect.h"
                    "${OTDU_SRC_FOLDER}/game/freeride/flash_list_spots.h"
                    "${OTDU_SRC_FOLDER}/game/sandbox/gm_sandbox.h"
                    "${OTDU_SRC_FOLDER}/game/sandbox/camera_path_editor.h"
                    "${OTDU_SRC_FOLDER}/game/game_cheats.h"
                    "${OTDU_SRC_FOLDER}/game/mng_ingame_menu.h"
                    "${OTDU_SRC_FOLDER}/game/mng_pedestrians.h"
                    "${OTDU_SRC_FOLDER}/game/mng_logo_display.h"
                    "${OTDU_SRC_FOLDER}/game/mng_net_resource.h"
                    "${OTDU_SRC_FOLDER}/game/car_showcase/flash_list_car_showcase.h"
                    "${OTDU_SRC_FOLDER}/game/car_showcase/gm_car_showcase.h"
                    "${OTDU_SRC_FOLDER}/game/avatar_showcase/gm_avatar_showcase.h"
                    "${OTDU_SRC_FOLDER}/game/dressing/avatar_catalog_scene.h"
                    "${OTDU_SRC_FOLDER}/game/dressing/gm_dressing.h"
                    "${OTDU_SRC_FOLDER}/game/shop/flash_list_trade_in.h"
                    "${OTDU_SRC_FOLDER}/game/shop/gm_shop.h"
                    "${OTDU_SRC_FOLDER}/game/test_car/gm_test_car.h"
                    "${OTDU_SRC_FOLDER}/game/ai_trainer/gm_ai_trainer.h"
                    "${OTDU_SRC_FOLDER}/game/instant_challenge/gm_instant_challenge.h"
                    "${OTDU_SRC_FOLDER}/game/instant_challenge/mng_gme.h"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_time.h"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_instant_challenge.h"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_penalty.h"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_out_of_zone.h"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_speed_gauge.h"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_speed_radar.h"
                    "${OTDU_SRC_FOLDER}/game/mission/game_mech_race_hud.h"
                    "${OTDU_SRC_FOLDER}/game/mission/gm_mission.h"
                    "${OTDU_SRC_FOLDER}/game/mission/custom_race.h"
                    "${OTDU_SRC_FOLDER}/game/mission/mission_extra_challenge.h"
                    "${OTDU_SRC_FOLDER}/game/lobby/gm_lobby.h"
                    "${OTDU_SRC_FOLDER}/game/lobby/gm_lobby_base.h"
                    "${OTDU_SRC_FOLDER}/game/lobby/lobby_cameras.h"
                    "${OTDU_SRC_FOLDER}/game/lobby/lobby_list_games.h"
                    "${OTDU_SRC_FOLDER}/game/lobby/lobby_list_parameters.h"
                    "${OTDU_SRC_FOLDER}/game/lobby/lobby_list_vehicles.h"
                    "${OTDU_SRC_FOLDER}/game/lobby/mng_lobby.h"
                    "${OTDU_SRC_FOLDER}/game/lobby/mng_custom_race.h"
                    "${OTDU_SRC_FOLDER}/game/shop/mng_color_palette.h"
                    "${OTDU_SRC_FOLDER}/game/shop/scene_shop.h"
                    "${OTDU_SRC_FOLDER}/game/shop/shop_logic.h"
                    "${OTDU_SRC_FOLDER}/game/car_showcase/mng_flash_car_showcase.h"
                    "${OTDU_SRC_FOLDER}/game/car_showcase/mng_showcase_car_control.h"
                    "${OTDU_SRC_FOLDER}/game/login/gm_login.h"
                    "${OTDU_SRC_FOLDER}/game/first_person_mode.h"
                    "${OTDU_SRC_FOLDER}/game/interior_interactors.h"
                    "${OTDU_SRC_FOLDER}/game/first_person_pointer.h"
                    "${OTDU_SRC_FOLDER}/game/scene_interior.h"
                    "${OTDU_SRC_FOLDER}/game/living/gm_living.h"
                    "${OTDU_SRC_FOLDER}/game/intro/gm_intro.h"
                    "${OTDU_SRC_FOLDER}/game/garage/gm_garage.h"
                    "${OTDU_SRC_FOLDER}/game/garage/scene_garage.h"
                    "${OTDU_SRC_FOLDER}/game/aftermarket/gm_aftermarket.h"
                    "${OTDU_SRC_FOLDER}/game/aftermarket/scene_aftermarket.h"
                    "${OTDU_SRC_FOLDER}/game/garage/flash_list_garage.h"
                    "${OTDU_SRC_FOLDER}/game/scene_car_park.h"
                    "${OTDU_SRC_FOLDER}/game/living/scene_living.h"
                    "${OTDU_SRC_FOLDER}/game/living/mng_collection.h"
                    "${OTDU_SRC_FOLDER}/game/living/mng_rankings.h"
                    "${OTDU_SRC_FOLDER}/game/living/flash_ranking_table.h"
                    "${OTDU_SRC_FOLDER}/game/living/mng_spot_picture.h"
                    "${OTDU_SRC_FOLDER}/game/living/trading_menu.h"
                    "${OTDU_SRC_FOLDER}/game/living/scene_trading.h"
                    "${OTDU_SRC_FOLDER}/game/living/flash_list_ebay.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/base_entity.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_actor.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_life_set.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_cinematic.h"
                    "${OTDU_SRC_FOLDER}/game/cinematic/cin_res_collection.h"
                    "${OTDU_SRC_FOLDER}/game/cinematic/cinematic_format.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_zone.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_spot_mesh.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_weather_desc.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_traffic_light.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_pedestrian.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_bytecode.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_passenger.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_convoy.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_transporter.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_hitch_hiker.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_avatar_shopping_girl.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_driver.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_extra_challenge.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_aircraft.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_boat.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_interior.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_car_player.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_convoy.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_transporter.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_check_point.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_passenger_goodies.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_hitch_hiker.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_shopping_girl.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_aircraft_materials.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_itac.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_boat_tour.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_anm_set.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_flag.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_house_data.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_music_desc.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_pos_cam.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_shop_data.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_camera.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_locked_barrier.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_sound_emitter.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_sound_density.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_321go.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity__aircraft_path.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_boat_path.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_pnj.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_micro.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_pedestrian_resources.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_volume.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/mng_actor.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/mng_dbg_scnrc.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/mng_life_set.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/entity_factory.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/entity/serialized_entities.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/bank_scene_arrays.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/bank_vehicle.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/car_desc.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/car_state.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_base.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/paint.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_resource.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_car_colors.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_car_common.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_car_state.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_car_display.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/gs_brand_car.h"
                    "${OTDU_SRC_FOLDER}/game/gs_subtitles.h"
                    "${OTDU_SRC_FOLDER}/game/cinematic/gs_cinematics.h"
                    "${OTDU_SRC_FOLDER}/game/cinematic/cinematic_music_emitter.h"
                    "${OTDU_SRC_FOLDER}/game/cinematic/cinematic_voice_emitter.h"
                    "${OTDU_SRC_FOLDER}/game/cinematic/mng_cinematics.h"
                    "${OTDU_SRC_FOLDER}/game/mng_music.h"
                    "${OTDU_SRC_FOLDER}/game/mng_rental.h"
                    "${OTDU_SRC_FOLDER}/physics/gs_cloth_system.h"
                    "${OTDU_SRC_FOLDER}/game/avatar/gs_avatar.h"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_configuration.h"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_clothes.h"
                    "${OTDU_SRC_FOLDER}/game/avatar/render_avatar.h"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_pool.h"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_part.h"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_layer.h"
                    "${OTDU_SRC_FOLDER}/game/avatar/avatar_bnk.h"
                    "${OTDU_SRC_FOLDER}/game/gs_tutorial.h"
                    "${OTDU_SRC_FOLDER}/game/tutorial_hint.h"
                    "${OTDU_SRC_FOLDER}/input/gs_device.h"
                    "${OTDU_SRC_FOLDER}/database/db_achievement.h"
                    "${OTDU_SRC_FOLDER}/database/db_aftermarket_pack.h"
                    "${OTDU_SRC_FOLDER}/database/db_bot.h"
                    "${OTDU_SRC_FOLDER}/database/db_brand.h"
                    "${OTDU_SRC_FOLDER}/database/db_car_color.h"
                    "${OTDU_SRC_FOLDER}/database/db_car_pack.h"
                    "${OTDU_SRC_FOLDER}/database/db_car_physics_data.h"
                    "${OTDU_SRC_FOLDER}/database/db_car_rim.h"
                    "${OTDU_SRC_FOLDER}/database/db_car_shop.h"
                    "${OTDU_SRC_FOLDER}/database/db_clothe.h"
                    "${OTDU_SRC_FOLDER}/database/db_hair.h"
                    "${OTDU_SRC_FOLDER}/database/db_house.h"
                    "${OTDU_SRC_FOLDER}/database/db_interior.h"
                    "${OTDU_SRC_FOLDER}/database/db_menu.h"
                    "${OTDU_SRC_FOLDER}/database/db_pnj.h"
                    "${OTDU_SRC_FOLDER}/database/db_rim.h"
                    "${OTDU_SRC_FOLDER}/database/db_subtitle.h"
                    "${OTDU_SRC_FOLDER}/database/db_tutorial.h"
                    "${OTDU_SRC_FOLDER}/database/gs_database.h"
                    "${OTDU_SRC_FOLDER}/database/port_strings.h"
                    "${OTDU_SRC_FOLDER}/system/gs_system.h"
                    "${OTDU_SRC_FOLDER}/system/gs_keyboard_pc.h"
                    "${OTDU_SRC_FOLDER}/system/gs_pc_options.h"
                    "${OTDU_SRC_FOLDER}/system/flash_list_keymap.h"
                    "${OTDU_SRC_FOLDER}/system/system_shared.h"
                    "${OTDU_SRC_FOLDER}/debug/gs_console.h"
                    "${OTDU_SRC_FOLDER}/debug/gs_debug.h"
                    "${OTDU_SRC_FOLDER}/debug/gs_profile.h"
                    "${OTDU_SRC_FOLDER}/debug/debug_streaming.h"
                    "${OTDU_SRC_FOLDER}/debug/debug_object_picker.h"
                    "${OTDU_SRC_FOLDER}/debug/debug_car_picker.h"
                    "${OTDU_SRC_FOLDER}/debug/debug_graph.h"
                    "${OTDU_SRC_FOLDER}/debug/ed_debug_text.h"
                    "${OTDU_SRC_FOLDER}/config/gs_config.h"
                    "${OTDU_SRC_FOLDER}/online/gs_online.h"
                    "${OTDU_SRC_FOLDER}/online/p2p_car.h"
                    "${OTDU_SRC_FOLDER}/online/p2p_freeride_mgr.h"
                    "${OTDU_SRC_FOLDER}/online/game_session_online.h"
                    "${OTDU_SRC_FOLDER}/online/p2p_transport.h"
                    "${OTDU_SRC_FOLDER}/online/p2p_game_service.h"
                    "${OTDU_SRC_FOLDER}/online/p2p_net_stats.h"
                    "${OTDU_SRC_FOLDER}/online/p2p_replication_stats.h"
                    "${OTDU_SRC_FOLDER}/online/p2p_news_popup.h"
                    "${OTDU_SRC_FOLDER}/online/replay_server_manager.h"
                    "${OTDU_SRC_FOLDER}/online/online_services.h"
                    "${OTDU_SRC_FOLDER}/online/lobby_network_service.h"
                    "${OTDU_SRC_FOLDER}/online/lobby_session_client.h"
                    "${OTDU_SRC_FOLDER}/online/spectator_controller.h"
                    "${OTDU_SRC_FOLDER}/online/ranking_request.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_socket.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_dbgcom.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_proxy_protocol.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_proxy.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_rpc.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_action.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_netbuffer.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_resource_orb.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_config.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_session_master.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_ranking.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_check.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_friends.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_ebay.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_news.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_team.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_custom_challenge.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_replay_stream.h"
                    "${OTDU_SRC_FOLDER}/online/net/ed_net_gps_tracker.h"
                    "${OTDU_SRC_FOLDER}/online/net/opentdu_rpc.h"
                    "${OTDU_SRC_FOLDER}/physics/collision_event.h"
                    "${OTDU_SRC_FOLDER}/physics/physics_dynamic_controller.h"
                    "${OTDU_SRC_FOLDER}/physics/physics_factory.h"
                    "${OTDU_SRC_FOLDER}/physics/gs_physics.h"
                    "${OTDU_SRC_FOLDER}/physics/physics_types.h"
                    "${OTDU_SRC_FOLDER}/physics/jolt_debug_renderer.h"
                    "${OTDU_SRC_FOLDER}/physics/replay.h"
                    "${OTDU_SRC_FOLDER}/physics/gs_physicsfx.h"
                    "${OTDU_SRC_FOLDER}/physics/physics_config.h"
                    "${OTDU_SRC_FOLDER}/physics/havok/havok_container.h"
                    "${OTDU_SRC_FOLDER}/physics/havok/havok_packfile.h"
                    "${OTDU_SRC_FOLDER}/physics/havok/havok_heightfield_agent.h"
                    "${OTDU_SRC_FOLDER}/physics/havok/havok_to_jolt.h"
                    "${OTDU_SRC_FOLDER}/render/gs_render.h"
                    "${OTDU_SRC_FOLDER}/render/camera/gs_camera.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_base.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_game.h"
                    "${OTDU_SRC_FOLDER}/render/particles/particle_instance.h"
                    "${OTDU_SRC_FOLDER}/render/particles/particle_file.h"
                    "${OTDU_SRC_FOLDER}/render/particles/particle_sparkles.h"
                    "${OTDU_SRC_FOLDER}/render/particles/gs_particles.h"
                    "${OTDU_SRC_FOLDER}/render/particles/vehicle_particles.h"
                    "${OTDU_SRC_FOLDER}/render/gs_render_helper.h"
                    "${OTDU_SRC_FOLDER}/render/2dm.h"
                    "${OTDU_SRC_FOLDER}/render/2db.h"
                    "${OTDU_SRC_FOLDER}/render/bitmap_helpers.h"
                    "${OTDU_SRC_FOLDER}/render/3dd.h"
                    "${OTDU_SRC_FOLDER}/render/3dg.h"
                    "${OTDU_SRC_FOLDER}/render/uva.h"
                    "${OTDU_SRC_FOLDER}/render/mng_number.h"
                    "${OTDU_SRC_FOLDER}/render/mng_font_players.h"
                    "${OTDU_SRC_FOLDER}/render/mng_env_map.h"
                    "${OTDU_SRC_FOLDER}/render/mng_cam_gps.h"
                    "${OTDU_SRC_FOLDER}/render/mng_reflection.h"
                    "${OTDU_SRC_FOLDER}/render/mng_shadow.h"
                    "${OTDU_SRC_FOLDER}/render/render_file.h"
                    "${OTDU_SRC_FOLDER}/render/material.h"
                    "${OTDU_SRC_FOLDER}/render/material_disk.h"
                    "${OTDU_SRC_FOLDER}/render/material_upgrader.h"
                    "${OTDU_SRC_FOLDER}/render/scene_upgrader.h"
                    "${OTDU_SRC_FOLDER}/render/3dd_disk.h"
                    "${OTDU_SRC_FOLDER}/render/geometry_upgrader.h"
                    "${OTDU_SRC_FOLDER}/render/3dg_disk.h"
                    "${OTDU_SRC_FOLDER}/render/draw_list.h"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_binary_cache.h"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_master.h"
                    "${OTDU_SRC_FOLDER}/render/collection_link.h"
                    "${OTDU_SRC_FOLDER}/render/file_collection_2d.h"
                    "${OTDU_SRC_FOLDER}/render/file_collection_3d.h"
                    "${OTDU_SRC_FOLDER}/render/frustum.h"
                    "${OTDU_SRC_FOLDER}/render/hierarchy_node.h"
                    "${OTDU_SRC_FOLDER}/render/hierarchy_geometry.h"
                    "${OTDU_SRC_FOLDER}/render/instance.h"
                    "${OTDU_SRC_FOLDER}/render/serialized_skinned_model.h"
                    "${OTDU_SRC_FOLDER}/render/animation/animation.h"
                    "${OTDU_SRC_FOLDER}/render/animation/skeleton.h"
                    "${OTDU_SRC_FOLDER}/render/animation/clip.h"
                    "${OTDU_SRC_FOLDER}/render/animation/anim_state.h"
                    "${OTDU_SRC_FOLDER}/render/animation/anim_expression.h"
                    "${OTDU_SRC_FOLDER}/render/light.h"
                    "${OTDU_SRC_FOLDER}/render/render_scene.h"
                    "${OTDU_SRC_FOLDER}/render/render_target.h"
                    "${OTDU_SRC_FOLDER}/render/texture_cache.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/gs_postfx.h"
                    "${OTDU_SRC_FOLDER}/render/gs_noise.h"
                    "${OTDU_SRC_FOLDER}/render/setup_node.h"
                    "${OTDU_SRC_FOLDER}/render/frame_graph.h"
                    "${OTDU_SRC_FOLDER}/render/vulkan/render_device.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/postfx_stack.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/postfx_instance.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/postfx_node.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/postfx_renderer.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_texture_sample.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_downscale.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_blit.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_blur.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_desaturate.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_fake_dof.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_glow_pause.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_hdri.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_luminance_filter.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_radial_blur.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_modulate.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_tonemap.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_light_streak.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_cubemap_to_sphere.h"
                    "${OTDU_SRC_FOLDER}/render/postfx/effects/postfx_envmap_scene.h"
                    "${OTDU_SRC_FOLDER}/filesystem/gs_file.h"
                    "${OTDU_SRC_FOLDER}/filesystem/bank.h"
                    "${OTDU_SRC_FOLDER}/filesystem/binary.h"
                    "${OTDU_SRC_FOLDER}/filesystem/gs_boot_datas.h"
                    "${OTDU_SRC_FOLDER}/filesystem/gs_dirty_disk.h"
                    "${OTDU_SRC_FOLDER}/filesystem/virtual_file_system.h"
                    "${OTDU_SRC_FOLDER}/filesystem/host_path.h"
                    "${OTDU_SRC_FOLDER}/filesystem/file_path_register.h" 
                    "${OTDU_SRC_FOLDER}/filesystem/streamed_resource.h" 
                    "${OTDU_SRC_FOLDER}/filesystem/file_handle.h"
                    "${OTDU_SRC_FOLDER}/world/gs_world.h"
                    "${OTDU_SRC_FOLDER}/world/details/gs_details.h"
                    "${OTDU_SRC_FOLDER}/world/details/tdu_detail.h"
                    "${OTDU_SRC_FOLDER}/world/details/road_patch.h"
                    "${OTDU_SRC_FOLDER}/world/details/birds.h"
                    "${OTDU_SRC_FOLDER}/world/details/papers.h"
                    "${OTDU_SRC_FOLDER}/world/details/particles.h"
                    "${OTDU_SRC_FOLDER}/render/material_ot.h"
                    "${OTDU_SRC_FOLDER}/world/gs_world_streaming.h"
                    "${OTDU_SRC_FOLDER}/world/streaming_manager.h"
                    "${OTDU_SRC_FOLDER}/world/sector_bank_prefetch.h"
                    "${OTDU_SRC_FOLDER}/world/spot_stream.h"
                    "${OTDU_SRC_FOLDER}/world/sector_manager.h"
                    "${OTDU_SRC_FOLDER}/world/pmi_format.h"
                    "${OTDU_SRC_FOLDER}/world/sector_geometry.h"
                    "${OTDU_SRC_FOLDER}/world/area_geometry.h"
                    "${OTDU_SRC_FOLDER}/world/world_level.h"
                    "${OTDU_SRC_FOLDER}/world/mng_zone.h"
                    "${OTDU_SRC_FOLDER}/world/mng_panel.h"
                    "${OTDU_SRC_FOLDER}/world/mng_clouds_plane.h"
                    "${OTDU_SRC_FOLDER}/world/mng_background.h"
                    "${OTDU_SRC_FOLDER}/world/mng_electrical_network.h"
                    "${OTDU_SRC_FOLDER}/world/mng_road_network.h"
                    "${OTDU_SRC_FOLDER}/world/mng_impostor.h"
                    "${OTDU_SRC_FOLDER}/world/far_impostors.h"
                    "${OTDU_SRC_FOLDER}/world/far_impostor_pack.h"
                    "${OTDU_SRC_FOLDER}/world/mng_ocean.h"
                    "${OTDU_SRC_FOLDER}/world/mng_sun_flare.h"
                    "${OTDU_SRC_FOLDER}/world/mng_sector_name.h"
                    "${OTDU_SRC_FOLDER}/world/mng_tall_grass.h"
                    "${OTDU_SRC_FOLDER}/world/mng_world.h"
                    "${OTDU_SRC_FOLDER}/world/ppl.h"
                    "${OTDU_SRC_FOLDER}/world/mass_instance.h"
                    "${OTDU_SRC_FOLDER}/world/gs_pedestrians.h"
                    "${OTDU_SRC_FOLDER}/world/avatar_common_bnk.h"
                    "${OTDU_SRC_FOLDER}/world/gs_aircraft.h"
                    "${OTDU_SRC_FOLDER}/world/gs_boat.h"
                    "${OTDU_SRC_FOLDER}/world/gs_mng_resources.h"
                    "${OTDU_SRC_FOLDER}/world/world_listener.h" 
                    "${OTDU_SRC_FOLDER}/world/weather/weather_desc.h"
                    "${OTDU_SRC_FOLDER}/world/weather/weather_config.h"
                    "${OTDU_SRC_FOLDER}/world/weather/weather_gust.h"
                    "${OTDU_SRC_FOLDER}/world/weather/time_of_day.h"
                    "${OTDU_SRC_FOLDER}/world/weather/hdri_config.h"
                    "${OTDU_SRC_FOLDER}/world/weather/gs_weather.h"
                    "${OTDU_SRC_FOLDER}/world/pst.h"
                    "${OTDU_SRC_FOLDER}/gs_timer.h"
                    "${OTDU_SRC_FOLDER}/gs_cd_key.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/audio_dispatcher_playback.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_backend.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_memory.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_object.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_reverb.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_stream_entry.h"
                    "${OTDU_SRC_FOLDER}/audio/vehicle/gs_vehicle_sound_model.h"
                    "${OTDU_SRC_FOLDER}/audio/vehicle/vst_physics_wrapper.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/ed_audio_sample.h"
                    "${OTDU_SRC_FOLDER}/audio/implementation/pipeline_spatial.h"
                    "${OTDU_SRC_FOLDER}/core/ed_store.h"
                    "${OTDU_SRC_FOLDER}/core/ed_xmb.h"
                    "${OTDU_SRC_FOLDER}/core/markup.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/mng_car_alpha.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/mng_car_tire_skid.h"
                    "${OTDU_SRC_FOLDER}/player_data/save_game_manager.h"
                    "${OTDU_SRC_FOLDER}/game/scenaric/game_intro_tutorial.h"
                    "${OTDU_SRC_FOLDER}/x86_pointer_emulation.h"
                    "${OTDU_SRC_FOLDER}/render/render_buckets.h"
                    "${OTDU_SRC_FOLDER}/render/scene_renderer.h"
                    "${OTDU_SRC_FOLDER}/render/geometry_buffer.h" 
                    "${OTDU_SRC_FOLDER}/render/heightmap_renderer.h"
                    "${OTDU_SRC_FOLDER}/render/text_renderer.h"
                    "${OTDU_SRC_FOLDER}/render/render_pool.h"
                    "${OTDU_SRC_FOLDER}/core/ed_base.h"
                    "${OTDU_SRC_FOLDER}/render/ed_render.h"
                    "${OTDU_SRC_FOLDER}/render/render_context.h"
                    "${OTDU_SRC_FOLDER}/render/render_device.h"
                    "${OTDU_SRC_FOLDER}/render/state_cache.h"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_types.h"
                    "${OTDU_SRC_FOLDER}/render/shaders/shader_table_entry.h"
                    "${OTDU_SRC_FOLDER}/render/vulkan/pso_factory.h"
                    "${OTDU_SRC_FOLDER}/render/vulkan/pso_library.h"
                    "${OTDU_SRC_FOLDER}/render/render_api.h"
                    "${OTDU_SRC_FOLDER}/render/vulkan/render_pass_manager.h"
                    "${OTDU_SRC_FOLDER}/movie/ed_movie.h"
                    "${OTDU_SRC_FOLDER}/movie/bink_movie.h"
                    "${OTDU_SRC_FOLDER}/movie/bink_audio_stream.h"
                    "${OTDU_SRC_FOLDER}/input/ed_dev.h"
                    "${OTDU_SRC_FOLDER}/render/vulkan/sampler_heap_manager.h"
                    "${OTDU_SRC_FOLDER}/render/vulkan/resource_binder.h"
                    "${OTDU_SRC_FOLDER}/render/vulkan/gamma_ramp_pass.h"
                    "${OTDU_SRC_FOLDER}/render/vulkan/shaders/gamma_ramp_spirv.h"
                    "${OTDU_SRC_FOLDER}/game/police_state.h"
                    "${OTDU_SRC_FOLDER}/filesystem/file_direct_access.h"
                    "${OTDU_SRC_FOLDER}/filesystem/file_map.h"
                    "${OTDU_SRC_FOLDER}/filesystem/mod_installer.h"
                    "${OTDU_SRC_FOLDER}/filesystem/mod_manager.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_transition.h"
                    "${OTDU_SRC_FOLDER}/core/tcb_spline.h"
                    "${OTDU_SRC_FOLDER}/system/ed_sys.h"
                    "${OTDU_SRC_FOLDER}/flash/mng_flash_counter.h"
                    "${OTDU_SRC_FOLDER}/core/format.h"
                    "${OTDU_SRC_FOLDER}/game/login/mng_flash_login.h"
                    "${OTDU_SRC_FOLDER}/game/login/login_world_scene.h"
                    "${OTDU_SRC_FOLDER}/game/login/cin_builder.h"
                    "${OTDU_SRC_FOLDER}/flash/entities/flash_panel.h"
                    "${OTDU_SRC_FOLDER}/flash/entities/flash_slider.h"
                    "${OTDU_SRC_FOLDER}/system/mng_options.h"
                    "${OTDU_SRC_FOLDER}/system/mng_opentdu_options.h"
                    "${OTDU_SRC_FOLDER}/system/opentdu_video_settings.h"
                    "${OTDU_SRC_FOLDER}/system/opentdu_gameplay_settings.h"
                    "${OTDU_SRC_FOLDER}/system/opentdu_mods_settings.h"
                    "${OTDU_SRC_FOLDER}/system/options_widget_page.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_resource.h"
                    "${OTDU_SRC_FOLDER}/flash/vmf/vmf_document.h"
                    "${OTDU_SRC_FOLDER}/flash/vmf/vmf_movie_builder.h"
                    "${OTDU_SRC_FOLDER}/filesystem/bank_writer.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/ed_flash.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_sprite.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_display_list.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_dictionary.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_stack.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_action_script_vars.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_transform.h"
                    "${OTDU_SRC_FOLDER}/flash/flash_mouse.h"
                    "${OTDU_SRC_FOLDER}/flash/flash_callbacks_register.h"
                    "${OTDU_SRC_FOLDER}/flash/implementation/flash_action.h"
                    "${OTDU_SRC_FOLDER}/flash/flash_global_materials.h"
                    "${OTDU_SRC_FOLDER}/online/ed_net_gamespy_manager.h"
                    "${OTDU_SRC_FOLDER}/online/ed_net_voice.h"
                    "${OTDU_SRC_FOLDER}/input/input_device.h"
                    "${OTDU_SRC_FOLDER}/input/input_templates.h"
                    "${OTDU_SRC_FOLDER}/input/head_tracking.h"
                    "${OTDU_SRC_FOLDER}/input/devices/mouse.h"
                    "${OTDU_SRC_FOLDER}/input/devices/keyboard.h"
                    "${OTDU_SRC_FOLDER}/input/devices/joystick.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_first_person.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_mouse.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_focus_object.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_bike_driver.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_cinematic.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_gme.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_gps.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_path.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_replay_road.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_road_follow.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_showcase.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_steady_cam.h"
                    "${OTDU_SRC_FOLDER}/online/mng_chat.h"
                    "${OTDU_SRC_FOLDER}/debug/gs_imgui.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_mode.h"
                    "${OTDU_SRC_FOLDER}/render/camera/camera_vehicle.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_traffic.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_controller.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_car.h"
                    "${OTDU_SRC_FOLDER}/game/vehicle/vehicle_bike.h"
                    "${OTDU_SRC_FOLDER}/debug/mng_debug_hud.h"
                    "${OTDU_SRC_FOLDER}/physics/road_phantom_callback.h"
                    "${OTDU_SRC_FOLDER}/physics/road_phantom_manager.h"
                    "${OTDU_SRC_FOLDER}/physics/vehicle/physics_driving_control.h"
                    "${OTDU_SRC_FOLDER}/physics/vehicle/physics_vehicle.h"
                    "${OTDU_SRC_FOLDER}/physics/vehicle/bike_roll_limit_constraint.h"
                    "${OTDU_SRC_FOLDER}/physics/vehicle/vehicle_simulation.h"
                    "${OTDU_SRC_FOLDER}/physics/world_collisions.h" )

file( GLOB OTDU_THIRDPARTY_SRC "${OTDU_THIRDPARTY_FOLDER}/cityhash/src/city.cc"
                               "${OTDU_THIRDPARTY_FOLDER}/cityhash/src/city.h"
                               "${OTDU_THIRDPARTY_FOLDER}/cityhash/config.h"
                               "${OTDU_THIRDPARTY_FOLDER}/cityhash/src/citycrc.h" )

if ( ${OTDU_USE_IMGUI} )
file( GLOB OTDU_IMGUI_SRC "${OTDU_THIRDPARTY_FOLDER}/imgui/imgui.cpp"
                          "${OTDU_THIRDPARTY_FOLDER}/imgui/imgui_widgets.cpp" 
                          "${OTDU_THIRDPARTY_FOLDER}/imgui/imgui_tables.cpp"  
                          "${OTDU_THIRDPARTY_FOLDER}/imgui/imgui_draw.cpp" 
                          "${OTDU_THIRDPARTY_FOLDER}/imgui/imgui_demo.cpp" 
                          "${OTDU_THIRDPARTY_FOLDER}/imgui/backends/imgui_impl_sdl3.cpp" ) 
endif()

# OpenTDU Application
set( OTDU_SOURCES ${OTDU_SRC} ${OTDU_INC} ${OTDU_THIRDPARTY_SRC} ${OTDU_IMGUI_SRC} )
add_ide_filters( "${OTDU_SOURCES}" )
set( OTDU_SOURCES ${OTDU_SOURCES} )

add_executable( opentdu ${GUI_TYPE} ${OTDU_SOURCES} )
if ( OTDU_SWITCH )
    set( OTDU_BUTTONS "${CMAKE_CURRENT_BINARY_DIR}/switch_buttons.inc" )
    add_custom_command(
        OUTPUT "${OTDU_BUTTONS}"
        COMMAND python3 "${OTDU_BASE_FOLDER}/scripts/bake-buttons.py"
                "${OTDU_RSC_FOLDER}/switch/buttons.svg" "${OTDU_BUTTONS}"
        DEPENDS scripts/bake-buttons.py resources/switch/buttons.svg
        VERBATIM )
    target_sources( opentdu PRIVATE source/switch/button_prompts.cpp
                    source/switch/menu_navigation.cpp "${OTDU_BUTTONS}" )
    set_source_files_properties( source/switch/button_prompts.cpp PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}" )
endif()

if ( MSVC )
    set_source_files_properties( "${OTDU_SRC_FOLDER}/physics/vehicle/bike_roll_limit_constraint.cpp"
                                 PROPERTIES COMPILE_OPTIONS "/GR-" SKIP_PRECOMPILE_HEADERS ON )
else()
    set_source_files_properties( "${OTDU_SRC_FOLDER}/physics/vehicle/bike_roll_limit_constraint.cpp"
                                 PROPERTIES COMPILE_OPTIONS "-fno-rtti" SKIP_PRECOMPILE_HEADERS ON )
endif()
set_property(TARGET opentdu PROPERTY FOLDER "Projects")

target_precompile_headers( opentdu PRIVATE "${OTDU_SRC_FOLDER}/pch.h" )

# Post-build commands
set( OTDU_DATA_FOLDER "${OTDU_BIN_FOLDER}/opentdu_data" )
add_custom_command(
    TARGET opentdu
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${OTDU_DATA_FOLDER}"
    COMMAND ${CMAKE_COMMAND} -E copy
            "${OTDU_RSC_FOLDER}/dbg_font_courier.2db"
            "${OTDU_RSC_FOLDER}/boattour.bnk"
            "${OTDU_RSC_FOLDER}/first_person_pointer.2db"
            "${OTDU_RSC_FOLDER}/pso_library.bin"
            "${OTDU_RSC_FOLDER}/interior_interactors.txt"
            "${OTDU_RSC_FOLDER}/DevicesPC_OpenTDU.ini"
            "${OTDU_DATA_FOLDER}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${OTDU_RSC_FOLDER}/localization"
            "${OTDU_DATA_FOLDER}/localization"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${OTDU_RSC_FOLDER}/controllers"
            "${OTDU_DATA_FOLDER}/controllers"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${OTDU_RSC_FOLDER}/cinematics"
            "${OTDU_DATA_FOLDER}/cinematics"
    COMMENT "Copying OpenTDU built-in resources..."
)

# Third-Party includes
if ( ${OTDU_USE_IMGUI} )
include_directories( "${OTDU_THIRDPARTY_FOLDER}/imgui" )
endif()

# zlib
include_directories( "${OTDU_THIRDPARTY_FOLDER}/zlib/" )
include_directories( "${OTDU_THIRDPARTY_FOLDER}/minimp3/" )
target_link_libraries( opentdu opus )
if ( WIN32 )
    target_link_libraries(opentdu debug "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/Debug/zsd.lib"
                                  optimized "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/Release/zs.lib" )
elseif ( OTDU_IOS )
    target_link_libraries(opentdu "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/${OTDU_IOS_SDK}/libz.a")
elseif ( OTDU_SWITCH )
    target_link_libraries(opentdu z zstd)
elseif ( UNIX )
    target_link_libraries(opentdu "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/libz.a")
else()
    message("WARNING: Missing platform support for zlib!")
endif()

# Bink Decoder
if ( ${OTDU_USE_LIBBINKDEC} )
    include_directories( "${OTDU_THIRDPARTY_FOLDER}/libbinkdec/include" )
    if ( WIN32 )
        target_link_libraries( opentdu debug "${OTDU_THIRDPARTY_FOLDER}/libbinkdec/lib/Debug/binkdecs-d.lib"
                                       optimized "${OTDU_THIRDPARTY_FOLDER}/libbinkdec/lib/Release/binkdecs.lib" )
    elseif( OTDU_IOS )
        target_link_libraries( opentdu "${OTDU_THIRDPARTY_FOLDER}/libbinkdec/lib/${OTDU_IOS_SDK}/libbinkdec.a" )
    elseif( OTDU_SWITCH )
        # No prebuilt switch .a: build libbinkdec from source (portable C/C++, no
        # x86 asm) and link the static target.
        set( BUILD_SHARED OFF CACHE BOOL "" FORCE )
        set( CREATE_INSTALL OFF CACHE BOOL "" FORCE )
        add_subdirectory( "${OTDU_THIRDPARTY_FOLDER}/libbinkdec" binkdec_build EXCLUDE_FROM_ALL )
        target_link_libraries( opentdu binkdec_static )
    elseif( UNIX )
        target_link_libraries( opentdu "${OTDU_THIRDPARTY_FOLDER}/libbinkdec/lib/libbinkdec.a" )
    endif ( WIN32 )
endif ( ${OTDU_USE_LIBBINKDEC} )

# Graphics API
if (${OTDU_GFX_API} STREQUAL "OTDU_VULKAN")
    if ( OTDU_IOS )
        find_path( Vulkan_INCLUDE_DIR
                   NAMES "vulkan/vulkan.h"
                   HINTS "$ENV{VULKAN_SDK}/../iOS/include" "$ENV{VULKAN_SDK}/include"
                   NO_CMAKE_FIND_ROOT_PATH REQUIRED )
        find_path( OTDU_MOLTENVK_XCFRAMEWORK_FOLDER
                   NAMES "MoltenVK.xcframework"
                   HINTS "$ENV{VULKAN_SDK}/../iOS/lib" "$ENV{VULKAN_SDK}/lib"
                   NO_CMAKE_FIND_ROOT_PATH REQUIRED )
        if ( OTDU_IOS_SDK STREQUAL "iphonesimulator" )
            set( OTDU_MOLTENVK_SLICE "ios-arm64_x86_64-simulator" )
        else()
            set( OTDU_MOLTENVK_SLICE "ios-arm64" )
        endif()
        set( OTDU_MOLTENVK_FRAMEWORK "${OTDU_MOLTENVK_XCFRAMEWORK_FOLDER}/MoltenVK.xcframework/${OTDU_MOLTENVK_SLICE}/MoltenVK.framework" )

        set( Vulkan_INCLUDE_DIRS "${Vulkan_INCLUDE_DIR}" )
        target_include_directories( opentdu PUBLIC ${Vulkan_INCLUDE_DIRS} )
        target_link_libraries( opentdu "${OTDU_MOLTENVK_FRAMEWORK}" )
    elseif ( OTDU_SWITCH )
        # Loaderless NVK: link the static driver directly, with its deps. The
        # Vulkan headers come from SDL's bundled khronos headers.
        target_include_directories( opentdu PUBLIC "${OTDU_THIRDPARTY_FOLDER}/SDL/src/video/khronos" )
        target_link_directories( opentdu PRIVATE "${OTDU_NVK_SDK}/lib" )
        # libvulkan.a (NVK) and portlibs libEGL/libglapi are both full Mesa builds and
        # share ~700 util/mesa internals (u_format, _mesa_hash_table, glsl helpers).
        # EGL is only pulled in by SDL3's GL path, which this Vulkan-only build never
        # calls, so first-definition-wins (NVK's Mesa 26.3.1) is safe.
        target_link_options( opentdu PRIVATE "-Wl,--allow-multiple-definition"
                            "-Wl,--wrap=abort" "-Wl,--wrap=__assert_func"
                            "-Wl,--wrap=__syscall_thread_create" )
        target_link_libraries( opentdu vulkan expat z zstd m stdc++ pthread rt dl util )
    else()
        find_package(Vulkan REQUIRED)

        target_include_directories( opentdu PUBLIC ${Vulkan_INCLUDE_DIRS} )
        target_link_libraries( opentdu Vulkan::Vulkan )
    endif()

    find_program( OTDU_GLSLANG_VALIDATOR
                  NAMES glslangValidator
                  HINTS "${Vulkan_GLSLANG_VALIDATOR_EXECUTABLE}" "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK}/Bin"
                  NO_CMAKE_FIND_ROOT_PATH )
    if ( NOT OTDU_BUILD_DATA )
        message( STATUS "OTDU_BUILD_DATA is OFF: shader cache will not be built" )
    elseif ( OTDU_GLSLANG_VALIDATOR )
        set( OTDU_SHADER_SRC_FOLDER "${OTDU_RSC_FOLDER}/shaders" )
        set( OTDU_SHADER_MANIFEST "${OTDU_SHADER_SRC_FOLDER}/manifest.txt" )
        set_property( DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OTDU_SHADER_MANIFEST}" )
        file( GLOB OTDU_SHADER_INCLUDES "${OTDU_SHADER_SRC_FOLDER}/include/*.glsl" )
        file( STRINGS "${OTDU_SHADER_MANIFEST}" OTDU_SHADER_MANIFEST_LINES )

        set( OTDU_SHADER_BUILD_FOLDER "${CMAKE_BINARY_DIR}/shaders" )
        set( OTDU_SHADER_LIST "" )
        set( OTDU_SHADER_MODULES "" )
        foreach( OTDU_LINE ${OTDU_SHADER_MANIFEST_LINES} )
            string( REGEX REPLACE "#.*" "" OTDU_LINE "${OTDU_LINE}" )
            string( STRIP "${OTDU_LINE}" OTDU_LINE )
            if ( OTDU_LINE STREQUAL "" )
                continue()
            endif()
            string( REGEX REPLACE "[ \t]+" ";" OTDU_FIELDS "${OTDU_LINE}" )
            list( GET OTDU_FIELDS 0 OTDU_HASHCODE )
            list( GET OTDU_FIELDS 1 OTDU_SOURCE )
            set( OTDU_DEFINES ${OTDU_FIELDS} )
            list( REMOVE_AT OTDU_DEFINES 0 1 )
            get_filename_component( OTDU_STAGE "${OTDU_SOURCE}" LAST_EXT )

            string( MD5 OTDU_PERMUTATION "${OTDU_SOURCE} ${OTDU_DEFINES}" )
            string( SUBSTRING "${OTDU_PERMUTATION}" 0 16 OTDU_PERMUTATION )
            set( OTDU_MODULE "${OTDU_PERMUTATION}${OTDU_STAGE}.spv" )
            string( APPEND OTDU_SHADER_LIST "${OTDU_HASHCODE} ${OTDU_MODULE}\n" )

            if ( NOT DEFINED OTDU_SHADER_PERMUTATION_${OTDU_PERMUTATION} )
                set( OTDU_SHADER_PERMUTATION_${OTDU_PERMUTATION} ON )
                list( TRANSFORM OTDU_DEFINES PREPEND "-D" )
                set( OTDU_OUTPUT "${OTDU_SHADER_BUILD_FOLDER}/${OTDU_MODULE}" )
                add_custom_command(
                    OUTPUT "${OTDU_OUTPUT}"
                    COMMAND "${OTDU_GLSLANG_VALIDATOR}" -V --target-env vulkan1.1 --quiet
                            "-I${OTDU_SHADER_SRC_FOLDER}/include" ${OTDU_DEFINES}
                            -o "${OTDU_OUTPUT}" "${OTDU_SHADER_SRC_FOLDER}/${OTDU_SOURCE}"
                    DEPENDS "${OTDU_SHADER_SRC_FOLDER}/${OTDU_SOURCE}" ${OTDU_SHADER_INCLUDES}
                    COMMENT "Compiling ${OTDU_SOURCE} ${OTDU_DEFINES}"
                    VERBATIM )
                list( APPEND OTDU_SHADER_MODULES "${OTDU_OUTPUT}" )
            endif()
        endforeach()
        file( MAKE_DIRECTORY "${OTDU_SHADER_BUILD_FOLDER}" )

        # Only touched when the content changes (no repack on every configure).
        file( WRITE "${OTDU_SHADER_BUILD_FOLDER}/shaders.txt.tmp" "${OTDU_SHADER_LIST}" )
        configure_file( "${OTDU_SHADER_BUILD_FOLDER}/shaders.txt.tmp"
                        "${OTDU_SHADER_BUILD_FOLDER}/shaders.txt" COPYONLY )

        set( OTDU_SHADER_PACK "${OTDU_BIN_FOLDER}/opentdu_data/shader_cache.bin" )
        add_custom_command(
            OUTPUT "${OTDU_SHADER_PACK}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${OTDU_BIN_FOLDER}/opentdu_data"
            COMMAND $<TARGET_FILE:opentdu_shaderPacker>
                    -list "${OTDU_SHADER_BUILD_FOLDER}/shaders.txt"
                    -input "${OTDU_SHADER_BUILD_FOLDER}"
                    -output "${OTDU_SHADER_PACK}"
            DEPENDS ${OTDU_SHADER_MODULES} "${OTDU_SHADER_BUILD_FOLDER}/shaders.txt" opentdu_shaderPacker
            COMMENT "Packing shaders..."
            VERBATIM )

        add_custom_target( opentdu_rebuilt_shaders ALL DEPENDS "${OTDU_SHADER_PACK}" )
        set_property( TARGET opentdu_rebuilt_shaders PROPERTY FOLDER "Shaders" )
        add_dependencies( opentdu opentdu_rebuilt_shaders )
    else()
        message( FATAL_ERROR "glslangValidator not found" )
    endif()

    include_directories( "${OTDU_THIRDPARTY_FOLDER}/volk/" )
    include_directories( SYSTEM PRIVATE "${OTDU_THIRDPARTY_FOLDER}/VulkanMemoryAllocator/include" ) # clang spawns a shiton of warnings because of VMA so we'll turn it off for now

    if ( WIN32 )
        set_target_properties( opentdu PROPERTIES OUTPUT_NAME "OpenTDU_${CMAKE_GENERATOR_PLATFORM}")
    elseif ( APPLE )
        set_target_properties( opentdu PROPERTIES OUTPUT_NAME "OpenTDU")

        if ( OTDU_APPLE_BUNDLE )
            otdu_apple_bundle( opentdu DISPLAY_NAME "OpenTDU" )
            otdu_apple_bundle_dirs( opentdu OTDU_BUNDLE )
            set( OTDU_VULKAN_LIBS_FOLDER "${OTDU_BUNDLE_FRAMEWORKS_DIR}" )
            set( OTDU_VULKAN_ICD_FOLDER "${OTDU_BUNDLE_RESOURCES_DIR}/vulkan/icd.d" )
            set( OTDU_MOLTENVK_ICD_LIBRARY_PATH "../../${OTDU_BUNDLE_RESOURCES_TO_FRAMEWORKS}/libMoltenVK.dylib" )
        else()
            set_target_properties( opentdu PROPERTIES
                                   BUILD_WITH_INSTALL_RPATH TRUE
                                   INSTALL_RPATH "@executable_path;/usr/local/lib" )
            set( OTDU_VULKAN_LIBS_FOLDER "${OTDU_BIN_FOLDER}" )
            set( OTDU_VULKAN_ICD_FOLDER "${OTDU_BIN_FOLDER}/vulkan/icd.d" )
            set( OTDU_MOLTENVK_ICD_LIBRARY_PATH "../../libMoltenVK.dylib" )
        endif()

        if ( OTDU_IOS )
            add_custom_command(
                TARGET opentdu
                POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "${OTDU_VULKAN_LIBS_FOLDER}/MoltenVK.framework"
                COMMAND ${CMAKE_COMMAND} -E copy_directory
                        "${OTDU_MOLTENVK_FRAMEWORK}"
                        "${OTDU_VULKAN_LIBS_FOLDER}/MoltenVK.framework"
                COMMENT "Embedding MoltenVK.framework..."
            )
        else()
            get_filename_component( OTDU_VULKAN_LOADER_LIB "${Vulkan_LIBRARY}" REALPATH )
            get_filename_component( OTDU_VULKAN_LIB_FOLDER "${Vulkan_LIBRARY}" DIRECTORY )

            find_file( OTDU_MOLTENVK_LIB
                       NAMES "libMoltenVK.dylib"
                       HINTS "${OTDU_VULKAN_LIB_FOLDER}"
                             "$ENV{VULKAN_SDK}/lib"
                             "$ENV{VULKAN_SDK}/macOS/lib"
                             "/usr/local/lib"
                       NO_DEFAULT_PATH )

            add_custom_command(
                TARGET opentdu
                POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "${OTDU_VULKAN_LIBS_FOLDER}"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${OTDU_VULKAN_LOADER_LIB}"
                        "${OTDU_VULKAN_LIBS_FOLDER}/libvulkan.1.dylib"
                COMMENT "Copying Vulkan loader next to the executable..."
            )

            if ( OTDU_MOLTENVK_LIB )
                add_custom_command(
                    TARGET opentdu
                    POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                            "${OTDU_MOLTENVK_LIB}"
                            "${OTDU_VULKAN_LIBS_FOLDER}/libMoltenVK.dylib"
                    COMMENT "Copying MoltenVK driver next to the executable..."
                )

                find_file( OTDU_MOLTENVK_ICD
                           NAMES "MoltenVK_icd.json"
                           HINTS "${OTDU_VULKAN_LIB_FOLDER}/../share/vulkan/icd.d"
                                 "$ENV{VULKAN_SDK}/share/vulkan/icd.d"
                                 "$ENV{VULKAN_SDK}/macOS/share/vulkan/icd.d"
                                 "/usr/local/share/vulkan/icd.d"
                           NO_DEFAULT_PATH )

                if ( OTDU_MOLTENVK_ICD )
                    file( READ "${OTDU_MOLTENVK_ICD}" OTDU_MOLTENVK_ICD_CONTENT )
                    string( REGEX REPLACE "\"library_path\"[ \t]*:[ \t]*\"[^\"]*\""
                            "\"library_path\": \"${OTDU_MOLTENVK_ICD_LIBRARY_PATH}\""
                            OTDU_MOLTENVK_ICD_CONTENT "${OTDU_MOLTENVK_ICD_CONTENT}" )
                else()
                    message( WARNING "MoltenVK_icd.json not found in the Vulkan SDK; falling back to a generated driver manifest." )
                    set( OTDU_MOLTENVK_ICD_CONTENT
"{
    \"file_format_version\": \"1.0.0\",
    \"ICD\": {
        \"library_path\": \"${OTDU_MOLTENVK_ICD_LIBRARY_PATH}\",
        \"api_version\": \"1.2.0\",
        \"is_portability_driver\": true
    }
}" )
                endif()

                set( OTDU_MOLTENVK_ICD_STAGED "${CMAKE_BINARY_DIR}/vulkan/icd.d/MoltenVK_icd.json" )
                file( WRITE "${OTDU_MOLTENVK_ICD_STAGED}" "${OTDU_MOLTENVK_ICD_CONTENT}" )
                add_custom_command(
                    TARGET opentdu
                    POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E make_directory "${OTDU_VULKAN_ICD_FOLDER}"
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                            "${OTDU_MOLTENVK_ICD_STAGED}"
                            "${OTDU_VULKAN_ICD_FOLDER}/MoltenVK_icd.json"
                    COMMENT "Copying MoltenVK driver manifest..."
                )
            else()
                message( WARNING "libMoltenVK.dylib was not found next to the Vulkan loader: the resulting build will only run on a machine that has the Vulkan SDK installed." )
            endif()
        endif()
    else()
        if ( OTDU_SWITCH )
            set_target_properties( opentdu PROPERTIES OUTPUT_NAME "tdu-nx" )
        else()
            set_target_properties( opentdu PROPERTIES OUTPUT_NAME "OpenTDU")
        endif()
        set_target_properties( opentdu PROPERTIES SKIP_BUILD_RPATH TRUE )
    endif()
endif()

# System Options
if ( WIN32 )
    target_link_libraries( opentdu winmm Pathcch Shlwapi ole32 uuid ws2_32 mswsock psapi )
    if ( OTDU_TARGET_WIN7 )
        set_target_properties( opentdu PROPERTIES LINK_FLAGS "/SUBSYSTEM:WINDOWS,6.01" )
    else()
        set_target_properties( opentdu PROPERTIES LINK_FLAGS "/SUBSYSTEM:WINDOWS" )
    endif()
elseif ( OTDU_IOS )
    target_link_libraries( opentdu "-framework QuartzCore -framework Metal -framework UIKit -framework Foundation -framework IOSurface -framework CoreVideo" )
elseif ( APPLE )
    target_link_libraries( opentdu "-framework QuartzCore -framework Metal -framework Cocoa -framework IOKit -framework IOSurface -framework CoreVideo" )
endif ( WIN32 )

# Compiler Options
if( MSVC )
    set_property( TARGET opentdu PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${OTDU_BIN_FOLDER} )
    target_compile_options( opentdu PRIVATE /W3 /WX /MP )

    if( OTDU_TARGET_WIN7 )
        target_compile_definitions( opentdu PRIVATE _WIN32_WINNT=0x0601 WINVER=0x0601 NTDDI_VERSION=0x06010000 OTDU_WIN7 )
    endif()
elseif( ${CMAKE_CXX_COMPILER_ID} STREQUAL "Clang" OR ${CMAKE_CXX_COMPILER_ID} STREQUAL "AppleClang" )
    target_compile_options( opentdu PRIVATE -Wall -Wextra -Werror )
    target_compile_options( opentdu PRIVATE "-fmacro-prefix-map=${OTDU_SRC_FOLDER}/=" )
    target_compile_options( opentdu PUBLIC -Wno-unused-variable -Wno-unused-private-field -Wno-unused-function -Wno-unused-parameter -Wno-deprecated-declarations )

    include( CheckCXXCompilerFlag )
    check_cxx_compiler_flag( -Wunused-but-set-variable OTDU_HAS_WUNUSED_BUT_SET_VARIABLE )
    if( OTDU_HAS_WUNUSED_BUT_SET_VARIABLE )
        target_compile_options( opentdu PUBLIC -Wno-unused-but-set-variable )
    endif()
endif()

if ( ${OTDU_CRASH_REPORTER} )
    target_compile_definitions( opentdu PRIVATE OTDU_CRASH_REPORTER )
    set( OTDU_SYMBOLS_FOLDER "${OTDU_BASE_FOLDER}/build/symbols" )

    if ( MSVC )
        target_link_libraries( opentdu dbghelp )
        target_compile_options( opentdu PRIVATE /Z7 )
        target_link_options( opentdu PRIVATE /DEBUG:FULL /INCREMENTAL:NO /OPT:REF /OPT:ICF )
        set_target_properties( opentdu PROPERTIES
                               PDB_OUTPUT_DIRECTORY "${OTDU_SYMBOLS_FOLDER}"
                               PDB_OUTPUT_DIRECTORY_RELEASE "${OTDU_SYMBOLS_FOLDER}"
                               PDB_OUTPUT_DIRECTORY_RELWITHDEBINFO "${OTDU_SYMBOLS_FOLDER}" )
    elseif ( APPLE )
        target_compile_options( opentdu PRIVATE -g )
        add_custom_command( TARGET opentdu POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${OTDU_SYMBOLS_FOLDER}"
            COMMAND dsymutil "$<TARGET_FILE:opentdu>" -o "${OTDU_SYMBOLS_FOLDER}/$<TARGET_FILE_NAME:opentdu>.dSYM"
            COMMENT "Generating debug symbols..." )
    else()
        target_compile_options( opentdu PRIVATE -g )
        add_custom_command( TARGET opentdu POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${OTDU_SYMBOLS_FOLDER}"
            COMMAND ${CMAKE_OBJCOPY} --only-keep-debug "$<TARGET_FILE:opentdu>" "${OTDU_SYMBOLS_FOLDER}/$<TARGET_FILE_NAME:opentdu>.debug"
            COMMAND ${CMAKE_OBJCOPY} --strip-debug "--add-gnu-debuglink=${OTDU_SYMBOLS_FOLDER}/$<TARGET_FILE_NAME:opentdu>.debug" "$<TARGET_FILE:opentdu>"
            COMMENT "Splitting debug symbols..." )
    endif()
endif()

if( ${OTDU_USE_SDL} )
    target_link_libraries( opentdu SDL3::SDL3 )
    include_directories( "${OTDU_THIRDPARTY_FOLDER}/SDL/include" )
endif()

if( ${OTDU_USE_JOLT} )
    target_link_libraries(opentdu Jolt::Jolt)
endif()

if( MSVC AND OTDU_TARGET_WIN7 )
    enable_language( ASM_MASM )
    if( CMAKE_SIZEOF_VOID_P EQUAL 8 )
        set( OTDU_WIN7_THUNK_SRC "${OTDU_SRC_FOLDER}/core/win7_thunks.cpp"
                                 "${OTDU_SRC_FOLDER}/core/win7_thunks_x64.asm" )
    else()
        set( OTDU_WIN7_THUNK_SRC "${OTDU_SRC_FOLDER}/core/win7_thunks.cpp"
                                 "${OTDU_SRC_FOLDER}/core/win7_thunks_x86.asm" )
        set_source_files_properties( "${OTDU_SRC_FOLDER}/core/win7_thunks_x86.asm"
                                     PROPERTIES COMPILE_OPTIONS "/safeseh" )
    endif()

    add_library( otdu_win7thunks OBJECT ${OTDU_WIN7_THUNK_SRC} )
    set_property( TARGET otdu_win7thunks PROPERTY FOLDER "Tools" )
    target_sources( opentdu PRIVATE $<TARGET_OBJECTS:otdu_win7thunks> )
endif()

# Tools subprojects
add_subdirectory( tools/asset_extractor )
if ( OTDU_IOS )
    foreach( OTDU_HOST_TOOL opentdu_shaderPacker:opentdu_shaderpacker_darwin opentdu_modPacker:opentdu_modpacker_darwin )
        string( REPLACE ":" ";" OTDU_HOST_TOOL "${OTDU_HOST_TOOL}" )
        list( GET OTDU_HOST_TOOL 0 OTDU_HOST_TOOL_TARGET )
        list( GET OTDU_HOST_TOOL 1 OTDU_HOST_TOOL_NAME )
        if ( NOT EXISTS "${OTDU_HOST_TOOLS_FOLDER}/${OTDU_HOST_TOOL_NAME}" )
            message( FATAL_ERROR "'${OTDU_HOST_TOOL_NAME}' not found in '${OTDU_HOST_TOOLS_FOLDER}': build the host tools first (see build_ios.sh)" )
        endif()
        add_executable( ${OTDU_HOST_TOOL_TARGET} IMPORTED )
        set_target_properties( ${OTDU_HOST_TOOL_TARGET} PROPERTIES IMPORTED_LOCATION "${OTDU_HOST_TOOLS_FOLDER}/${OTDU_HOST_TOOL_NAME}" )
    endforeach()
elseif ( NOT OTDU_SWITCH )
    add_subdirectory( tools/mod_packer )
    add_subdirectory( tools/vmf_tool )
    add_subdirectory( tools/mod_importer )
    add_subdirectory( tools/shader_packer )
endif()

# OpenTDU Mod Packs (TODO: add cmake option to enable mod packing)
function( otdu_add_mod_pack OTDU_PACK_TARGET OTDU_PACK_SOURCE OTDU_PACK_NAME )
    set( OTDU_PACK_FOLDER "${OTDU_DATA_FOLDER}/mods/${OTDU_PACK_NAME}" )
    add_custom_target( ${OTDU_PACK_TARGET} ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${OTDU_PACK_FOLDER}"
        COMMAND $<TARGET_FILE:opentdu_modPacker>
                -input "${OTDU_RSC_FOLDER}/mods/${OTDU_PACK_SOURCE}/Files"
                -output "${OTDU_PACK_FOLDER}"
        COMMAND ${CMAKE_COMMAND} -E copy
                "${OTDU_RSC_FOLDER}/mods/${OTDU_PACK_SOURCE}/contentdesc.xml"
                "${OTDU_PACK_FOLDER}/contentdesc.xml"
        DEPENDS opentdu_modPacker
        COMMENT "Packing ${OTDU_PACK_NAME} mod..."
        VERBATIM )
    add_dependencies( opentdu ${OTDU_PACK_TARGET} )
endfunction()

if ( OTDU_BUILD_DATA )
    otdu_add_mod_pack( opentdu_night_pack night_time night_time )
    otdu_add_mod_pack( opentdu_pedestrians_pack pedestrians pedestrians )

    add_custom_target( opentdu_data )
    add_dependencies( opentdu_data opentdu_night_pack opentdu_pedestrians_pack )
    if ( TARGET opentdu_rebuilt_shaders )
        add_dependencies( opentdu_data opentdu_rebuilt_shaders )
    endif()
    set_property( TARGET opentdu_data PROPERTY FOLDER "Shaders" )
endif()

if ( APPLE AND OTDU_APPLE_BUNDLE )
    otdu_apple_bundle_sign( opentdu )
endif()

if ( NOT OTDU_IOS AND NOT OTDU_SWITCH )
    add_subdirectory( server )
endif()

if( MSVC AND OTDU_TARGET_WIN7 )
    foreach( OTDU_WIN7_TOOL opentdu_assetExtractor opentdu_modPacker opentdu_shaderPacker opentdu_vmfTool opentdu_modImporter )
        target_sources( ${OTDU_WIN7_TOOL} PRIVATE $<TARGET_OBJECTS:otdu_win7thunks> )
    endforeach()
endif()

# Link to exactor library (for shader/ini extraction on first run)
target_link_libraries( opentdu otdu_extractor )
