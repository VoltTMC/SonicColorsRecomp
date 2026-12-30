cmake_minimum_required(VERSION 3.21)
# Let MSVC_DEBUG_INFORMATION_FORMAT control /Zi vs /Z7 (needed so ppcrecomp can avoid /Zi OOM).
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()

# Build with the presets in CMakePresets.json: clang-cl + Ninja on Windows (MSVC also
# works), clang + Ninja on Linux, MinGW-w64 cross from Linux (windows-mingw). The runtime
# keeps its platform code in runtime/platform: Win32, Direct3D 11, XInput and XAudio2 on
# Windows; SDL3, dxvk-native (Direct3D 11 on Vulkan) and vkd3d-shader on Linux
# (docs/linux.md, docs/windows-cross.md).
project(SonicColorsRecomp LANGUAGES CXX)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(LINUX ON)
    enable_language(C)   # the libraries built from source (SDL3, vkd3d, libarchive, ...)
elseif(MINGW)
    enable_language(C)   # ExternalProject zlib/xz/libarchive for the MinGW target
endif()

# Output directory: Linux/native Windows use out/; Linux→Windows cross uses out-windows/
# (override with -DSCR_OUT_DIR=...). Never mix host and cross artifacts in one folder.
if(NOT SCR_OUT_DIR)
    if(CMAKE_CROSSCOMPILING AND WIN32)
        set(SCR_OUT_DIR ${CMAKE_SOURCE_DIR}/out-windows)
    else()
        set(SCR_OUT_DIR ${CMAKE_SOURCE_DIR}/out)
    endif()
endif()
file(MAKE_DIRECTORY ${SCR_OUT_DIR})

# MSVC: use 23 so CMake emits a single /std flag. Mixing CMAKE_CXX_STANDARD 20 (/std:c++20)
# with per-target /std:c++latest caused D9025 spam on every TU.
if(MSVC)
    set(CMAKE_CXX_STANDARD 23)
else()
    set(CMAKE_CXX_STANDARD 20)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

# SCR_ONLINE: online multiplayer (runtime/net/netplay*). Development builds only for now: off
# unless a development preset turns it on, and the packaging scripts refuse a build that has it.
option(SCR_ONLINE "Build online multiplayer (development builds only)" OFF)

# SCR_CALL_COUNTS: instrumented build counting calls to every game function, for
# frame-rate analysis with TAS scripts (docs/tas.md); the exe is SonicColorsRecomp_counts.
option(SCR_CALL_COUNTS "Count calls to every recompiled function" OFF)
if(SCR_CALL_COUNTS)
    add_compile_definitions(SCR_CALL_COUNTS)
endif()

# MSVC_FRONTEND: cl or clang-cl (MSVC-style flags); CLANG: clang-cl or clang
set(MSVC_FRONTEND ${MSVC})
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    set(CLANG ON)
endif()

# Visual Studio 2026 is recommended; 2022 (MSVC 19.30) is the oldest supported. clang-cl
# reports the version of the Visual Studio libraries it found.
if(MSVC_FRONTEND)
    if(CLANG)
        set(VS_LIB_VERSION ${CMAKE_CXX_SIMULATE_VERSION})
    else()
        set(VS_LIB_VERSION ${CMAKE_CXX_COMPILER_VERSION})
    endif()
    if(VS_LIB_VERSION VERSION_LESS 19.30)
        message(FATAL_ERROR "Visual Studio 2022 or newer is required (found MSVC ${VS_LIB_VERSION}); "
                            "install Visual Studio 2026 (Build Tools are enough) with the C++ workload")
    endif()
endif()

# ---------------------------------------------------------------- disc image installer
# nod (https://github.com/encounter/nod, MIT OR Apache-2.0, used under MIT) reads the
# user's disc image; the prebuilt package is downloaded at configure time.
include(FetchContent)
set(NOD_VERSION v2.0.0-alpha.12)
if(WIN32 AND NOT MINGW)
    FetchContent_Declare(nod_prebuilt
        URL https://github.com/encounter/nod/releases/download/${NOD_VERSION}/libnod-windows-x86_64.tar.gz
        URL_HASH SHA256=c9dfecf8e52066a5222f3cb1cad18d0740c958ce65bf60cb84e780a3856ed881
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
elseif(LINUX)
    FetchContent_Declare(nod_prebuilt
        URL https://github.com/encounter/nod/releases/download/${NOD_VERSION}/libnod-linux-x86_64.tar.gz
        URL_HASH SHA256=920adb1d2386c8728e0521f8d52809057c04bd46913433a0000ee0931d08d69f
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
endif()
if(MINGW)
    # MSVC prebuilt nod_static.lib / nod.dll need the VC++ runtime. Build windows-gnu instead.
    include(cmake/nod_mingw.cmake)
elseif(WIN32 OR LINUX)
    FetchContent_MakeAvailable(nod_prebuilt)
    find_package(nod REQUIRED CONFIG PATHS ${nod_prebuilt_SOURCE_DIR} NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    set(SCR_NOD_LINK nod::nod_static)
endif()
if(WIN32 OR LINUX)

    add_library(scr_installer STATIC runtime/install/install.cpp runtime/install/verify.cpp runtime/install/releases.cpp)
    target_include_directories(scr_installer PUBLIC runtime)
    target_link_libraries(scr_installer PUBLIC ${SCR_NOD_LINK})
    if(WIN32)
        target_compile_definitions(scr_installer PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        target_sources(scr_installer PRIVATE runtime/platform/win32/sha1.cpp)
        target_link_libraries(scr_installer PUBLIC bcrypt)   # Sha1 via BCrypt
        if(MINGW)
            target_compile_options(scr_installer PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        endif()
    else()
        target_compile_options(scr_installer PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_sources(scr_installer PRIVATE runtime/platform/linux/sha1.cpp)
        target_link_libraries(scr_installer PUBLIC pthread dl m)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_installer PRIVATE /EHsc /utf-8)
        # nod's C dependencies are built against the DLL runtime; we link the static one
        target_link_options(scr_installer INTERFACE /NODEFAULTLIB:msvcrt /IGNORE:4217)
    endif()

    # scr_install <image>: installs game/extracted/DATA before the first build_generated.py
    add_executable(scr_install tools/scr_install/main.cpp)
    target_link_libraries(scr_install PRIVATE scr_installer)
    if(MSVC_FRONTEND)
        target_compile_options(scr_install PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_install PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                 RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                 RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    if(MINGW)
        # CMake defaults Win32 exes to the GUI subsystem under some toolchains; force console.
        set_target_properties(scr_install PROPERTIES WIN32_EXECUTABLE FALSE)
        # -municode: entry is wmain (same as MSVC); without it MinGW looks for WinMain/main.
        target_link_options(scr_install PRIVATE -mconsole -municode
                            -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
        if(SCR_NOD_DLL)
            add_custom_command(TARGET scr_install POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SCR_NOD_DLL}" $<TARGET_FILE_DIR:scr_install>
                VERBATIM)
        endif()
    endif()

    # Disc-path helpers + unsupported-region copy (no image I/O).
    add_executable(scr_install_helpers_test EXCLUDE_FROM_ALL tools/install_helpers_test/main.cpp)
    target_link_libraries(scr_install_helpers_test PRIVATE scr_installer)
    if(LINUX)
        target_compile_options(scr_install_helpers_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_install_helpers_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_install_helpers_test PRIVATE /EHsc /utf-8)
    endif()
    if(MINGW)
        set_target_properties(scr_install_helpers_test PROPERTIES WIN32_EXECUTABLE FALSE)
        target_link_options(scr_install_helpers_test PRIVATE -mconsole
                            -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
    endif()
    set_target_properties(scr_install_helpers_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_release_notes_test EXCLUDE_FROM_ALL tools/release_notes_test/main.cpp)
    if(LINUX)
        target_compile_options(scr_release_notes_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_release_notes_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_release_notes_test PRIVATE /EHsc /utf-8)
    endif()
    if(MINGW)
        set_target_properties(scr_release_notes_test PROPERTIES WIN32_EXECUTABLE FALSE)
        target_link_options(scr_release_notes_test PRIVATE -mconsole
                            -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
    endif()
    set_target_properties(scr_release_notes_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                            RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                            RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    include(cmake/mod_deps.cmake)

    add_executable(scr_music_paths_test EXCLUDE_FROM_ALL tools/music_paths_test/main.cpp
                                         runtime/audio/music_paths.cpp)
    target_include_directories(scr_music_paths_test PRIVATE runtime)
    target_link_libraries(scr_music_paths_test PRIVATE scr_json)
    if(LINUX)
        target_compile_options(scr_music_paths_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_music_paths_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_music_paths_test PRIVATE /EHsc /utf-8)
    endif()
    if(MINGW)
        set_target_properties(scr_music_paths_test PROPERTIES WIN32_EXECUTABLE FALSE)
        target_compile_options(scr_music_paths_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_music_paths_test PRIVATE -mconsole
                            -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
    endif()
    set_target_properties(scr_music_paths_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                          RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                          RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_update_apply_test EXCLUDE_FROM_ALL tools/update_apply_test/main.cpp
                                          runtime/ui/update_apply.cpp)
    target_link_libraries(scr_update_apply_test PRIVATE scr_archive)
    target_include_directories(scr_update_apply_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_update_apply_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_update_apply_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_update_apply_test PRIVATE /EHsc /utf-8)
    endif()
    if(MINGW)
        set_target_properties(scr_update_apply_test PROPERTIES WIN32_EXECUTABLE FALSE)
        target_compile_options(scr_update_apply_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_update_apply_test PRIVATE -mconsole
                            -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
    endif()
    if(WIN32)
        target_link_libraries(scr_update_apply_test PRIVATE bcrypt)
    endif()
    set_target_properties(scr_update_apply_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                           RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                           RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # scr_mods_test: checks the mod overlay of the disc layer on a synthetic disc (tools/mods_test)
    if(WIN32)
        set(SCR_PLATFORM_DIR runtime/platform/win32)
    else()
        set(SCR_PLATFORM_DIR runtime/platform/linux)
    endif()
    add_executable(scr_mods_test EXCLUDE_FROM_ALL tools/mods_test/main.cpp runtime/ios/disc.cpp runtime/ios/host_io.cpp
                                 runtime/mods/mods.cpp
                                 runtime/mods/mod_install.cpp runtime/mods/gamebanana.cpp runtime/net/http.cpp
                                 ${SCR_PLATFORM_DIR}/http.cpp ${SCR_PLATFORM_DIR}/image_decode.cpp)
    target_link_libraries(scr_mods_test PRIVATE scr_archive scr_json)
    target_include_directories(scr_mods_test PRIVATE runtime)
    target_compile_definitions(scr_mods_test PRIVATE SCR_MODS_TEST_DATA="${CMAKE_SOURCE_DIR}/tools/mods_test/data")
    if(WIN32)
        target_link_libraries(scr_mods_test PRIVATE winhttp bcrypt shell32 windowscodecs ole32)
        target_compile_definitions(scr_mods_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        if(MINGW)
            target_compile_options(scr_mods_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(scr_mods_test PRIVATE -static-libstdc++ -static-libgcc)
        endif()
    else()
        target_link_libraries(scr_mods_test PRIVATE dl)
        target_link_options(scr_mods_test PRIVATE -static-libstdc++ -static-libgcc)   # as the game: runs on older systems
        target_compile_options(scr_mods_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_mods_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_mods_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # scr_game_ui_assets_test: the game UI art loader (CPK / U8 / TPL / CSD), and PNG dumps of
    # the options and pause menu art when game/ is present (tools/game_ui_assets_test)
    add_executable(scr_game_ui_assets_test EXCLUDE_FROM_ALL tools/game_ui_assets_test/main.cpp
                                           runtime/ui/game_ui_assets.cpp runtime/gx/texture_decode.cpp)
    target_include_directories(scr_game_ui_assets_test PRIVATE runtime)
    target_compile_definitions(scr_game_ui_assets_test PRIVATE
        SCR_GAME_UI_DEFAULT_CPK="${CMAKE_SOURCE_DIR}/game/SNCP8P/files/sonic2010_0.cpk"
        SCR_GAME_UI_DEFAULT_OUT="${CMAKE_BINARY_DIR}/game_ui_assets_test")
    if(LINUX)
        target_compile_options(scr_game_ui_assets_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_game_ui_assets_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_game_ui_assets_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_game_ui_assets_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_game_ui_assets_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_game_ui_assets_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_music_manifest_test EXCLUDE_FROM_ALL tools/music_manifest_test/main.cpp
                                           runtime/audio/music_manifest.cpp runtime/audio/wav_file.cpp)
    target_include_directories(scr_music_manifest_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_music_manifest_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_music_manifest_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_music_manifest_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_music_manifest_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_nand_fs_test EXCLUDE_FROM_ALL tools/nand_fs_test/main.cpp runtime/ios/fs_atomic.cpp)
    target_include_directories(scr_nand_fs_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_nand_fs_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_nand_fs_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_nand_fs_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_nand_fs_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A6b: host-native disc/NAND I/O helpers (pread/ReadFile, buffered cache, sized reads).
    add_executable(scr_a6b_host_io_test EXCLUDE_FROM_ALL
                   tools/a6b_host_io_test/main.cpp runtime/ios/host_io.cpp runtime/ios/fs_atomic.cpp)
    target_include_directories(scr_a6b_host_io_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a6b_host_io_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6b_host_io_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a6b_host_io_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6b_host_io_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a6b_host_io_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a6b_host_io_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                          RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                          RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A6c: AX AI DMA convert + host sample ring (no device required).
    add_executable(scr_a6c_ax_audio_buffer_test EXCLUDE_FROM_ALL
                   tools/a6c_ax_audio_buffer_test/main.cpp runtime/audio/audio_convert.cpp)
    target_include_directories(scr_a6c_ax_audio_buffer_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a6c_ax_audio_buffer_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6c_ax_audio_buffer_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a6c_ax_audio_buffer_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6c_ax_audio_buffer_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a6c_ax_audio_buffer_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a6c_ax_audio_buffer_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                  RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A6d: bounded async host I/O + zlib inflate (no game NAND / disc required).
    # Uses ExternalProject zlib (scr_zlib / SCR_ZLIB_LIB) — same as scr_archive (needed on MinGW).
    add_executable(scr_a6d_async_asset_io_test EXCLUDE_FROM_ALL
                   tools/a6d_async_asset_io_test/main.cpp
                   runtime/ios/async_io.cpp runtime/ios/host_io.cpp runtime/ios/host_inflate.cpp
                   runtime/ios/fs_atomic.cpp)
    target_include_directories(scr_a6d_async_asset_io_test PRIVATE runtime ${SCR_DEPS_INSTALL}/include)
    add_dependencies(scr_a6d_async_asset_io_test scr_zlib)
    target_link_libraries(scr_a6d_async_asset_io_test PRIVATE ${SCR_ZLIB_LIB})
    if(LINUX)
        target_compile_options(scr_a6d_async_asset_io_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6d_async_asset_io_test PRIVATE -static-libstdc++ -static-libgcc)
        target_link_libraries(scr_a6d_async_asset_io_test PRIVATE pthread)
    endif()
    if(MINGW)
        target_compile_options(scr_a6d_async_asset_io_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6d_async_asset_io_test PRIVATE -static-libstdc++ -static-libgcc)
        target_link_libraries(scr_a6d_async_asset_io_test PRIVATE pthread)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a6d_async_asset_io_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a6d_async_asset_io_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                 RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                 RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # Display-list replay applies the list's current BP / XF / indexed-XF values
    # after the list is rewritten in place (black / tinted objects regression).
    add_executable(scr_dl_replay_ir_refresh_test EXCLUDE_FROM_ALL
                   tools/dl_replay_ir_refresh_test/main.cpp runtime/gx/gx_dl_replay.cpp)
    target_include_directories(scr_dl_replay_ir_refresh_test PRIVATE runtime)
    if(LINUX OR MINGW)
        target_compile_options(scr_dl_replay_ir_refresh_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_dl_replay_ir_refresh_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_dl_replay_ir_refresh_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_dl_replay_ir_refresh_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A6e: Vulkan default / resolve precedence (no GPU required).
    add_executable(scr_a6e_renderer_default_test EXCLUDE_FROM_ALL
                   tools/a6e_renderer_default_test/main.cpp runtime/gx/gfx_backend.cpp)
    target_include_directories(scr_a6e_renderer_default_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a6e_renderer_default_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6e_renderer_default_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a6e_renderer_default_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6e_renderer_default_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a6e_renderer_default_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a6e_renderer_default_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A6f: launcher settings → Vulkan present/aniso plumbing (no GPU).
    add_executable(scr_a6f_launcher_settings_test EXCLUDE_FROM_ALL
                   tools/a6f_launcher_settings_test/main.cpp)
    target_include_directories(scr_a6f_launcher_settings_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a6f_launcher_settings_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6f_launcher_settings_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a6f_launcher_settings_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a6f_launcher_settings_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a6f_launcher_settings_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a6f_launcher_settings_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7a: XF seal ownership + SubmitDraw contract (VkGx stubbed; no GPU).
    add_executable(scr_a7a_native_render_test EXCLUDE_FROM_ALL
                   tools/a7a_native_render_test/main.cpp runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7a_native_render_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7a_native_render_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7a_native_render_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7a_native_render_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7a_native_render_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7a_native_render_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7a_native_render_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7b: vertex/index seal ownership + A7a XF regression (VkGx stubbed; no GPU).
    add_executable(scr_a7b_geom_ownership_test EXCLUDE_FROM_ALL
                   tools/a7b_geom_ownership_test/main.cpp runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7b_geom_ownership_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7b_geom_ownership_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7b_geom_ownership_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7b_geom_ownership_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7b_geom_ownership_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7b_geom_ownership_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7b_geom_ownership_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                  RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7c: texture/sampler seal ownership + A7a/A7b regression (VkGx stubbed; no GPU).
    add_executable(scr_a7c_texture_ownership_test EXCLUDE_FROM_ALL
                   tools/a7c_texture_ownership_test/main.cpp runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7c_texture_ownership_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7c_texture_ownership_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7c_texture_ownership_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7c_texture_ownership_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7c_texture_ownership_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7c_texture_ownership_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7c_texture_ownership_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                     RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                     RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7d: material/shader-key seal ownership + A7a–A7c regression (VkGx stubbed; no GPU).
    add_executable(scr_a7d_material_ownership_test EXCLUDE_FROM_ALL
                   tools/a7d_material_ownership_test/main.cpp runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7d_material_ownership_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7d_material_ownership_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7d_material_ownership_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7d_material_ownership_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7d_material_ownership_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7d_material_ownership_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7d_material_ownership_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                      RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                      RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7f: host-native shader IR translation + generation (no GPU).
    add_executable(scr_a7f_native_shader_ir_test EXCLUDE_FROM_ALL
                   tools/a7f_native_shader_ir_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7f_native_shader_ir_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7f_native_shader_ir_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7f_native_shader_ir_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7f_native_shader_ir_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7f_native_shader_ir_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7f_native_shader_ir_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7f_native_shader_ir_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})


    # A7g: host-native vertex layout translation + identity (no GPU).
    add_executable(scr_a7g_native_vertex_layout_test EXCLUDE_FROM_ALL
                   tools/a7g_native_vertex_layout_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7g_native_vertex_layout_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7g_native_vertex_layout_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7g_native_vertex_layout_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7g_native_vertex_layout_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7g_native_vertex_layout_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7g_native_vertex_layout_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7g_native_vertex_layout_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})


    # A7h: packed native vertex stream + layout packing (no GPU).
    add_executable(scr_a7h_native_vertex_stream_test EXCLUDE_FROM_ALL
                   tools/a7h_native_vertex_stream_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7h_native_vertex_stream_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7h_native_vertex_stream_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7h_native_vertex_stream_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7h_native_vertex_stream_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7h_native_vertex_stream_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7h_native_vertex_stream_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7h_native_vertex_stream_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # Specialised D3D11 HostVertex decode matches DecodeInto.
    add_executable(scr_d3d11_host_decode_fast_test EXCLUDE_FROM_ALL
                   tools/d3d11_host_decode_fast_test/main.cpp
                   runtime/gx/vertex_loader.cpp
                   runtime/gx/host_vtx_cache.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_transform.cpp)
    target_include_directories(scr_d3d11_host_decode_fast_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_d3d11_host_decode_fast_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_d3d11_host_decode_fast_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_d3d11_host_decode_fast_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_d3d11_host_decode_fast_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_d3d11_host_decode_fast_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_d3d11_host_decode_fast_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7i: direct GX → packed native vertex decode (oracle vs A7h pack; no GPU).
    add_executable(scr_a7i_direct_native_vertex_loader_test EXCLUDE_FROM_ALL
                   tools/a7i_direct_native_vertex_loader_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/gx/vertex_loader.cpp
                   runtime/gx/host_vtx_cache.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7i_direct_native_vertex_loader_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7i_direct_native_vertex_loader_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7i_direct_native_vertex_loader_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7i_direct_native_vertex_loader_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7i_direct_native_vertex_loader_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7i_direct_native_vertex_loader_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7i_direct_native_vertex_loader_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7j: native draw commands + GX prim expansion + index validation (no GPU).
    add_executable(scr_a7j_native_draw_command_test EXCLUDE_FROM_ALL
                   tools/a7j_native_draw_command_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7j_native_draw_command_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7j_native_draw_command_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7j_native_draw_command_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7j_native_draw_command_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7j_native_draw_command_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7j_native_draw_command_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7j_native_draw_command_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7k: native graphics pipeline identity (no GPU).
    add_executable(scr_a7k_native_pipeline_test EXCLUDE_FROM_ALL
                   tools/a7k_native_pipeline_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7k_native_pipeline_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7k_native_pipeline_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7k_native_pipeline_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7k_native_pipeline_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7k_native_pipeline_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7k_native_pipeline_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7k_native_pipeline_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7l: complete native draw packet (no GPU).
    add_executable(scr_a7l_native_draw_packet_test EXCLUDE_FROM_ALL
                   tools/a7l_native_draw_packet_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7l_native_draw_packet_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7l_native_draw_packet_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7l_native_draw_packet_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7l_native_draw_packet_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7l_native_draw_packet_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7l_native_draw_packet_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7l_native_draw_packet_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7m: EFB-copy freshness identity (no GPU).
    add_executable(scr_a7m_efb_freshness_test EXCLUDE_FROM_ALL
                   tools/a7m_efb_freshness_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7m_efb_freshness_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7m_efb_freshness_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7m_efb_freshness_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7m_efb_freshness_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7m_efb_freshness_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7m_efb_freshness_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7m_efb_freshness_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7n: native texture upload + GX decode oracle (no GPU).
    add_executable(scr_a7n_native_texture_upload_test EXCLUDE_FROM_ALL
                   tools/a7n_native_texture_upload_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                   runtime/gx/texture_decode.cpp
                   runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7n_native_texture_upload_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7n_native_texture_upload_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7n_native_texture_upload_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7n_native_texture_upload_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7n_native_texture_upload_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7n_native_texture_upload_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7n_native_texture_upload_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7o: native shader parameters + GPU UBO layout (no GPU).
    add_executable(scr_a7o_native_shader_parameters_test EXCLUDE_FROM_ALL
                   tools/a7o_native_shader_parameters_test/main.cpp
                   runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                   runtime/render/native_shader_parameters.cpp
                   runtime/gx/texture_decode.cpp
                   runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7o_native_shader_parameters_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7o_native_shader_parameters_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7o_native_shader_parameters_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7o_native_shader_parameters_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7o_native_shader_parameters_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7o_native_shader_parameters_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7o_native_shader_parameters_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7p: native shader resource layout + draw bindings (no GPU).
    add_executable(scr_a7p_native_resource_binding_test EXCLUDE_FROM_ALL
                   tools/a7p_native_resource_binding_test/main.cpp
                   runtime/gx/native_render.cpp
                   runtime/render/native_resource_layout.cpp
               runtime/render/native_resource_lifetime.cpp
               runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                   runtime/render/native_shader_parameters.cpp
                   runtime/gx/texture_decode.cpp
                   runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7p_native_resource_binding_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7p_native_resource_binding_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7p_native_resource_binding_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7p_native_resource_binding_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7p_native_resource_binding_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7p_native_resource_binding_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7p_native_resource_binding_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7q: native resource retain + fence-aware retirement model (no GPU).
    add_executable(scr_a7q_native_resource_lifetime_test EXCLUDE_FROM_ALL
                   tools/a7q_native_resource_lifetime_test/main.cpp
                   runtime/gx/native_render.cpp
                   runtime/render/native_resource_layout.cpp
                   runtime/render/native_resource_lifetime.cpp
               runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                   runtime/render/native_shader_parameters.cpp
                   runtime/gx/texture_decode.cpp
                   runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7q_native_resource_lifetime_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7q_native_resource_lifetime_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7q_native_resource_lifetime_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7q_native_resource_lifetime_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7q_native_resource_lifetime_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7q_native_resource_lifetime_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7q_native_resource_lifetime_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7r: ordered native frame command stream (no GPU).
    add_executable(scr_a7r_native_frame_stream_test EXCLUDE_FROM_ALL
                   tools/a7r_native_frame_stream_test/main.cpp
                   runtime/gx/native_render.cpp
                   runtime/render/native_resource_layout.cpp
                   runtime/render/native_resource_lifetime.cpp
                   runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                   runtime/render/native_shader_parameters.cpp
                   runtime/gx/texture_decode.cpp
                   runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7r_native_frame_stream_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7r_native_frame_stream_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7r_native_frame_stream_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7r_native_frame_stream_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7r_native_frame_stream_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7r_native_frame_stream_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7r_native_frame_stream_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7s: native render-target / attachment descriptions (no GPU).
    add_executable(scr_a7s_native_render_target_test EXCLUDE_FROM_ALL
                   tools/a7s_native_render_target_test/main.cpp
                   runtime/gx/native_render.cpp
                   runtime/render/native_resource_layout.cpp
                   runtime/render/native_resource_lifetime.cpp
                   runtime/render/native_frame.cpp
                   runtime/render/native_render_target.cpp
                   runtime/render/native_shader_parameters.cpp
                   runtime/gx/texture_decode.cpp
                   runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7s_native_render_target_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7s_native_render_target_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7s_native_render_target_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7s_native_render_target_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7s_native_render_target_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7s_native_render_target_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7s_native_render_target_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7t: exact native attachment resource ownership (no GPU).
    add_executable(scr_a7t_native_target_resources_test EXCLUDE_FROM_ALL
                   tools/a7t_native_target_resources_test/main.cpp
                   runtime/gx/native_render.cpp
                   runtime/render/native_resource_layout.cpp
                   runtime/render/native_resource_lifetime.cpp
                   runtime/render/native_frame.cpp
                   runtime/render/native_render_target.cpp
                   runtime/render/native_shader_parameters.cpp
                   runtime/gx/texture_decode.cpp
                   runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7t_native_target_resources_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a7t_native_target_resources_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7t_native_target_resources_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7t_native_target_resources_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7t_native_target_resources_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7t_native_target_resources_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7t_native_target_resources_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7u: native Vulkan backend boundary (include rules + sealed contracts; no GPU).
    add_executable(scr_a7u_vulkan_backend_boundary_test EXCLUDE_FROM_ALL
                   tools/a7u_vulkan_backend_boundary_test/main.cpp
                   runtime/gx/native_render.cpp
                   runtime/render/native_resource_layout.cpp
                   runtime/render/native_resource_lifetime.cpp
                   runtime/render/native_frame.cpp
                   runtime/render/native_render_target.cpp
                   runtime/render/native_shader_parameters.cpp
                   runtime/gx/texture_decode.cpp
                   runtime/render/native_texture.cpp
                   runtime/render/native_shader_ir.cpp
                   runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp
                   runtime/gx/shadergen_glsl.cpp)
    target_include_directories(scr_a7u_vulkan_backend_boundary_test PRIVATE runtime)
    target_compile_definitions(scr_a7u_vulkan_backend_boundary_test PRIVATE
                               SCR_REPO_ROOT=\"${CMAKE_SOURCE_DIR}\")
    if(LINUX)
        target_compile_options(scr_a7u_vulkan_backend_boundary_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7u_vulkan_backend_boundary_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a7u_vulkan_backend_boundary_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a7u_vulkan_backend_boundary_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a7u_vulkan_backend_boundary_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a7u_vulkan_backend_boundary_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A7e: clear / EFB / XFB NativeRender facades (VkGx stubbed; no GPU).
    foreach(a7e_t scr_a7e_clear_facade_test scr_a7e_efb_facade_test scr_a7e_xfb_facade_test)
        if(a7e_t STREQUAL "scr_a7e_clear_facade_test")
            set(a7e_src tools/a7e_clear_facade_test/main.cpp)
        elseif(a7e_t STREQUAL "scr_a7e_efb_facade_test")
            set(a7e_src tools/a7e_efb_facade_test/main.cpp)
        else()
            set(a7e_src tools/a7e_xfb_facade_test/main.cpp)
        endif()
        add_executable(${a7e_t} EXCLUDE_FROM_ALL ${a7e_src} runtime/gx/native_render.cpp
               runtime/render/native_resource_layout.cpp
               runtime/render/native_resource_lifetime.cpp
               runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
               runtime/render/native_shader_parameters.cpp
                       runtime/gx/texture_decode.cpp
                       runtime/render/native_texture.cpp
                       runtime/render/native_shader_ir.cpp runtime/render/native_vertex_layout.cpp
                   runtime/render/native_draw.cpp
                   runtime/render/native_pipeline.cpp runtime/gx/shadergen_glsl.cpp)
        target_include_directories(${a7e_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a7e_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a7e_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a7e_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a7e_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MSVC_FRONTEND)
            target_compile_options(${a7e_t} PRIVATE /EHsc /utf-8)
        endif()
        set_target_properties(${a7e_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # The native-render tests link native_render.cpp without gfx_direct.cpp or the Vulkan
    # backend: flags, stats and the immediate draw come from shared stubs.
    foreach(a7_t scr_a7a_native_render_test scr_a7b_geom_ownership_test scr_a7c_texture_ownership_test
                 scr_a7d_material_ownership_test scr_a7e_clear_facade_test scr_a7e_efb_facade_test
                 scr_a7e_xfb_facade_test scr_a7f_native_shader_ir_test scr_a7g_native_vertex_layout_test
                 scr_a7h_native_vertex_stream_test scr_a7i_direct_native_vertex_loader_test
                 scr_a7j_native_draw_command_test scr_a7k_native_pipeline_test scr_a7l_native_draw_packet_test
                 scr_a7m_efb_freshness_test scr_a7n_native_texture_upload_test
                 scr_a7o_native_shader_parameters_test scr_a7p_native_resource_binding_test
                 scr_a7q_native_resource_lifetime_test scr_a7r_native_frame_stream_test
                 scr_a7s_native_render_target_test scr_a7t_native_target_resources_test)
        target_sources(${a7_t} PRIVATE tools/test_stubs/native_render_stubs.cpp)
    endforeach()
    target_sources(scr_a7i_direct_native_vertex_loader_test PRIVATE tools/test_stubs/vertex_loader_stubs.cpp)
    # These check the sealed SubmitDraw contract (A7a seal ownership and what builds on it). The
    # game no longer takes that path for D3D11 draws (A190: Flush draws immediately), so they run
    # with the immediate paths off. The immediate path itself has no unit test here.
    foreach(a7_t scr_a7a_native_render_test scr_a7l_native_draw_packet_test scr_a7q_native_resource_lifetime_test
                 scr_a7s_native_render_target_test scr_a7t_native_target_resources_test)
        target_compile_definitions(${a7_t} PRIVATE SCR_TEST_SEALED_SUBMIT=1)
    endforeach()

    # Header-only nand_paths backup/restore (tests use rootOverride; no IOS/platform link)
    add_executable(scr_nand_backup_test EXCLUDE_FROM_ALL tools/nand_backup_test/main.cpp)
    target_include_directories(scr_nand_backup_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_nand_backup_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h -std=c++20)
        target_link_options(scr_nand_backup_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_nand_backup_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_nand_backup_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                          RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                          RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # music_asset host launcher (Windows redistributable; optional on Linux — bash wrapper remains default)
    add_executable(music_asset tools/music_asset_launcher.cpp)
    target_compile_features(music_asset PRIVATE cxx_std_20)
    if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Windows")
        target_compile_definitions(music_asset PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        if(MINGW)
            target_compile_options(music_asset PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(music_asset PRIVATE -static-libstdc++ -static-libgcc)
        endif()
    else()
        target_compile_options(music_asset PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(music_asset PRIVATE -static-libstdc++ -static-libgcc)
        # Avoid clobbering the POSIX tools/music_asset bash script in the source tree.
        set_target_properties(music_asset PROPERTIES OUTPUT_NAME music_asset_launcher)
    endif()
    set_target_properties(music_asset PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                 RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                 RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # Platform stubs live in the test; only music_tool.cpp is linked from the runtime.
    add_executable(scr_platform_test EXCLUDE_FROM_ALL tools/platform_test/main.cpp
                                       runtime/audio/music_tool.cpp)
    target_include_directories(scr_platform_test PRIVATE runtime)
    if(LINUX OR MINGW)
        target_compile_options(scr_platform_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_platform_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Windows")
        target_compile_definitions(scr_platform_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_platform_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_platform_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                        RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # Real Platform_RunProcess implementation (not stubs).
    add_executable(scr_run_process_test EXCLUDE_FROM_ALL tools/run_process_test/main.cpp
                                       runtime/platform/run_process.cpp)
    target_include_directories(scr_run_process_test PRIVATE runtime)
    if(LINUX OR MINGW)
        target_compile_options(scr_run_process_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_run_process_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Windows")
        target_compile_definitions(scr_run_process_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_run_process_test PRIVATE /EHsc /utf-8)
    endif()
    if(MINGW)
        set_target_properties(scr_run_process_test PROPERTIES WIN32_EXECUTABLE FALSE)
        target_link_options(scr_run_process_test PRIVATE -mconsole
                            -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
    endif()
    set_target_properties(scr_run_process_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                          RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                          RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_config_test EXCLUDE_FROM_ALL tools/config_test/main.cpp runtime/config.cpp runtime/ios/fs_atomic.cpp)
    target_include_directories(scr_config_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_config_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_config_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_config_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_config_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                     RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                     RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_a3b_camera_math_test EXCLUDE_FROM_ALL
                   tools/a3b_camera_math_test/main.cpp runtime/debug/a3b_camera_math.cpp)
    target_include_directories(scr_a3b_camera_math_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a3b_camera_math_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a3b_camera_math_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a3b_camera_math_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a3b_camera_math_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_pose_capture_test EXCLUDE_FROM_ALL
                   tools/pose_capture_test/main.cpp runtime/debug/pose_capture_math.cpp)
    target_include_directories(scr_pose_capture_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_pose_capture_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_pose_capture_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_pose_capture_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_pose_capture_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                            RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                            RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_a3u_classify_test EXCLUDE_FROM_ALL tools/a3u_classify_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a3u_classify_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a3u_classify_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a3u_classify_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                           RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                           RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A4c / A3x: Topo::Invalid sentinel must stay distinct from live topologies.
    add_executable(scr_topo_invalid_test EXCLUDE_FROM_ALL tools/topo_invalid_test/main.cpp)
    if(LINUX)
        target_link_options(scr_topo_invalid_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_topo_invalid_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_topo_invalid_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A4k: HLSL/GLSL fog + lighting formula parity (TR1 outdoor configs).
    add_executable(scr_fog_light_parity_test EXCLUDE_FROM_ALL
                   tools/fog_light_parity_test/main.cpp
                   runtime/gx/shadergen.cpp
                   runtime/gx/shadergen_glsl.cpp
                   runtime/render/native_shader_ir.cpp)
    target_include_directories(scr_fog_light_parity_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_fog_light_parity_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_fog_light_parity_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_fog_light_parity_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_fog_light_parity_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                  RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # I1: short-press edge latch (host→guest transition preservation).
    add_executable(scr_input_edges_test EXCLUDE_FROM_ALL
                   tools/input_edges_test/main.cpp
                   runtime/input/input_edges.cpp)
    target_include_directories(scr_input_edges_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_input_edges_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_input_edges_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_input_edges_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_input_edges_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A4j: GX cull → CW-front hardware mapping (sky coverage regression).
    add_executable(scr_cull_winding_test EXCLUDE_FROM_ALL tools/cull_winding_test/main.cpp)
    target_include_directories(scr_cull_winding_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_cull_winding_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_cull_winding_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_cull_winding_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_cull_winding_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5b: GXLoadTexMtxImm XF address/count mapping (SNCP8P 8036EF50).
    add_executable(scr_a5b_texmtx_addr_test EXCLUDE_FROM_ALL tools/a5b_texmtx_addr_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5b_texmtx_addr_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5b_texmtx_addr_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5c: BP shadow classification + SNCP8P PE/TEV pack parity.
    add_executable(scr_a5c_bp_shadow_test EXCLUDE_FROM_ALL tools/a5c_bp_shadow_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5c_bp_shadow_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5c_bp_shadow_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5d: hot BP meanings + SU/KSEL pack parity.
    add_executable(scr_a5d_bp_hot_test EXCLUDE_FROM_ALL tools/a5d_bp_hot_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5d_bp_hot_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5d_bp_hot_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5e: GXTexObj layout + TX BP pack parity.
    add_executable(scr_a5e_texobj_state_test EXCLUDE_FROM_ALL tools/a5e_texobj_state_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5e_texobj_state_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5e_texobj_state_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5f: deferred BP dirty families + KSEL flush equivalence.
    add_executable(scr_a5f_bp_deferred_state_test EXCLUDE_FROM_ALL tools/a5f_bp_deferred_state_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5f_bp_deferred_state_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5f_bp_deferred_state_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5g: indexed XF opcode/addr pack parity + apply equivalence.
    add_executable(scr_a5g_indexed_xf_test EXCLUDE_FROM_ALL tools/a5g_indexed_xf_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5g_indexed_xf_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5g_indexed_xf_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5h: indexed XF opcode coverage + DL playback packing equivalence.
    add_executable(scr_a5h_indexed_xf_playback_test EXCLUDE_FROM_ALL tools/a5h_indexed_xf_playback_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5h_indexed_xf_playback_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5h_indexed_xf_playback_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5i: indexed XF guest-read / identical dirty / endian convert equivalence.
    add_executable(scr_a5i_indexed_xf_data_path_test EXCLUDE_FROM_ALL tools/a5i_indexed_xf_data_path_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5i_indexed_xf_data_path_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5i_indexed_xf_data_path_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5j: indexed XF consecutive dispatch / FIFO cursor packing.
    add_executable(scr_a5j_indexed_xf_dispatch_test EXCLUDE_FROM_ALL tools/a5j_indexed_xf_dispatch_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5j_indexed_xf_dispatch_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5j_indexed_xf_dispatch_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5k: indexed XF flush barrier ordering + tex-cache skip model.
    add_executable(scr_a5k_indexed_xf_flush_order_test EXCLUDE_FROM_ALL tools/a5k_indexed_xf_flush_order_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5k_indexed_xf_flush_order_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5k_indexed_xf_flush_order_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5l: Vulkan draw sticky descriptor / bind-skip semantics.
    add_executable(scr_a5l_vulkan_draw_optimisation_test EXCLUDE_FROM_ALL tools/a5l_vulkan_draw_optimisation_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5l_vulkan_draw_optimisation_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5l_vulkan_draw_optimisation_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5m: Vulkan geometry ring / mid-frame flush reclaim model.
    add_executable(scr_a5m_vulkan_geometry_stream_test EXCLUDE_FROM_ALL tools/a5m_vulkan_geometry_stream_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5m_vulkan_geometry_stream_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5m_vulkan_geometry_stream_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5n: Vulkan XF dirty-range dedup / generation / slot lifetime model.
    add_executable(scr_a5n_vulkan_xf_upload_test EXCLUDE_FROM_ALL tools/a5n_vulkan_xf_upload_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5n_vulkan_xf_upload_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5n_vulkan_xf_upload_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5o: sticky shader/pipeline reuse + geometry copy model.
    add_executable(scr_a5o_vulkan_shader_geometry_test EXCLUDE_FROM_ALL tools/a5o_vulkan_shader_geometry_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5o_vulkan_shader_geometry_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5o_vulkan_shader_geometry_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5p: last-key / last-N lookup + pipeline-cache header validation model.
    add_executable(scr_a5p_vulkan_shader_pipeline_cache_test EXCLUDE_FROM_ALL tools/a5p_vulkan_shader_pipeline_cache_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5p_vulkan_shader_pipeline_cache_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5p_vulkan_shader_pipeline_cache_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A5q: texture content-hash / sticky invalidation / XF generation model.
    add_executable(scr_a5q_vulkan_render_state_test EXCLUDE_FROM_ALL tools/a5q_vulkan_render_state_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5q_vulkan_render_state_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5q_vulkan_render_state_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_a5q_texture_identity_test EXCLUDE_FROM_ALL tools/a5q_texture_identity_test/main.cpp)
    add_executable(scr_a5q_texture_retirement_test EXCLUDE_FROM_ALL tools/a5q_texture_retirement_test/main.cpp)
    add_executable(scr_a5q_xf_state_correctness_test EXCLUDE_FROM_ALL tools/a5q_xf_state_correctness_test/main.cpp)
    add_executable(scr_a5q_tev_hud_state_test EXCLUDE_FROM_ALL tools/a5q_tev_hud_state_test/main.cpp)
    add_executable(scr_a5q_efb_copy_correctness_test EXCLUDE_FROM_ALL tools/a5q_efb_copy_correctness_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a5q_texture_identity_test PRIVATE -static-libstdc++ -static-libgcc)
        target_link_options(scr_a5q_texture_retirement_test PRIVATE -static-libstdc++ -static-libgcc)
        target_link_options(scr_a5q_xf_state_correctness_test PRIVATE -static-libstdc++ -static-libgcc)
        target_link_options(scr_a5q_tev_hud_state_test PRIVATE -static-libstdc++ -static-libgcc)
        target_link_options(scr_a5q_efb_copy_correctness_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a5q_texture_identity_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    set_target_properties(scr_a5q_texture_retirement_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    set_target_properties(scr_a5q_xf_state_correctness_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    set_target_properties(scr_a5q_tev_hud_state_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    set_target_properties(scr_a5q_efb_copy_correctness_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                              RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_shader_cache_test EXCLUDE_FROM_ALL
                   tools/shader_cache_test/main.cpp runtime/gx/shader_cache.cpp)
    target_include_directories(scr_shader_cache_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_shader_cache_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_shader_cache_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_shader_cache_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_shader_cache_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                            RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                            RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A4f: EFB-copy format conversion + mip dims + GLSL lighting type compile check.
    add_executable(scr_efb_copy_tex_test EXCLUDE_FROM_ALL
                   tools/efb_copy_tex_test/main.cpp
                   runtime/gx/shadergen_glsl.cpp
                   runtime/render/native_shader_ir.cpp)
    target_include_directories(scr_efb_copy_tex_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_efb_copy_tex_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_efb_copy_tex_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_efb_copy_tex_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_efb_copy_tex_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                            RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                            RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    add_executable(scr_movie_mod_test EXCLUDE_FROM_ALL
                   tools/movie_mod_test/main.cpp runtime/ios/movie_mod.cpp)
    target_include_directories(scr_movie_mod_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_movie_mod_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_movie_mod_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_movie_mod_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_movie_mod_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
endif()

# ---------------------------------------------------------------- Platform libraries
# Downloaded at configure time, pinned like nod and ImGui; their shared libraries are copied
# next to the executable (out/ / out-windows/) and into the AppImage (tools/package_linux.sh).
#   SDL3 (https://libsdl.org, zlib): Linux window/input/audio; Windows/Wine gamepads (HIDAPI
#     DualShock/DualSense + XInput Xbox). Win32 windowing stays native.
#   dxvk-native / vkd3d-shader: Linux only.
# A4b: Vulkan headers on Linux + Windows (loader comes from the GPU driver / SDL).
if(LINUX OR WIN32)
    FetchContent_Declare(vulkan_headers
        URL https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-1.4.341.0.tar.gz
        URL_HASH SHA256=d73bc5036b6556b741f6985ff600ca720308c5f2850e4a43ceb498bd3de069e7
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        SOURCE_SUBDIR none)   # headers only: no add_subdirectory
    FetchContent_MakeAvailable(vulkan_headers)
endif()

if(LINUX OR WIN32)
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    # SDL's check_symbol_exists accepts an implicit declaration of the standard
    # addchdir spelling on glibc where <spawn.h> exposes only the _np form. SDL
    # then compiles that header-dependent call with implicit declarations
    # treated as errors. Force its documented _np fallback on Linux.
    if(LINUX)
        set(HAVE_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR "" CACHE INTERNAL
            "Use posix_spawn_file_actions_addchdir_np on Linux" FORCE)
    endif()
    # Windows gamepad build: skip unused video/audio host backends where practical.
    if(WIN32)
        set(SDL_RENDER_D3D OFF CACHE BOOL "" FORCE)
        set(SDL_RENDER_D3D11 OFF CACHE BOOL "" FORCE)
        set(SDL_RENDER_D3D12 OFF CACHE BOOL "" FORCE)
        set(SDL_RENDER_VULKAN OFF CACHE BOOL "" FORCE)
        set(SDL_RENDER_OGL OFF CACHE BOOL "" FORCE)
        set(SDL_RENDER_OGL_ES2 OFF CACHE BOOL "" FORCE)
        set(SDL_RENDER_METAL OFF CACHE BOOL "" FORCE)
        set(SDL_RENDER_GPU OFF CACHE BOOL "" FORCE)
    endif()
    FetchContent_Declare(SDL3
        URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz
        URL_HASH SHA256=9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
    FetchContent_MakeAvailable(SDL3)
endif()

if(LINUX)
    FetchContent_Declare(dxvk_native
        URL https://github.com/doitsujin/dxvk/releases/download/v3.1.1/dxvk-native-3.1.1-steamrt-sniper.tar.gz
        URL_HASH SHA256=506fa1ea5bb6ce9a89e11436f7ab5191bc0196e8a577e0cf0b16a45bbc9991b7
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
    FetchContent_MakeAvailable(dxvk_native)   # the archive's usr/ becomes the source dir
    set(DXVK_LIBS ${dxvk_native_SOURCE_DIR}/lib/libdxvk_d3d11.so.0 ${dxvk_native_SOURCE_DIR}/lib/libdxvk_dxgi.so.0)
    add_library(dxvk INTERFACE)
    target_include_directories(dxvk SYSTEM INTERFACE ${dxvk_native_SOURCE_DIR}/include/dxvk)
    target_link_libraries(dxvk INTERFACE ${DXVK_LIBS})

    # SPIR-V headers for vkd3d-shader (Khronos, Apache-2.0/MIT, headers only).
    FetchContent_Declare(spirv_headers
        URL https://github.com/KhronosGroup/SPIRV-Headers/archive/refs/tags/vulkan-sdk-1.4.341.0.tar.gz
        URL_HASH SHA256=cab0a654c4917e16367483296b44cdb1d614e3120c721beafcd37e3a8580486c
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        SOURCE_SUBDIR none)
    FetchContent_MakeAvailable(spirv_headers)
    include(ExternalProject)
    ExternalProject_Add(vkd3d_build
        URL https://dl.winehq.org/vkd3d/source/vkd3d-1.19.tar.xz
        URL_HASH SHA256=034613605baab8ba84674f8d272cf22b5e86bc6bc03fc5728ef9bce07308baa6
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE   # the archive's times: else make reruns autotools
        CONFIGURE_COMMAND <SOURCE_DIR>/configure --disable-tests --disable-demos --disable-doxygen-doc --enable-static
                          --without-ncurses --without-opengl --without-xcb --with-spirv-tools=no
                          CC=${CMAKE_C_COMPILER} "CFLAGS=-O2 -fPIC -fno-lto"
                          "CPPFLAGS=-I${vulkan_headers_SOURCE_DIR}/include -I${spirv_headers_SOURCE_DIR}/include"
        BUILD_COMMAND make -j8
        INSTALL_COMMAND ""
        BUILD_BYPRODUCTS <BINARY_DIR>/.libs/libvkd3d-shader.a)
    ExternalProject_Get_Property(vkd3d_build SOURCE_DIR BINARY_DIR)
    file(MAKE_DIRECTORY ${SOURCE_DIR}/include)
    add_library(vkd3d_shader INTERFACE)
    add_dependencies(vkd3d_shader vkd3d_build)
    target_include_directories(vkd3d_shader SYSTEM INTERFACE ${SOURCE_DIR}/include)
    target_link_libraries(vkd3d_shader INTERFACE ${BINARY_DIR}/.libs/libvkd3d-shader.a m pthread)
endif()

# ---------------------------------------------------------------- Dear ImGui (launcher, settings overlay)
# https://github.com/ocornut/imgui (MIT), downloaded at configure time
if(WIN32 OR LINUX)
    FetchContent_Declare(imgui
        URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.9b.tar.gz
        URL_HASH SHA256=21d8a0a565e85dce943e375db00812c2f3f0ab21f3f0f7964e364a63422d7f99
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
    FetchContent_MakeAvailable(imgui)
    add_library(imgui STATIC ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
                             ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
                             ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
                             ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
    target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
    target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS
                                            IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
    if(TARGET vulkan_headers OR DEFINED vulkan_headers_SOURCE_DIR)
        target_include_directories(imgui PRIVATE ${vulkan_headers_SOURCE_DIR}/include)
    endif()
    if(WIN32)
        target_sources(imgui PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp)
        # Gamepad nav comes from Ui_FeedGamepadFromPads() (packed XInput slots). Disable
        # ImGui's built-in user-0-only XInput poll to avoid duplicate button events.
        target_compile_definitions(imgui PRIVATE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)
    else()
        target_sources(imgui PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp)
        target_link_libraries(imgui PUBLIC SDL3::SDL3 dxvk)
    endif()
endif()

if(NOT EXISTS ${CMAKE_SOURCE_DIR}/generated/sources.cmake)
    # Reconfigure by itself once tools/build_generated.py has filled generated/
    file(MAKE_DIRECTORY ${CMAKE_SOURCE_DIR}/generated)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/generated)
    message(WARNING "generated/ is empty: only scr_install is built. Install the game data "
                    "(out/scr_install <disc image>), run tools/build_generated.py, then build again.")
    return()
endif()
include(${CMAKE_SOURCE_DIR}/generated/sources.cmake)

# ---------------------------------------------------------------- recompiled game code
add_library(ppcrecomp OBJECT ${PPC_RECOMP_SOURCES})
target_include_directories(ppcrecomp PUBLIC runtime/cpu generated)
if(MSVC_FRONTEND)
    # Always optimized (unoptimized recomp is unusable). Avoid /Zi (shared PDB) + /Ob2 on these
    # multi‑MB TUs — MSVC hits C1002 "out of heap space in pass 2" under parallel RelWithDebInfo.
    # /Z7 embeds debug info per .obj; /Ob1 keeps inlining lighter. Prefer clang-cl if available.
    target_compile_options(ppcrecomp PRIVATE /O2 /Ob1 /GS- /EHs-c- /Z7)
    if(CLANG)
        target_compile_options(ppcrecomp PRIVATE -Wno-unused-label -Wno-unused-variable)
    else()
        target_compile_options(ppcrecomp PRIVATE /bigobj /wd4102 /wd4244 /wd4146 /wd4018)
    endif()
    # Ensure config-default /Zi does not also apply (CMake may still inject it for RelWithDebInfo).
    set_property(TARGET ppcrecomp PROPERTY MSVC_DEBUG_INFORMATION_FORMAT Embedded)
else()
    target_compile_options(ppcrecomp PRIVATE -O2 -fno-exceptions -fno-strict-aliasing -w)
    if(MINGW)
        # COFF section limit; several recomp TUs exceed the default object size.
        target_compile_options(ppcrecomp PRIVATE -Wa,-mbig-obj)
    endif()
endif()

if(NOT WIN32 AND NOT LINUX)
    message(STATUS "The runtime supports Windows and Linux: building the recompiled code (ppcrecomp) only")
    return()
endif()

# ---------------------------------------------------------------- runtime
# shared code, plus one platform's implementation of runtime/platform/*.h
file(GLOB_RECURSE RUNTIME_SOURCES CONFIGURE_DEPENDS runtime/*.cpp)
list(FILTER RUNTIME_SOURCES EXCLUDE REGEX "/runtime/(install|platform)/")
if(NOT SCR_ONLINE)
    list(FILTER RUNTIME_SOURCES EXCLUDE REGEX "/runtime/net/netplay(_puppet)?[.]cpp$")
endif()
if(WIN32)
    file(GLOB PLATFORM_SOURCES CONFIGURE_DEPENDS runtime/platform/win32/*.cpp)
else()
    file(GLOB PLATFORM_SOURCES CONFIGURE_DEPENDS runtime/platform/linux/*.cpp)
endif()
list(FILTER PLATFORM_SOURCES EXCLUDE REGEX "/sha1[.]cpp$")   # in scr_installer
list(APPEND RUNTIME_SOURCES ${PLATFORM_SOURCES})
list(APPEND RUNTIME_SOURCES runtime/platform/run_process.cpp)
list(APPEND RUNTIME_SOURCES runtime/platform/sdl_gamepad.cpp)
add_executable(SonicColorsRecomp ${RUNTIME_SOURCES})
if(SCR_ONLINE)
    target_compile_definitions(SonicColorsRecomp PRIVATE SCR_ONLINE)
endif()
target_include_directories(SonicColorsRecomp PRIVATE runtime runtime/cpu generated)
if(TARGET vulkan_headers OR DEFINED vulkan_headers_SOURCE_DIR)
    target_include_directories(SonicColorsRecomp PRIVATE ${vulkan_headers_SOURCE_DIR}/include)
endif()
target_sources(SonicColorsRecomp PRIVATE $<TARGET_OBJECTS:ppcrecomp>)
# version shown in the launcher and the overlay, refreshed on every build
set(SCR_VERSION_CPP ${CMAKE_BINARY_DIR}/scr_version.cpp)
add_custom_target(scr_version
    COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_SOURCE_DIR} -DVERSION_OUT=${SCR_VERSION_CPP}
            -P ${CMAKE_SOURCE_DIR}/tools/version.cmake
    BYPRODUCTS ${SCR_VERSION_CPP} VERBATIM)
target_sources(SonicColorsRecomp PRIVATE ${SCR_VERSION_CPP})
add_dependencies(SonicColorsRecomp scr_version)
if(WIN32)
    # MinGW ships xaudio2_8/xaudio2_9 import libs, not a bare libxaudio2.a.
    if(MINGW)
        set(SCR_XAUDIO_LIB xaudio2_9)
    else()
        set(SCR_XAUDIO_LIB xaudio2)
    endif()
    # SDL3 provides gamepads (HIDAPI DualShock/DualSense + XInput Xbox). No hard XInput link.
    # zlib via scr_archive (SCR_ZLIB_LIB); host_inflate uses the same headers/libs.
    target_link_libraries(SonicColorsRecomp PRIVATE scr_installer imgui scr_archive scr_json SDL3::SDL3
                          winhttp windowscodecs bcrypt d3d11 dxgi d3dcompiler winmm ole32 uuid shell32
                          psapi ${SCR_XAUDIO_LIB} dbghelp dwmapi ws2_32)
else()
    target_link_libraries(SonicColorsRecomp PRIVATE scr_installer imgui scr_archive scr_json SDL3::SDL3 dxvk vkd3d_shader pthread dl)
endif()
# Linux/native Windows: out/. Cross MinGW: out-windows/ (SCR_OUT_DIR).
set_target_properties(SonicColorsRecomp PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
if(SCR_CALL_COUNTS)
    set_target_properties(SonicColorsRecomp PROPERTIES OUTPUT_NAME SonicColorsRecomp_counts)
endif()
# licences of the libraries in the exe, shipped with it (package scripts copy licenses/)
set(SCR_LICENSES ${CMAKE_BINARY_DIR}/licenses)
file(DOWNLOAD https://raw.githubusercontent.com/encounter/nod/v2.0.0-alpha.12/LICENSE-MIT ${SCR_LICENSES}/nod-LICENSE-MIT.txt
     EXPECTED_HASH SHA256=544ffe9befaefa6b59ab1fdde58789069ba7c1b65432bdea273a16b2117909b7)
file(DOWNLOAD https://raw.githubusercontent.com/nlohmann/json/v3.12.0/LICENSE.MIT ${SCR_LICENSES}/nlohmann-json-LICENSE.MIT.txt
     EXPECTED_HASH SHA256=46a65cffd1ea955132d95a8dd921640714a8d6b537d2e4e482d31145ae95b603)
add_custom_command(TARGET SonicColorsRecomp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SCR_OUT_DIR}/licenses
    COMMAND ${CMAKE_COMMAND} -E copy ${SCR_LICENSES}/nod-LICENSE-MIT.txt ${SCR_LICENSES}/nlohmann-json-LICENSE.MIT.txt
            ${SCR_OUT_DIR}/licenses/
    COMMAND ${CMAKE_COMMAND} -E copy ${imgui_SOURCE_DIR}/LICENSE.txt ${SCR_OUT_DIR}/licenses/imgui-LICENSE.txt
    COMMAND ${CMAKE_COMMAND} -E copy ${SCR_DEPS_PREFIX}/libarchive/src/scr_libarchive/COPYING ${SCR_OUT_DIR}/licenses/libarchive-COPYING.txt
    COMMAND ${CMAKE_COMMAND} -E copy ${SCR_DEPS_PREFIX}/zlib/src/scr_zlib/LICENSE ${SCR_OUT_DIR}/licenses/zlib-LICENSE.txt
    COMMAND ${CMAKE_COMMAND} -E copy ${SCR_DEPS_PREFIX}/xz/src/scr_lzma/COPYING.0BSD ${SCR_OUT_DIR}/licenses/liblzma-COPYING.0BSD.txt
    VERBATIM)
# A3z: keep a complete portable DXBC cache next to the built exe so normal launches
# preload without --precompile-shaders. Prefer tracked data/shadercache.
if(EXISTS ${CMAKE_SOURCE_DIR}/data/shadercache/vs_keys.bin)
    add_custom_command(TARGET SonicColorsRecomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory ${SCR_OUT_DIR}/shadercache
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/data/shadercache
                ${SCR_OUT_DIR}/shadercache
        COMMENT "Sync data/shadercache → ${SCR_OUT_DIR}/shadercache"
        VERBATIM)
endif()
if(WIN32)
    target_compile_definitions(SonicColorsRecomp PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()
if(MSVC_FRONTEND)
    # /std comes from CMAKE_CXX_STANDARD (23) — do not also pass /std:c++latest (D9025).
    target_compile_options(SonicColorsRecomp PRIVATE /EHsc /utf-8 $<$<CONFIG:RelWithDebInfo>:/Ob2>)
    if(CLANG)
        target_compile_options(SonicColorsRecomp PRIVATE -Wno-unused-function -Wno-unused-variable)
    else()
        target_compile_options(SonicColorsRecomp PRIVATE /wd4611)
    endif()
    # NOICF: identical COMDAT folding can merge recomp thunks and break originals/crash maps.
    target_link_options(SonicColorsRecomp PRIVATE /STACK:268435456 /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /OPT:NOICF)
endif()
if(MINGW)
    set_target_properties(SonicColorsRecomp PROPERTIES WIN32_EXECUTABLE TRUE)
    target_compile_options(SonicColorsRecomp PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h
                           -fno-strict-aliasing -Wno-unused-function -Wno-unused-variable -Wa,-mbig-obj)
    # Large guest fiber stacks; static libgcc/libstdc++ so the zip needs no MinGW DLLs.
    # WIN32_EXECUTABLE (-mwindows): no console window next to the game; closing it killed the game.
    # main() stays the entry point. Platform_Init attaches to a terminal for the printing options.
    # Static libgcc/libstdc++. winpthread may still be dynamic; package_windows_cross.sh ships it.
    target_link_options(SonicColorsRecomp PRIVATE -Wl,--stack,268435456
                        -static-libgcc -static-libstdc++)
    # Prefer static winpthread when the archive is present (avoids shipping libwinpthread-1.dll).
    if(EXISTS /usr/x86_64-w64-mingw32/lib/libwinpthread.a)
        target_link_libraries(SonicColorsRecomp PRIVATE /usr/x86_64-w64-mingw32/lib/libwinpthread.a)
    endif()
    if(SCR_NOD_DLL)
        add_custom_command(TARGET SonicColorsRecomp POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SCR_NOD_DLL}" $<TARGET_FILE_DIR:SonicColorsRecomp>
            VERBATIM)
    endif()
    if(EXISTS /usr/x86_64-w64-mingw32/bin/libwinpthread-1.dll)
        add_custom_command(TARGET SonicColorsRecomp POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    /usr/x86_64-w64-mingw32/bin/libwinpthread-1.dll $<TARGET_FILE_DIR:SonicColorsRecomp>
            VERBATIM)
    endif()
    # SDL3.dll next to the exe (Wine + native Windows).
    add_custom_command(TARGET SonicColorsRecomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3-shared> $<TARGET_FILE_DIR:SonicColorsRecomp>
        VERBATIM)
endif()
if(LINUX)
    # MSVC runtime names (compat.h) everywhere; type punning as with MSVC
    target_compile_options(SonicColorsRecomp PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h
                           -fno-strict-aliasing -Wno-unused-function -Wno-unused-variable)
    # the C++ runtime inside the exe: it runs on distributions with an older libstdc++
    target_link_options(SonicColorsRecomp PRIVATE -static-libstdc++ -static-libgcc)
    # ThinLTO for the runtime's per-command and per-draw code: it is spread over many
    # files of small functions, which the compiler cannot inline across files otherwise.
    # The generated guest code stays out (it would dominate the link).
    option(SCR_RUNTIME_LTO "ThinLTO for runtime/gx, render, hw and cpu (clang + lld)" ON)
    find_program(SCR_LLD ld.lld)
    if(SCR_RUNTIME_LTO AND NOT SCR_LLD)
        message(WARNING "ld.lld not found: building without ThinLTO, slower than a normal build")
    endif()
    if(SCR_RUNTIME_LTO AND SCR_LLD AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        set(SCR_LTO_SOURCES ${RUNTIME_SOURCES})
        list(FILTER SCR_LTO_SOURCES INCLUDE REGEX "/runtime/(gx|render|hw|cpu)/")
        # Only in the game: the tests compile some of the same files and link normally.
        set_property(SOURCE ${SCR_LTO_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
            $<$<BOOL:$<TARGET_PROPERTY:SCR_USE_LTO>>:-flto=thin>)
        set_target_properties(SonicColorsRecomp PROPERTIES SCR_USE_LTO ON)
        target_link_options(SonicColorsRecomp PRIVATE -fuse-ld=lld -flto=thin
            -Wl,--thinlto-cache-dir=${CMAKE_BINARY_DIR}/thinlto-cache)
    endif()
    # finds libSDL3 and dxvk next to itself (out/ and the AppImage)
    set_target_properties(SonicColorsRecomp PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
    add_custom_command(TARGET SonicColorsRecomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_SONAME_FILE:SDL3-shared> ${DXVK_LIBS} $<TARGET_FILE_DIR:SonicColorsRecomp>
        VERBATIM)
endif()
