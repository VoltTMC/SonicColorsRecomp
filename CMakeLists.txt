cmake_minimum_required(VERSION 3.21)
# Let MSVC_DEBUG_INFORMATION_FORMAT control /Zi vs /Z7 (needed so ppcrecomp can avoid /Zi OOM).
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()

# Build with the presets in CMakePresets.json: clang-cl + Ninja on Windows (MSVC also
# works), clang + Ninja on Linux, MinGW-w64 cross from Linux (windows-mingw). The runtime
# keeps its platform code in runtime/platform: Win32, Direct3D 11, XInput and XAudio2 on
# Windows/Linux; SDL3 + Vulkan (A7v: no DXVK/D3D11/vkd3d-shader app deps)
# (docs/linux.md, docs/windows-cross.md).
project(SonicColorsRecomp LANGUAGES CXX)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(LINUX ON)
    enable_language(C)   # the libraries built from source (SDL3, libarchive, ...)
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
                   runtime/render/native_transform.cpp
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

    # A7v: Vulkan-only renderer / D3D11 retirement (no GPU).
    foreach(a7v_t scr_a7v_vulkan_only_renderer_test scr_a7v_renderer_configuration_migration_test
                  scr_a7v_launcher_vulkan_settings_test scr_a7v_no_legacy_backend_test)
        if(a7v_t STREQUAL "scr_a7v_vulkan_only_renderer_test")
            set(a7v_src tools/a7v_vulkan_only_renderer_test/main.cpp runtime/gx/gfx_backend.cpp)
        elseif(a7v_t STREQUAL "scr_a7v_renderer_configuration_migration_test")
            set(a7v_src tools/a7v_renderer_configuration_migration_test/main.cpp runtime/gx/gfx_backend.cpp)
        elseif(a7v_t STREQUAL "scr_a7v_launcher_vulkan_settings_test")
            set(a7v_src tools/a7v_launcher_vulkan_settings_test/main.cpp)
        else()
            set(a7v_src tools/a7v_no_legacy_backend_test/main.cpp)
        endif()
        add_executable(${a7v_t} EXCLUDE_FROM_ALL ${a7v_src})
        target_include_directories(${a7v_t} PRIVATE runtime)
        target_compile_definitions(${a7v_t} PRIVATE SCR_REPO_ROOT=\"${CMAKE_SOURCE_DIR}\")
        if(LINUX)
            target_compile_options(${a7v_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a7v_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a7v_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a7v_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MSVC_FRONTEND)
            target_compile_options(${a7v_t} PRIVATE /EHsc /utf-8)
        endif()
        set_target_properties(${a7v_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A7x: duplicate-window / Wayland opaque present / colour-space contracts.
    foreach(a7x_t scr_a7x_duplicate_top_level_window_test scr_a7x_launcher_handoff_visibility_test
                  scr_a7x_vulkan_surface_window_ownership_test scr_a7x_fullscreen_render_submission_test
                  scr_a7x_pipeline_state_completeness_test scr_a7x_render_target_content_test
                  scr_a7x_efb_xfb_content_preservation_test scr_a7x_colour_space_output_test)
        string(REPLACE "scr_" "" a7x_dir "${a7x_t}")
        set(a7x_libs "")
        if(a7x_t STREQUAL "scr_a7x_duplicate_top_level_window_test" OR
           a7x_t STREQUAL "scr_a7x_launcher_handoff_visibility_test" OR
           a7x_t STREQUAL "scr_a7x_vulkan_surface_window_ownership_test")
            set(a7x_libs SDL3::SDL3)
        endif()
        add_executable(${a7x_t} EXCLUDE_FROM_ALL tools/${a7x_dir}/main.cpp)
        target_include_directories(${a7x_t} PRIVATE runtime)
        if(a7x_libs)
            target_link_libraries(${a7x_t} PRIVATE ${a7x_libs})
        endif()
        if(LINUX)
            target_compile_options(${a7x_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a7x_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a7x_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A7y: Wayland FS present / swapchain readback contracts / overlay separation.
    foreach(a7y_t scr_a7y_wayland_swapchain_composite_alpha_test scr_a7y_final_swapchain_alpha_test
                  scr_a7y_final_swapchain_colour_test scr_a7y_fullscreen_guest_to_drawable_scaling_test
                  scr_a7y_fullscreen_viewport_scissor_test scr_a7y_overlay_game_surface_separation_test
                  scr_a7y_presentation_sync_test scr_a7y_swapchain_recreation_state_test)
        string(REPLACE "scr_" "" a7y_dir "${a7y_t}")
        add_executable(${a7y_t} EXCLUDE_FROM_ALL tools/${a7y_dir}/main.cpp)
        target_include_directories(${a7y_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a7y_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a7y_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a7y_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A7z: compositor-vs-swapchain proof / corner markers / overlay scale contracts.
    foreach(a7z_t scr_a7z_presented_frame_matches_swapchain_readback_test
                  scr_a7z_fullscreen_drawable_coordinate_test
                  scr_a7z_640x480_overlay_scaling_test
                  scr_a7z_overlay_disabled_game_output_test
                  scr_a7z_fullscreen_corner_marker_test
                  scr_a7z_swapchain_generation_frame_identity_test
                  scr_a7z_wayland_compositor_output_test)
        string(REPLACE "scr_" "" a7z_dir "${a7z_t}")
        add_executable(${a7z_t} EXCLUDE_FROM_ALL tools/${a7z_dir}/main.cpp)
        target_include_directories(${a7z_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a7z_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a7z_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a7z_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A80: guest GX/EFB frame health, EFB↔XFB correlation, cached-state invalidation.
    add_executable(scr_a80_frame_health_watchdog_test EXCLUDE_FROM_ALL
                   tools/a80_frame_health_watchdog_test/main.cpp
                   runtime/debug/a80_frame_health.cpp)
    target_include_directories(scr_a80_frame_health_watchdog_test PRIVATE runtime)
    foreach(a80_t scr_a80_efb_xfb_correlation_test scr_a80_gx_state_invalidation_test)
        string(REPLACE "scr_" "" a80_dir "${a80_t}")
        add_executable(${a80_t} EXCLUDE_FROM_ALL tools/${a80_dir}/main.cpp)
        target_include_directories(${a80_t} PRIVATE runtime)
    endforeach()
    foreach(a80_t scr_a80_frame_health_watchdog_test scr_a80_efb_xfb_correlation_test
                  scr_a80_gx_state_invalidation_test)
        if(LINUX)
            target_compile_options(${a80_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a80_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a80_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A81: outdoor black-rectangle — A5l sticky CB-boundary invalidation + isolation models.
    foreach(a81_t scr_a81_outdoor_black_rectangle_reproduction_test
                  scr_a81_optimization_isolation_test
                  scr_a81_descriptor_state_invalidation_test
                  scr_a81_xf_dirty_range_correctness_test
                  scr_a81_pipeline_fingerprint_completeness_test
                  scr_a81_sticky_dynamic_state_correctness_test
                  scr_a81_efb_region_preservation_test
                  scr_a81_default_optimization_configuration_test)
        string(REPLACE "scr_" "" a81_dir "${a81_t}")
        add_executable(${a81_t} EXCLUDE_FROM_ALL tools/${a81_dir}/main.cpp)
        if(LINUX)
            target_compile_options(${a81_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a81_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a81_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A83: native GX front-end — indexed XF direct↔FIFO convergence.
    add_executable(scr_a83_native_indexed_xf_path_test EXCLUDE_FROM_ALL
                   tools/a83_native_indexed_xf_path_test/main.cpp)
    if(LINUX)
        target_compile_options(scr_a83_native_indexed_xf_path_test PRIVATE
                               -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a83_native_indexed_xf_path_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a83_native_indexed_xf_path_test PROPERTIES
                          RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                          RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                          RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                          RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A84: indexed XF routing / decode-before-drain ordering.
    foreach(a84_t scr_a84_indexed_xf_direct_fifo_equivalence_test
                  scr_a84_indexed_xf_bank_selection_test
                  scr_a84_indexed_xf_matrix_index_test
                  scr_a84_indexed_xf_payload_layout_test
                  scr_a84_indexed_xf_command_order_test
                  scr_a84_indexed_xf_ring_wraparound_test
                  scr_a84_indexed_xf_fifo_fallback_test
                  scr_a84_draw_matrix_snapshot_isolation_test
                  scr_a84_vertex_matrix_index_selection_test)
        string(REPLACE "scr_" "" a84_dir "${a84_t}")
        add_executable(${a84_t} EXCLUDE_FROM_ALL tools/${a84_dir}/main.cpp)
        if(LINUX)
            target_compile_options(${a84_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a84_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a84_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A85: Tex/Light indexed XF typed front-end (0x30/0x38) + A84 ordering.
    foreach(a85_t scr_a85_indexed_texture_xf_direct_fifo_equivalence_test
                  scr_a85_indexed_light_xf_direct_fifo_equivalence_test
                  scr_a85_indexed_xf_bank_and_destination_test
                  scr_a85_indexed_xf_payload_layout_test
                  scr_a85_mixed_fifo_typed_ordering_test
                  scr_a85_indexed_xf_ring_wraparound_test
                  scr_a85_indexed_xf_fifo_fallback_test
                  scr_a85_display_list_indexed_xf_test
                  scr_a85_draw_texture_matrix_snapshot_test
                  scr_a85_draw_lighting_matrix_snapshot_test)
        string(REPLACE "scr_" "" a85_dir "${a85_t}")
        add_executable(${a85_t} EXCLUDE_FROM_ALL tools/${a85_dir}/main.cpp)
        if(LINUX)
            target_compile_options(${a85_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a85_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a85_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A86: authoritative native transform state for Pos/Nrm draw path.
    foreach(a86_t scr_a86_native_transform_state_test
                  scr_a86_indexed_xf_native_state_equivalence_test
                  scr_a86_immediate_indexed_transform_consistency_test
                  scr_a86_fifo_typed_transform_ordering_test
                  scr_a86_display_list_transform_equivalence_test
                  scr_a86_matrix_bank_index_selection_test
                  scr_a86_draw_transform_snapshot_isolation_test
                  scr_a86_vertex_matrix_index_native_consumption_test
                  scr_a86_transform_state_no_legacy_hotpath_test)
        string(REPLACE "scr_" "" a86_dir "${a86_t}")
        add_executable(${a86_t} EXCLUDE_FROM_ALL tools/${a86_dir}/main.cpp)
        if(LINUX)
            target_compile_options(${a86_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a86_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a86_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A87: native shader/material IR authoritative for Vulkan (no GX-key compile path).
    set(SCR_A87_IR_SRCS runtime/render/native_shader_ir.cpp runtime/gx/shadergen_glsl.cpp)
    set(SCR_A87_SEAL_SRCS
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
    foreach(a87_t scr_a87_native_shader_ir_semantics_test
                  scr_a87_tev_direct_fifo_ir_equivalence_test
                  scr_a87_tev_stage_lowering_test
                  scr_a87_texture_coordinate_ir_test
                  scr_a87_konst_selector_ir_test
                  scr_a87_alpha_compare_ir_test
                  scr_a87_fog_lighting_ir_test
                  scr_a87_native_shader_fingerprint_completeness_test
                  scr_a87_shader_cache_identity_test
                  scr_a87_draw_shader_snapshot_isolation_test
                  scr_a87_vulkan_no_gx_shader_dependency_test)
        string(REPLACE "scr_" "" a87_dir "${a87_t}")
        if(a87_t STREQUAL "scr_a87_vulkan_no_gx_shader_dependency_test")
            set(a87_src tools/${a87_dir}/main.cpp)
        elseif(a87_t STREQUAL "scr_a87_draw_shader_snapshot_isolation_test")
            set(a87_src tools/${a87_dir}/main.cpp ${SCR_A87_SEAL_SRCS})
        else()
            set(a87_src tools/${a87_dir}/main.cpp ${SCR_A87_IR_SRCS})
        endif()
        add_executable(${a87_t} EXCLUDE_FROM_ALL ${a87_src})
        target_include_directories(${a87_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a87_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a87_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a87_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a87_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a87_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A88: native blend/depth pipeline state (no GX factor tables in Vulkan).
    set(SCR_A88_PIPE_SRCS runtime/render/native_pipeline.cpp
                          runtime/render/native_draw.cpp
                          runtime/render/native_vertex_layout.cpp
                          runtime/render/native_shader_ir.cpp
                          runtime/gx/shadergen_glsl.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_resource_lifetime.cpp)
    set(SCR_A88_SEAL_SRCS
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
    foreach(a88_t scr_a88_blend_state_translation_test
                  scr_a88_depth_state_translation_test
                  scr_a88_color_write_mask_translation_test
                  scr_a88_logic_op_translation_test
                  scr_a88_direct_fifo_pipeline_equivalence_test
                  scr_a88_pipeline_fingerprint_completeness_test
                  scr_a88_pipeline_state_canonicalisation_test
                  scr_a88_draw_pipeline_snapshot_isolation_test
                  scr_a88_vulkan_no_gx_blend_depth_dependency_test
                  scr_a88_sticky_pipeline_cache_reuse_test)
        string(REPLACE "scr_" "" a88_dir "${a88_t}")
        if(a88_t STREQUAL "scr_a88_vulkan_no_gx_blend_depth_dependency_test")
            set(a88_src tools/${a88_dir}/main.cpp)
        elseif(a88_t STREQUAL "scr_a88_draw_pipeline_snapshot_isolation_test")
            set(a88_src tools/${a88_dir}/main.cpp ${SCR_A88_SEAL_SRCS})
        else()
            set(a88_src tools/${a88_dir}/main.cpp ${SCR_A88_PIPE_SRCS})
        endif()
        add_executable(${a88_t} EXCLUDE_FROM_ALL ${a88_src})
        target_include_directories(${a88_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a88_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a88_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a88_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a88_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a88_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A89: native cull / raster state (no GfxCullHwMode in Vulkan pipe setup).
    foreach(a89_t scr_a89_cull_mode_translation_test
                  scr_a89_cull_winding_semantics_test
                  scr_a89_direct_fifo_cull_equivalence_test
                  scr_a89_pipeline_fingerprint_cull_test
                  scr_a89_cull_cache_identity_test
                  scr_a89_draw_pipeline_cull_snapshot_isolation_test
                  scr_a89_vulkan_no_gx_cull_dependency_test
                  scr_a89_sticky_pipeline_cull_reuse_test
                  scr_a89_a88_blend_depth_unchanged_test)
        string(REPLACE "scr_" "" a89_dir "${a89_t}")
        if(a89_t STREQUAL "scr_a89_vulkan_no_gx_cull_dependency_test")
            set(a89_src tools/${a89_dir}/main.cpp)
        elseif(a89_t STREQUAL "scr_a89_draw_pipeline_cull_snapshot_isolation_test")
            set(a89_src tools/${a89_dir}/main.cpp ${SCR_A88_SEAL_SRCS})
        elseif(a89_t STREQUAL "scr_a89_cull_winding_semantics_test")
            set(a89_src tools/${a89_dir}/main.cpp ${SCR_A88_PIPE_SRCS})
        else()
            set(a89_src tools/${a89_dir}/main.cpp ${SCR_A88_PIPE_SRCS})
        endif()
        add_executable(${a89_t} EXCLUDE_FROM_ALL ${a89_src})
        target_include_directories(${a89_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a89_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a89_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a89_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a89_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a89_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A90: direct MaterialSnapshot → NativeShader::Program (no GX key round-trip on seal).
    foreach(a90_t scr_a90_material_snapshot_lowering_test
                  scr_a90_tev_snapshot_oracle_equivalence_test
                  scr_a90_texgen_ksel_alpha_fog_light_test
                  scr_a90_snapshot_fingerprint_identity_test
                  scr_a90_direct_fifo_snapshot_equivalence_test
                  scr_a90_draw_material_snapshot_isolation_test
                  scr_a90_seal_no_fromgxkeys_test
                  scr_a90_vulkan_no_gx_shader_keys_test
                  scr_a90_diagnostic_fallback_isolated_test)
        string(REPLACE "scr_" "" a90_dir "${a90_t}")
        if(a90_t STREQUAL "scr_a90_seal_no_fromgxkeys_test" OR a90_t STREQUAL "scr_a90_vulkan_no_gx_shader_keys_test")
            set(a90_src tools/${a90_dir}/main.cpp)
        elseif(a90_t STREQUAL "scr_a90_draw_material_snapshot_isolation_test")
            set(a90_src tools/${a90_dir}/main.cpp ${SCR_A87_SEAL_SRCS})
        else()
            set(a90_src tools/${a90_dir}/main.cpp ${SCR_A87_IR_SRCS})
        endif()
        add_executable(${a90_t} EXCLUDE_FROM_ALL ${a90_src})
        target_include_directories(${a90_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a90_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a90_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a90_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a90_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a90_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A91: typed pipeline StateSnapshot at Flush (SealPipeline no GX BP/GfxCull decode).
    foreach(a91_t scr_a91_pipeline_snapshot_capture_test
                  scr_a91_blend_depth_cull_snapshot_test
                  scr_a91_direct_fifo_pipeline_snapshot_equivalence_test
                  scr_a91_pipeline_fingerprint_from_snapshot_test
                  scr_a91_draw_pipeline_snapshot_isolation_test
                  scr_a91_seal_no_gx_pipeline_decode_test
                  scr_a91_vulkan_no_gx_pipeline_decode_test
                  scr_a91_sticky_pipeline_snapshot_reuse_test
                  scr_a91_a90_material_unchanged_test)
        string(REPLACE "scr_" "" a91_dir "${a91_t}")
        if(a91_t STREQUAL "scr_a91_seal_no_gx_pipeline_decode_test" OR
           a91_t STREQUAL "scr_a91_vulkan_no_gx_pipeline_decode_test")
            set(a91_src tools/${a91_dir}/main.cpp)
        elseif(a91_t STREQUAL "scr_a91_a90_material_unchanged_test")
            set(a91_src tools/${a91_dir}/main.cpp ${SCR_A87_IR_SRCS})
        elseif(a91_t STREQUAL "scr_a91_pipeline_fingerprint_from_snapshot_test" OR
               a91_t STREQUAL "scr_a91_draw_pipeline_snapshot_isolation_test" OR
               a91_t STREQUAL "scr_a91_sticky_pipeline_snapshot_reuse_test")
            set(a91_src tools/${a91_dir}/main.cpp ${SCR_A88_SEAL_SRCS})
        else()
            set(a91_src tools/${a91_dir}/main.cpp ${SCR_A88_PIPE_SRCS})
        endif()
        add_executable(${a91_t} EXCLUDE_FROM_ALL ${a91_src})
        target_include_directories(${a91_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a91_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a91_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a91_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a91_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a91_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A92: native vertex InputSnapshot (CP/VAT/array/default-mtx) for decode.
    set(SCR_A92_VERT_SRCS runtime/gx/vertex_loader.cpp runtime/render/native_vertex_layout.cpp
                          runtime/render/native_transform.cpp)
    set(SCR_A92_GEOM_SRCS ${SCR_A92_VERT_SRCS}
                          runtime/gx/native_render.cpp
                          runtime/render/native_resource_layout.cpp
                          runtime/render/native_resource_lifetime.cpp
                          runtime/render/native_frame.cpp
                          runtime/render/native_render_target.cpp
                          runtime/render/native_shader_parameters.cpp
                          runtime/gx/texture_decode.cpp
                          runtime/render/native_texture.cpp
                          runtime/render/native_shader_ir.cpp
                          runtime/render/native_draw.cpp
                          runtime/render/native_pipeline.cpp
                          runtime/gx/shadergen_glsl.cpp)
    foreach(a92_t scr_a92_input_snapshot_capture_test
                  scr_a92_direct_fifo_snapshot_equivalence_test
                  scr_a92_direct_indexed_array_fetch_test
                  scr_a92_snapshot_isolation_test
                  scr_a92_layout_from_snapshot_test
                  scr_a92_decode_no_live_gx_test
                  scr_a92_packed_no_hostvertex_test
                  scr_a92_geom_lifetime_fence_test
                  scr_a92_vulkan_no_gx_vertex_state_test
                  scr_a92_decode_no_gx_source_test)
        string(REPLACE "scr_" "" a92_dir "${a92_t}")
        if(a92_t STREQUAL "scr_a92_vulkan_no_gx_vertex_state_test" OR
           a92_t STREQUAL "scr_a92_decode_no_gx_source_test")
            set(a92_src tools/${a92_dir}/main.cpp)
        elseif(a92_t STREQUAL "scr_a92_geom_lifetime_fence_test")
            set(a92_src tools/${a92_dir}/main.cpp ${SCR_A92_GEOM_SRCS})
        elseif(a92_t STREQUAL "scr_a92_layout_from_snapshot_test")
            set(a92_src tools/${a92_dir}/main.cpp runtime/render/native_vertex_layout.cpp)
        else()
            set(a92_src tools/${a92_dir}/main.cpp ${SCR_A92_VERT_SRCS})
        endif()
        add_executable(${a92_t} EXCLUDE_FROM_ALL ${a92_src})
        target_include_directories(${a92_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a92_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a92_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a92_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a92_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a92_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A99: GPU/FIFO liveness — typed-ready drain, SyncGPU typed wait, wake protocol.
    foreach(a99_t scr_a99_typed_ready_empty_ring_drain_test
                  scr_a99_syncgpu_waits_typed_test
                  scr_a99_wake_before_sleep_flag_test
                  scr_a99_reserve_slot_no_gpu_lock_test
                  scr_a99_idle_sleep_legitimate_test
                  scr_a99_pe_gather_a98_regression_test)
        string(REPLACE "scr_" "" a99_dir "${a99_t}")
        add_executable(${a99_t} EXCLUDE_FROM_ALL tools/${a99_dir}/main.cpp)
        target_include_directories(${a99_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a99_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a99_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a99_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a99_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a99_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A103: NativeBP unchanged-write fast paths / BP role classification.
    foreach(a103_t scr_a103_semantic_fastpath_test
                   scr_a103_masked_write_fastpath_test
                   scr_a103_bp_role_classification_test)
        string(REPLACE "scr_" "" a103_dir "${a103_t}")
        if(a103_t STREQUAL "scr_a103_semantic_fastpath_test" OR
           a103_t STREQUAL "scr_a103_masked_write_fastpath_test" OR
           a103_t STREQUAL "scr_a103_bp_role_classification_test")
            add_executable(${a103_t} EXCLUDE_FROM_ALL tools/${a103_dir}/main.cpp
                           runtime/render/native_bp.cpp ${SCR_A88_PIPE_SRCS})
            target_include_directories(${a103_t} PRIVATE runtime)
        else()
            add_executable(${a103_t} EXCLUDE_FROM_ALL tools/${a103_dir}/main.cpp)
        endif()
        if(LINUX)
            target_compile_options(${a103_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a103_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a103_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a103_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a103_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A102: A5f remains opt-in; MaterialSnapshot gen-reuse default-on (SCR_A102_MAT_REUSE).
    foreach(a102_t scr_a102_a5f_defaults_on_test
                   scr_a102_material_snapshot_gen_reuse_test
                   scr_a102_deferred_immediate_regs_test)
        string(REPLACE "scr_" "" a102_dir "${a102_t}")
        if(a102_t STREQUAL "scr_a102_material_snapshot_gen_reuse_test")
            add_executable(${a102_t} EXCLUDE_FROM_ALL tools/${a102_dir}/main.cpp
                           runtime/render/native_bp.cpp runtime/render/native_transform.cpp
                           ${SCR_A88_PIPE_SRCS})
            target_include_directories(${a102_t} PRIVATE runtime)
        else()
            add_executable(${a102_t} EXCLUDE_FROM_ALL tools/${a102_dir}/main.cpp)
        endif()
        if(LINUX)
            target_compile_options(${a102_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a102_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a102_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a102_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a102_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A101: default-on A5a–A5e GX SDK→typed transport (CPU submission).
    foreach(a101_t scr_a101_a5ae_defaults_on_test
                   scr_a101_typed_fifo_avoid_equivalence_test
                   scr_a101_direct_bp_side_effect_policy_test)
        string(REPLACE "scr_" "" a101_dir "${a101_t}")
        add_executable(${a101_t} EXCLUDE_FROM_ALL tools/${a101_dir}/main.cpp)
        if(LINUX)
            target_compile_options(${a101_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a101_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a101_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a101_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a101_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A100: guest VI/XFB frame-progress — host-backed VI wait + stage counters.
    foreach(a100_t scr_a100_vi_wait_host_backed_test
                   scr_a100_frame_progress_counters_test
                   scr_a100_case_classify_test)
        string(REPLACE "scr_" "" a100_dir "${a100_t}")
        if(a100_t STREQUAL "scr_a100_vi_wait_host_backed_test")
            set(a100_src tools/${a100_dir}/main.cpp)
        else()
            set(a100_src tools/${a100_dir}/main.cpp runtime/debug/a100_frame_progress.cpp)
        endif()
        add_executable(${a100_t} EXCLUDE_FROM_ALL ${a100_src})
        target_include_directories(${a100_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a100_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a100_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a100_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a100_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a100_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A98: BP Flush-before-commit liveness + watchdog progress counters.
    set(SCR_A98_BP_SRCS runtime/render/native_bp.cpp ${SCR_A88_PIPE_SRCS})
    foreach(a98_t scr_a98_bp_flush_before_commit_test
                  scr_a98_gen_mode_cull_pending_draw_order_test
                  scr_a98_prepare_commit_mirror_test
                  scr_a98_watchdog_progress_counters_test
                  scr_a98_a97_bp_ownership_regression_test
                  scr_a98_pe_read_publishes_gather_test)
        string(REPLACE "scr_" "" a98_dir "${a98_t}")
        if(a98_t STREQUAL "scr_a98_watchdog_progress_counters_test" OR
           a98_t STREQUAL "scr_a98_pe_read_publishes_gather_test")
            set(a98_src tools/${a98_dir}/main.cpp)
        else()
            set(a98_src tools/${a98_dir}/main.cpp ${SCR_A98_BP_SRCS})
        endif()
        add_executable(${a98_t} EXCLUDE_FROM_ALL ${a98_src})
        target_include_directories(${a98_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a98_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a98_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a98_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a98_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a98_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A97: NativeBP owns BP regs + material/pipeline semantic state.
    set(SCR_A97_BP_SRCS runtime/render/native_bp.cpp ${SCR_A88_PIPE_SRCS})
    set(SCR_A97_BP_XF_SRCS ${SCR_A97_BP_SRCS} runtime/render/native_transform.cpp)
    foreach(a97_t scr_a97_native_bp_register_ownership_test
                  scr_a97_bp_mask_partial_write_test
                  scr_a97_fifo_dl_bp_equivalence_test
                  scr_a97_direct_sdk_fifo_bp_equivalence_test
                  scr_a97_consecutive_tev_updates_test
                  scr_a97_ksel_swap_updates_test
                  scr_a97_alpha_compare_indirect_state_test
                  scr_a97_fog_pixel_format_semantics_test
                  scr_a97_blend_depth_logicop_state_test
                  scr_a97_gen_mode_fields_test
                  scr_a97_multi_register_semantic_consistency_test
                  scr_a97_material_snapshot_a90_equivalence_test
                  scr_a97_pipeline_snapshot_a91_equivalence_test
                  scr_a97_snapshot_isolation_across_draws_test
                  scr_a97_bp_xf_ordering_test
                  scr_a97_no_live_gx_bp_material_pipeline_capture_test
                  scr_a97_compatibility_mirror_sync_test
                  scr_a97_shader_pipeline_fingerprint_completeness_test
                  scr_a97_vulkan_no_gx_bp_dependency_test)
        string(REPLACE "scr_" "" a97_dir "${a97_t}")
        if(a97_t STREQUAL "scr_a97_no_live_gx_bp_material_pipeline_capture_test" OR
           a97_t STREQUAL "scr_a97_vulkan_no_gx_bp_dependency_test")
            set(a97_src tools/${a97_dir}/main.cpp)
        elseif(a97_t STREQUAL "scr_a97_bp_xf_ordering_test")
            set(a97_src tools/${a97_dir}/main.cpp ${SCR_A97_BP_XF_SRCS})
        elseif(a97_t STREQUAL "scr_a97_shader_pipeline_fingerprint_completeness_test")
            set(a97_src tools/${a97_dir}/main.cpp ${SCR_A97_BP_SRCS})
        else()
            set(a97_src tools/${a97_dir}/main.cpp ${SCR_A97_BP_SRCS})
        endif()
        add_executable(${a97_t} EXCLUDE_FROM_ALL ${a97_src})
        target_include_directories(${a97_t} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a97_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a97_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a97_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a97_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a97_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A94: NativeTransform owns XF register file (0x1000–0x10FF).
    foreach(a94_t scr_a94_native_xf_register_write_read_test
                  scr_a94_xf_register_range_validation_test
                  scr_a94_xf_register_masks_specials_test
                  scr_a94_fifo_dl_xf_register_equivalence_test
                  scr_a94_direct_sdk_xf_register_equivalence_test
                  scr_a94_register_write_draw_visibility_test
                  scr_a94_interleaved_fifo_indexed_xf_test
                  scr_a94_later_register_no_sealed_leak_test
                  scr_a94_reset_initial_state_test
                  scr_a94_compatibility_mirror_consistency_test
                  scr_a94_consumers_use_native_regs_test
                  scr_a94_no_live_gx_xfregs_hotpath_test
                  scr_a94_regs_distinct_from_xfmem_test
                  scr_a94_a86_writewords_intact_test
                  scr_a94_a93_indexed_xf_regs_coherent_test
                  scr_a94_projection_viewport_lighting_semantics_test
                  scr_a94_vulkan_no_gx_xfregs_dependency_test)
        string(REPLACE "scr_" "" a94_dir "${a94_t}")
        add_executable(${a94_t} EXCLUDE_FROM_ALL tools/${a94_dir}/main.cpp)
        if(LINUX)
            target_compile_options(${a94_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a94_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a94_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a94_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a94_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A93: native indexed-XF execution for texture-matrix / light-object (no compat decode).
    foreach(a93_t scr_a93_indexed_texture_xf_native_execution_test
                  scr_a93_indexed_light_xf_native_execution_test
                  scr_a93_cp_array_base_stride_resolve_test
                  scr_a93_index_effective_address_test
                  scr_a93_guest_memory_endian_bounds_test
                  scr_a93_xf_destination_words_test
                  scr_a93_direct_fifo_equivalence_test
                  scr_a93_interleaved_cp_base_before_typed_test
                  scr_a93_interleaved_stride_before_typed_test
                  scr_a93_later_fifo_no_leak_test
                  scr_a93_overlapping_xf_order_test
                  scr_a93_guest_memory_mutation_timing_test
                  scr_a93_writewords_authoritative_test
                  scr_a93_gx_xfmem_mirror_only_test
                  scr_a93_no_compat_decoder_normal_path_test
                  scr_a93_unsupported_invalid_diagnostics_test
                  scr_a93_a84_mixed_order_regression_test
                  scr_a93_a85_typed_indexed_regression_test
                  scr_a93_a86_transform_ownership_test
                  scr_a93_vulkan_no_live_gx_dependency_test)
        string(REPLACE "scr_" "" a93_dir "${a93_t}")
        add_executable(${a93_t} EXCLUDE_FROM_ALL tools/${a93_dir}/main.cpp)
        if(LINUX)
            target_compile_options(${a93_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a93_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a93_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a93_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a93_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A7w: window handoff + swapchain / present correctness (mostly no GPU; SDL where noted).
    foreach(a7w_t scr_a7w_swapchain_extent_test scr_a7w_fullscreen_resize_test
                  scr_a7w_single_game_window_test scr_a7w_launcher_game_handoff_test
                  scr_a7w_render_target_attachment_test scr_a7w_vulkan_frame_presentation_test)
        string(REPLACE "scr_" "" a7w_dir "${a7w_t}")
        set(a7w_libs "")
        if(a7w_t STREQUAL "scr_a7w_single_game_window_test" OR a7w_t STREQUAL "scr_a7w_launcher_game_handoff_test")
            set(a7w_src tools/${a7w_dir}/main.cpp)
            set(a7w_libs SDL3::SDL3)
        elseif(a7w_t STREQUAL "scr_a7w_render_target_attachment_test" OR a7w_t STREQUAL "scr_a7w_vulkan_frame_presentation_test")
            set(a7w_src tools/${a7w_dir}/main.cpp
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
        else()
            set(a7w_src tools/${a7w_dir}/main.cpp)
        endif()
        add_executable(${a7w_t} EXCLUDE_FROM_ALL ${a7w_src})
        target_include_directories(${a7w_t} PRIVATE runtime)
        if(a7w_libs)
            target_link_libraries(${a7w_t} PRIVATE ${a7w_libs})
        endif()
        if(LINUX)
            target_compile_options(${a7w_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a7w_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a7w_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a7w_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MSVC_FRONTEND)
            target_compile_options(${a7w_t} PRIVATE /EHsc /utf-8)
        endif()
        set_target_properties(${a7w_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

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

    add_executable(scr_config_test EXCLUDE_FROM_ALL tools/config_test/main.cpp runtime/config.cpp)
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

    # A105: Tropical Resort cyan wash — IND_IMASK skip identity + TX_INVAL FIFO contract.
    foreach(a105_t scr_a105_imask_flush_skip_test
                   scr_a105_tx_inval_fifo_test)
        string(REPLACE "scr_" "" a105_dir "${a105_t}")
        add_executable(${a105_t} EXCLUDE_FROM_ALL tools/${a105_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a105_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a105_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a105_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A114: Material slot params-only Apply + match order / isolation / defaults.
    set(SCR_A114_SEAL_SRCS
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
    foreach(a114_linked scr_a114_mat_slot_fast_test
                        scr_a114_draw_state_isolation_test)
        string(REPLACE "scr_" "" a114_dir "${a114_linked}")
        add_executable(${a114_linked} EXCLUDE_FROM_ALL tools/${a114_dir}/main.cpp ${SCR_A114_SEAL_SRCS})
        target_include_directories(${a114_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a114_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a114_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a114_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a114_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a114_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a114_t scr_a114_defaults_on_test)
        string(REPLACE "scr_" "" a114_dir "${a114_t}")
        add_executable(${a114_t} EXCLUDE_FROM_ALL tools/${a114_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a114_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a114_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a114_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A116: sticky BuildPacketRetains (patch geom/XF when stable identity matches).
    set(SCR_A116_SEAL_SRCS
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
    foreach(a116_linked scr_a116_retain_reuse_test
                        scr_a116_draw_state_isolation_test)
        string(REPLACE "scr_" "" a116_dir "${a116_linked}")
        add_executable(${a116_linked} EXCLUDE_FROM_ALL tools/${a116_dir}/main.cpp ${SCR_A116_SEAL_SRCS})
        target_include_directories(${a116_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a116_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a116_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a116_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a116_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a116_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a116_t scr_a116_defaults_on_test)
        string(REPLACE "scr_" "" a116_dir "${a116_t}")
        add_executable(${a116_t} EXCLUDE_FROM_ALL tools/${a116_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a116_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a116_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a116_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A117: LastDrawPacket payload copy skip + sticky retain in-place patch.
    set(SCR_A117_SEAL_SRCS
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
    foreach(a117_linked scr_a117_packet_copy_opt_test
                        scr_a117_draw_state_isolation_test)
        string(REPLACE "scr_" "" a117_dir "${a117_linked}")
        add_executable(${a117_linked} EXCLUDE_FROM_ALL tools/${a117_dir}/main.cpp ${SCR_A117_SEAL_SRCS})
        target_include_directories(${a117_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a117_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a117_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a117_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a117_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a117_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a117_t scr_a117_defaults_on_test)
        string(REPLACE "scr_" "" a117_dir "${a117_t}")
        add_executable(${a117_t} EXCLUDE_FROM_ALL tools/${a117_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a117_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a117_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a117_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A118: SealMaterial miss-path bulk FromLegacyConstants + last-slot match.
    set(SCR_A118_SEAL_SRCS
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
    foreach(a118_linked scr_a118_mat_seal_opt_test
                        scr_a118_draw_state_isolation_test)
        string(REPLACE "scr_" "" a118_dir "${a118_linked}")
        add_executable(${a118_linked} EXCLUDE_FROM_ALL tools/${a118_dir}/main.cpp ${SCR_A118_SEAL_SRCS})
        target_include_directories(${a118_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a118_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a118_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a118_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a118_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a118_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a118_t scr_a118_defaults_on_test)
        string(REPLACE "scr_" "" a118_dir "${a118_t}")
        add_executable(${a118_t} EXCLUDE_FROM_ALL tools/${a118_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a118_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a118_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a118_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A119: Vulkan DrawPacket IR hash reuse (interned Program* sticky FNV skip).
    set(SCR_A119_IR_SRCS
        runtime/render/native_shader_ir.cpp
        runtime/gx/shadergen_glsl.cpp)
    foreach(a119_linked scr_a119_ir_hash_reuse_test
                        scr_a119_draw_state_isolation_test)
        string(REPLACE "scr_" "" a119_dir "${a119_linked}")
        add_executable(${a119_linked} EXCLUDE_FROM_ALL tools/${a119_dir}/main.cpp ${SCR_A119_IR_SRCS})
        target_include_directories(${a119_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a119_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a119_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a119_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a119_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a119_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a119_t scr_a119_defaults_on_test)
        string(REPLACE "scr_" "" a119_dir "${a119_t}")
        add_executable(${a119_t} EXCLUDE_FROM_ALL tools/${a119_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a119_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a119_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a119_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A120: descriptor dynUbo bulk serialize + sticky params/bindings skip.
    set(SCR_A120_PARAM_SRCS
        runtime/render/native_shader_parameters.cpp)
    set(SCR_A120_STICKY_SRCS
        runtime/render/native_shader_parameters.cpp
        runtime/render/native_resource_layout.cpp)
    foreach(a120_linked scr_a120_desc_ubo_bulk_test
                        scr_a120_draw_state_isolation_test)
        string(REPLACE "scr_" "" a120_dir "${a120_linked}")
        add_executable(${a120_linked} EXCLUDE_FROM_ALL tools/${a120_dir}/main.cpp ${SCR_A120_PARAM_SRCS})
        target_include_directories(${a120_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a120_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a120_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a120_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a120_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a120_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a120_sticky scr_a120_sticky_bookkeeping_test)
        string(REPLACE "scr_" "" a120_dir "${a120_sticky}")
        add_executable(${a120_sticky} EXCLUDE_FROM_ALL tools/${a120_dir}/main.cpp ${SCR_A120_STICKY_SRCS})
        target_include_directories(${a120_sticky} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a120_sticky} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a120_sticky} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a120_sticky} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a120_sticky} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a120_sticky} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a120_t scr_a120_defaults_on_test)
        string(REPLACE "scr_" "" a120_dir "${a120_t}")
        add_executable(${a120_t} EXCLUDE_FROM_ALL tools/${a120_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a120_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a120_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a120_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A121: CB-local sticky texture view/sampler reuse.
    foreach(a121_t scr_a121_sticky_tex_test
                   scr_a121_draw_state_isolation_test
                   scr_a121_defaults_on_test)
        string(REPLACE "scr_" "" a121_dir "${a121_t}")
        add_executable(${a121_t} EXCLUDE_FROM_ALL tools/${a121_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a121_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a121_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a121_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A122: BP empty Flush skip (ApplyBpWord; Commit/OnBP immediate).
    foreach(a122_t scr_a122_bp_empty_flush_skip_test
                   scr_a122_bp_flush_ordering_test
                   scr_a122_defaults_on_test)
        string(REPLACE "scr_" "" a122_dir "${a122_t}")
        add_executable(${a122_t} EXCLUDE_FROM_ALL tools/${a122_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a122_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a122_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a122_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A123: larger XF SSBO ring (reduce outdoor flushXf fence waits).
    foreach(a123_t scr_a123_xf_ring_test
                   scr_a123_defaults_on_test)
        string(REPLACE "scr_" "" a123_dir "${a123_t}")
        add_executable(${a123_t} EXCLUDE_FROM_ALL tools/${a123_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a123_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a123_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a123_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A124: safe present chain default-on (record overlap + draw-fence join).
    foreach(a124_t scr_a124_present_chain_test
                   scr_a124_defaults_on_test)
        string(REPLACE "scr_" "" a124_dir "${a124_t}")
        add_executable(${a124_t} EXCLUDE_FROM_ALL tools/${a124_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a124_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a124_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a124_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A125: XF STORAGE_BUFFER_DYNAMIC + DescCacheKey without xfOff.
    foreach(a125_t scr_a125_xf_dynamic_ssbo_test
                   scr_a125_defaults_on_test)
        string(REPLACE "scr_" "" a125_dir "${a125_t}")
        add_executable(${a125_t} EXCLUDE_FROM_ALL tools/${a125_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a125_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a125_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a125_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A128: descriptor full sticky via sealed paramGeneration.
    foreach(a128_t scr_a128_param_gen_sticky_test
                   scr_a128_defaults_on_test)
        string(REPLACE "scr_" "" a128_dir "${a128_t}")
        add_executable(${a128_t} EXCLUDE_FROM_ALL tools/${a128_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a128_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a128_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a128_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A130: XF shadow dirty-range patch on upload.
    foreach(a130_t scr_a130_xf_dirty_patch_test
                   scr_a130_defaults_on_test)
        string(REPLACE "scr_" "" a130_dir "${a130_t}")
        add_executable(${a130_t} EXCLUDE_FROM_ALL tools/${a130_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a130_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a130_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a130_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A131: libc memcpy for VB/IB geom uploads.
    foreach(a131_t scr_a131_geom_memcpy_test
                   scr_a131_defaults_on_test)
        string(REPLACE "scr_" "" a131_dir "${a131_t}")
        add_executable(${a131_t} EXCLUDE_FROM_ALL tools/${a131_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a131_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a131_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a131_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A132: VB/IB base bind + DrawIndexed offsets.
    foreach(a132_t scr_a132_geom_base_bind_test
                   scr_a132_defaults_on_test)
        string(REPLACE "scr_" "" a132_dir "${a132_t}")
        add_executable(${a132_t} EXCLUDE_FROM_ALL tools/${a132_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a132_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a132_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a132_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A133: skip no-op Render_OnBP.
    foreach(a133_t scr_a133_bp_onbp_skip_test
                   scr_a133_defaults_on_test)
        string(REPLACE "scr_" "" a133_dir "${a133_t}")
        add_executable(${a133_t} EXCLUDE_FROM_ALL tools/${a133_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a133_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a133_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a133_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A134: identical TEV color/konst BP nop.
    foreach(a134_t scr_a134_tev_ident_skip_test
                   scr_a134_defaults_on_test)
        string(REPLACE "scr_" "" a134_dir "${a134_t}")
        add_executable(${a134_t} EXCLUDE_FROM_ALL tools/${a134_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a134_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a134_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a134_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A135: Present WaitLastSubmit defer.
    foreach(a135_t scr_a135_present_wait_defer_test
                   scr_a135_defaults_on_test)
        string(REPLACE "scr_" "" a135_dir "${a135_t}")
        add_executable(${a135_t} EXCLUDE_FROM_ALL tools/${a135_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a135_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a135_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a135_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A136: early non-blocking mid-frame draw submit.
    foreach(a136_t scr_a136_early_draw_submit_test
                   scr_a136_defaults_on_test)
        string(REPLACE "scr_" "" a136_dir "${a136_t}")
        add_executable(${a136_t} EXCLUDE_FROM_ALL tools/${a136_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a136_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a136_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a136_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A137: TEV 0xE0–0xE7 OnBP fast path (color skip / konst inline).
    foreach(a137_t scr_a137_tev_onbp_fast_test
                   scr_a137_defaults_on_test)
        string(REPLACE "scr_" "" a137_dir "${a137_t}")
        add_executable(${a137_t} EXCLUDE_FROM_ALL tools/${a137_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a137_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a137_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a137_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A138: PresentXfb / EFB-present critical-path opt.
    foreach(a138_t scr_a138_efb_present_opt_test
                   scr_a138_defaults_on_test)
        string(REPLACE "scr_" "" a138_dir "${a138_t}")
        add_executable(${a138_t} EXCLUDE_FROM_ALL tools/${a138_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a138_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a138_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a138_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A139: nested-draw / early-submit chunk (A124 fence overlap).
    foreach(a139_t scr_a139_nested_draw_opt_test
                   scr_a139_defaults_on_test)
        string(REPLACE "scr_" "" a139_dir "${a139_t}")
        add_executable(${a139_t} EXCLUDE_FROM_ALL tools/${a139_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a139_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a139_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a139_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A152: render VIWait burst policy (no GPU).
    foreach(a152_t scr_a152_render_vi_burst_test)
        string(REPLACE "scr_" "" a152_dir "${a152_t}")
        add_executable(${a152_t} EXCLUDE_FROM_ALL tools/${a152_dir}/main.cpp)
        target_include_directories(${a152_t} PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
        if(LINUX)
            target_compile_options(${a152_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a152_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a152_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a152_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A153: GX worker self-suspend skip policy (no GPU).
    foreach(a153_t scr_a153_gx_suspend_skip_test)
        string(REPLACE "scr_" "" a153_dir "${a153_t}")
        add_executable(${a153_t} EXCLUDE_FROM_ALL tools/${a153_dir}/main.cpp)
        target_include_directories(${a153_t} PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
        if(LINUX)
            target_compile_options(${a153_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a153_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a153_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a153_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A154: Thread-B render phase VIWait burst (no GPU).
    foreach(a154_t scr_a154_render_phase_burst_test)
        string(REPLACE "scr_" "" a154_dir "${a154_t}")
        add_executable(${a154_t} EXCLUDE_FROM_ALL tools/${a154_dir}/main.cpp)
        target_include_directories(${a154_t} PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
        if(LINUX)
            target_compile_options(${a154_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a154_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a154_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a154_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A148: thread priority queue update (no GPU).
    foreach(a148_t scr_a148_thread_priority_test)
        string(REPLACE "scr_" "" a148_dir "${a148_t}")
        add_executable(${a148_t} EXCLUDE_FROM_ALL tools/${a148_dir}/main.cpp)
        target_include_directories(${a148_t} PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
        if(LINUX)
            target_compile_options(${a148_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a148_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a148_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a148_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A147: first device-loss latch (no GPU).
    add_executable(scr_a147_device_lost_latch_test EXCLUDE_FROM_ALL
                   tools/a147_device_lost_latch_test/main.cpp)
    target_include_directories(scr_a147_device_lost_latch_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a147_device_lost_latch_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a147_device_lost_latch_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a147_device_lost_latch_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a147_device_lost_latch_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a147_device_lost_latch_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A146: executed frame commands release their slot (no GPU).
    add_executable(scr_a146_native_frame_capacity_test EXCLUDE_FROM_ALL
                   tools/a146_native_frame_capacity_test/main.cpp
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
    target_include_directories(scr_a146_native_frame_capacity_test PRIVATE runtime)
    if(LINUX)
        target_compile_options(scr_a146_native_frame_capacity_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a146_native_frame_capacity_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_compile_options(scr_a146_native_frame_capacity_test PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
        target_link_options(scr_a146_native_frame_capacity_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MSVC_FRONTEND)
        target_compile_options(scr_a146_native_frame_capacity_test PRIVATE /EHsc /utf-8)
    endif()
    set_target_properties(scr_a146_native_frame_capacity_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A145: native SelectThread bookkeeping (same yield and context switch).
    foreach(a145_t scr_a145_select_thread_test)
        string(REPLACE "scr_" "" a145_dir "${a145_t}")
        add_executable(${a145_t} EXCLUDE_FROM_ALL tools/${a145_dir}/main.cpp)
        target_include_directories(${a145_t} PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
        if(LINUX)
            target_compile_options(${a145_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a145_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a145_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a145_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A144: host OSWakeupThread queue walk.
    foreach(a144_t scr_a144_guest_sched_test)
        string(REPLACE "scr_" "" a144_dir "${a144_t}")
        add_executable(${a144_t} EXCLUDE_FROM_ALL tools/${a144_dir}/main.cpp)
        target_include_directories(${a144_t} PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
        if(LINUX)
            target_compile_options(${a144_t} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a144_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a144_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a144_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A143: inline mtmsr (OSDisable/OSRestore critical sections).
    foreach(a143_t scr_a143_mtmsr_inline_test)
        string(REPLACE "scr_" "" a143_dir "${a143_t}")
        add_executable(${a143_t} EXCLUDE_FROM_ALL tools/${a143_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a143_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a143_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a143_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A142: guest-thread vs FIFO MMIO split (diagnostic; default off).
    foreach(a142_t scr_a142_guest_fifo_split_test)
        string(REPLACE "scr_" "" a142_dir "${a142_t}")
        add_executable(${a142_t} EXCLUDE_FROM_ALL tools/${a142_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a142_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a142_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a142_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A141: FIFO wake coalesce + watermark-sized decode.
    foreach(a141_t scr_a141_fifo_wake_coalesce_test)
        string(REPLACE "scr_" "" a141_dir "${a141_t}")
        add_executable(${a141_t} EXCLUDE_FROM_ALL tools/${a141_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a141_t} PRIVATE -static-libstdc++ -static-libgcc)
            target_link_libraries(${a141_t} PRIVATE pthread)
        endif()
        if(MINGW)
            target_link_options(${a141_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a141_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A179: identical indexed XF / BP fast path.
    foreach(a179_t scr_a179_ident_fast_test
                   scr_a179_defaults_on_test)
        string(REPLACE "scr_" "" a179_dir "${a179_t}")
        add_executable(${a179_t} EXCLUDE_FROM_ALL tools/${a179_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a179_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a179_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a179_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A181: DX11-parity immediate Vulkan Flush.
    foreach(a181_t scr_a181_immediate_flush_test
                   scr_a181_defaults_on_test)
        string(REPLACE "scr_" "" a181_dir "${a181_t}")
        add_executable(${a181_t} EXCLUDE_FROM_ALL tools/${a181_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a181_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a181_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a181_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A182: DX11 budget ledger smoke.
    add_executable(scr_a182_defaults_on_test EXCLUDE_FROM_ALL tools/a182_defaults_on_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a182_defaults_on_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_link_options(scr_a182_defaults_on_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a182_defaults_on_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                               RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                               RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                               RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A184: DL layout pointer sticky.
    add_executable(scr_a184_dl_layout_ptr_test EXCLUDE_FROM_ALL tools/a184_dl_layout_ptr_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a184_dl_layout_ptr_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_link_options(scr_a184_dl_layout_ptr_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a184_dl_layout_ptr_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                 RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                                 RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                 RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A187: GX-immediate Vulkan.
    add_executable(scr_a187_gx_immediate_test EXCLUDE_FROM_ALL tools/a187_gx_immediate_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a187_gx_immediate_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_link_options(scr_a187_gx_immediate_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a187_gx_immediate_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                                RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                                RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                                RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A190: DX11 A4A mandatory Flush path.
    add_executable(scr_a190_dx11_a4a_test EXCLUDE_FROM_ALL tools/a190_dx11_a4a_test/main.cpp)
    if(LINUX)
        target_link_options(scr_a190_dx11_a4a_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    if(MINGW)
        target_link_options(scr_a190_dx11_a4a_test PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    set_target_properties(scr_a190_dx11_a4a_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                             RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})

    # A177: display-list structured replay.
    foreach(a177_t scr_a177_dl_replay_test
                   scr_a177_defaults_on_test)
        string(REPLACE "scr_" "" a177_dir "${a177_t}")
        add_executable(${a177_t} EXCLUDE_FROM_ALL tools/${a177_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a177_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a177_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a177_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A173: BP burst Apply + SyncGPU drained coalesce.
    foreach(a173_t scr_a173_bp_burst_apply_test
                   scr_a173_defaults_on_test)
        string(REPLACE "scr_" "" a173_dir "${a173_t}")
        add_executable(${a173_t} EXCLUDE_FROM_ALL tools/${a173_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a173_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a173_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a173_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A172: GX-thread BP shadow valid bit without hot-path mutex.
    foreach(a172_t scr_a172_bp_shadow_unlock_test
                   scr_a172_defaults_on_test)
        string(REPLACE "scr_" "" a172_dir "${a172_t}")
        add_executable(${a172_t} EXCLUDE_FROM_ALL tools/${a172_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a172_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a172_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a172_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A171: specialised packed decode covers TEX0–TEX7 (A161 path).
    foreach(a171_t scr_a171_multi_uv_fast_decode_test
                   scr_a171_defaults_on_test)
        string(REPLACE "scr_" "" a171_dir "${a171_t}")
        add_executable(${a171_t} EXCLUDE_FROM_ALL tools/${a171_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a171_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a171_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a171_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A170: default-on consecutive BP bulk dispatch (A104 path).
    foreach(a170_t scr_a170_bp_dispatch_default_test
                   scr_a170_defaults_on_test)
        string(REPLACE "scr_" "" a170_dir "${a170_t}")
        add_executable(${a170_t} EXCLUDE_FROM_ALL tools/${a170_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a170_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a170_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a170_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A169: full-path Seal→Assemble→VkGx_DrawPacket (skip FrameCommand Record).
    foreach(a169_t scr_a169_direct_draw_packet_test
                   scr_a169_defaults_on_test)
        string(REPLACE "scr_" "" a169_dir "${a169_t}")
        add_executable(${a169_t} EXCLUDE_FROM_ALL tools/${a169_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a169_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a169_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a169_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A167: thin Flush without sticky prep; mat/pipe/tex gens gate sealed reuse.
    foreach(a167_t scr_a167_thin_id_gate_test
                   scr_a167_defaults_on_test)
        string(REPLACE "scr_" "" a167_dir "${a167_t}")
        add_executable(${a167_t} EXCLUDE_FROM_ALL tools/${a167_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a167_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a167_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a167_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A166: skip FillPS when TEV/konst/fog/tex-dim fingerprint matches.
    foreach(a166_t scr_a166_sticky_ps_skip_test
                   scr_a166_defaults_on_test)
        string(REPLACE "scr_" "" a166_dir "${a166_t}")
        add_executable(${a166_t} EXCLUDE_FROM_ALL tools/${a166_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a166_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a166_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a166_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A165: skip FillVS on A160 sticky when XF mem gen unchanged.
    foreach(a165_t scr_a165_sticky_vs_skip_test
                   scr_a165_defaults_on_test)
        string(REPLACE "scr_" "" a165_dir "${a165_t}")
        add_executable(${a165_t} EXCLUDE_FROM_ALL tools/${a165_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a165_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a165_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a165_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A164: skip XF ring upload when xfGeneration already on GPU.
    foreach(a164_t scr_a164_xf_gen_skip_test
                   scr_a164_defaults_on_test)
        string(REPLACE "scr_" "" a164_dir "${a164_t}")
        add_executable(${a164_t} EXCLUDE_FROM_ALL tools/${a164_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a164_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a164_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a164_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A163: VkGx geom-only early entry (skip sh/tex/pipe when sticky hot).
    foreach(a163_t scr_a163_geom_only_draw_test
                   scr_a163_defaults_on_test)
        string(REPLACE "scr_" "" a163_dir "${a163_t}")
        add_executable(${a163_t} EXCLUDE_FROM_ALL tools/${a163_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a163_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a163_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a163_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A162: thin Vulkan Flush (sticky SubmitDraw → direct DrawPacket).
    foreach(a162_t scr_a162_thin_flush_test
                   scr_a162_defaults_on_test)
        string(REPLACE "scr_" "" a162_dir "${a162_t}")
        add_executable(${a162_t} EXCLUDE_FROM_ALL tools/${a162_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a162_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a162_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a162_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A161: packed vertex decode memset skip + specialised POS+NRM+TEX0.
    foreach(a161_t scr_a161_decode_opt_test
                   scr_a161_defaults_on_test)
        string(REPLACE "scr_" "" a161_dir "${a161_t}")
        add_executable(${a161_t} EXCLUDE_FROM_ALL tools/${a161_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a161_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a161_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a161_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A160: nested Flush prep sticky (xf-mem-agnostic + tex partial).
    foreach(a160_t scr_a160_nested_flush_opt_test
                   scr_a160_defaults_on_test)
        string(REPLACE "scr_" "" a160_dir "${a160_t}")
        add_executable(${a160_t} EXCLUDE_FROM_ALL tools/${a160_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a160_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a160_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a160_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A140: nested BP Flush + draw-handler sticky CPU opt.
    foreach(a140_t scr_a140_nested_cpu_opt_test
                   scr_a140_defaults_on_test)
        string(REPLACE "scr_" "" a140_dir "${a140_t}")
        add_executable(${a140_t} EXCLUDE_FROM_ALL tools/${a140_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a140_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a140_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a140_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A115: geom/draw-command/assemble sealed-input fast path.
    set(SCR_A115_SEAL_SRCS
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
    foreach(a115_linked scr_a115_seal_opt_test
                        scr_a115_draw_state_isolation_test)
        string(REPLACE "scr_" "" a115_dir "${a115_linked}")
        add_executable(${a115_linked} EXCLUDE_FROM_ALL tools/${a115_dir}/main.cpp ${SCR_A115_SEAL_SRCS})
        target_include_directories(${a115_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a115_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a115_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a115_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a115_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a115_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a115_t scr_a115_defaults_on_test)
        string(REPLACE "scr_" "" a115_dir "${a115_t}")
        add_executable(${a115_t} EXCLUDE_FROM_ALL tools/${a115_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a115_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a115_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a115_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A113: AssembleDrawPacket sticky Layout/RT/Bindings reuse + isolation / defaults.
    set(SCR_A113_SEAL_SRCS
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
    foreach(a113_linked scr_a113_asm_reuse_test
                        scr_a113_draw_state_isolation_test)
        string(REPLACE "scr_" "" a113_dir "${a113_linked}")
        add_executable(${a113_linked} EXCLUDE_FROM_ALL tools/${a113_dir}/main.cpp ${SCR_A113_SEAL_SRCS})
        target_include_directories(${a113_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a113_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a113_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a113_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a113_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a113_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a113_t scr_a113_defaults_on_test)
        string(REPLACE "scr_" "" a113_dir "${a113_t}")
        add_executable(${a113_t} EXCLUDE_FROM_ALL tools/${a113_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a113_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a113_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a113_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A112: Material miss-path IR/param reuse + isolation / defaults.
    set(SCR_A112_SEAL_SRCS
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
    foreach(a112_linked scr_a112_mat_miss_reuse_test
                        scr_a112_draw_state_isolation_test)
        string(REPLACE "scr_" "" a112_dir "${a112_linked}")
        add_executable(${a112_linked} EXCLUDE_FROM_ALL tools/${a112_dir}/main.cpp ${SCR_A112_SEAL_SRCS})
        target_include_directories(${a112_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a112_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a112_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a112_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a112_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a112_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a112_t scr_a112_defaults_on_test)
        string(REPLACE "scr_" "" a112_dir "${a112_t}")
        add_executable(${a112_t} EXCLUDE_FROM_ALL tools/${a112_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a112_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a112_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a112_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A111: Pipeline sticky Description reuse + StateSnapshot gen / isolation / defaults.
    set(SCR_A111_SEAL_SRCS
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
    foreach(a111_linked scr_a111_pipe_seal_reuse_test
                        scr_a111_pipe_snap_gen_reuse_test
                        scr_a111_draw_state_isolation_test)
        string(REPLACE "scr_" "" a111_dir "${a111_linked}")
        add_executable(${a111_linked} EXCLUDE_FROM_ALL tools/${a111_dir}/main.cpp ${SCR_A111_SEAL_SRCS})
        target_include_directories(${a111_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a111_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a111_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a111_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a111_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a111_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a111_t scr_a111_defaults_on_test)
        string(REPLACE "scr_" "" a111_dir "${a111_t}")
        add_executable(${a111_t} EXCLUDE_FROM_ALL tools/${a111_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a111_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a111_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a111_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A110: Material seal reuse (Flush-style hasShaderParams) + XF miss reasons / isolation / defaults.
    set(SCR_A110_SEAL_SRCS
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
    foreach(a110_linked scr_a110_mat_seal_reuse_test
                        scr_a110_xf_miss_reasons_test
                        scr_a110_draw_state_isolation_test)
        string(REPLACE "scr_" "" a110_dir "${a110_linked}")
        add_executable(${a110_linked} EXCLUDE_FROM_ALL tools/${a110_dir}/main.cpp ${SCR_A110_SEAL_SRCS})
        target_include_directories(${a110_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a110_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a110_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a110_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a110_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a110_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a110_t scr_a110_defaults_on_test)
        string(REPLACE "scr_" "" a110_dir "${a110_t}")
        add_executable(${a110_t} EXCLUDE_FROM_ALL tools/${a110_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a110_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a110_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a110_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A109: XF seal reuse + draw-state isolation / ordered boundaries / lifetime / defaults.
    set(SCR_A109_SEAL_SRCS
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
    foreach(a109_linked scr_a109_xf_seal_reuse_test scr_a109_draw_state_isolation_test)
        string(REPLACE "scr_" "" a109_dir "${a109_linked}")
        add_executable(${a109_linked} EXCLUDE_FROM_ALL tools/${a109_dir}/main.cpp ${SCR_A109_SEAL_SRCS})
        target_include_directories(${a109_linked} PRIVATE runtime)
        if(LINUX)
            target_compile_options(${a109_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a109_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_compile_options(${a109_linked} PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h)
            target_link_options(${a109_linked} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a109_linked} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                         RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()
    foreach(a109_t scr_a109_ordered_boundaries_test
                   scr_a109_resource_lifetime_test
                   scr_a109_fifo_typed_xf_ordering_test
                   scr_a109_defaults_on_test)
        string(REPLACE "scr_" "" a109_dir "${a109_t}")
        add_executable(${a109_t} EXCLUDE_FROM_ALL tools/${a109_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a109_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a109_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a109_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A108: Imm XF FIFO BE fuse + Forced write / ordering / defaults.
    foreach(a108_t scr_a108_xf_imm_fifo_be_fuse_test
                   scr_a108_fifo_typed_xf_ordering_test
                   scr_a108_defaults_on_test)
        string(REPLACE "scr_" "" a108_dir "${a108_t}")
        add_executable(${a108_t} EXCLUDE_FROM_ALL tools/${a108_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a108_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a108_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a108_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A107: Imm XF identical OnXF skip + FIFO/typed ordering / defaults.
    foreach(a107_t scr_a107_xf_imm_identical_skip_test
                   scr_a107_fifo_typed_xf_ordering_test
                   scr_a107_defaults_on_test)
        string(REPLACE "scr_" "" a107_dir "${a107_t}")
        add_executable(${a107_t} EXCLUDE_FROM_ALL tools/${a107_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a107_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a107_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a107_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A106: EFB→tex dest-RAM Hash64 skip + EFB/XFB semantics / defaults.
    foreach(a106_t scr_a106_efb_dest_hash_skip_test
                   scr_a106_efb_xfb_semantics_test
                   scr_a106_defaults_on_test)
        string(REPLACE "scr_" "" a106_dir "${a106_t}")
        add_executable(${a106_t} EXCLUDE_FROM_ALL tools/${a106_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a106_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a106_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a106_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

    # A104: ordinary FIFO XF empty-flush skip + ordering / default contracts.
    foreach(a104_t scr_a104_xf_flush_skip_test
                   scr_a104_xf_flush_ordering_test
                   scr_a104_defaults_on_test)
        string(REPLACE "scr_" "" a104_dir "${a104_t}")
        add_executable(${a104_t} EXCLUDE_FROM_ALL tools/${a104_dir}/main.cpp)
        if(LINUX)
            target_link_options(${a104_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        if(MINGW)
            target_link_options(${a104_t} PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        set_target_properties(${a104_t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_DEBUG ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${SCR_OUT_DIR}
                                                   RUNTIME_OUTPUT_DIRECTORY_RELEASE ${SCR_OUT_DIR})
    endforeach()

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
#   A7v: DXVK / vkd3d-shader removed from the app.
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
                             ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp
                             ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
    target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
    target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS
                                            IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
    if(TARGET vulkan_headers OR DEFINED vulkan_headers_SOURCE_DIR)
        target_include_directories(imgui PRIVATE ${vulkan_headers_SOURCE_DIR}/include)
    endif()
    if(WIN32)
        target_sources(imgui PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
                                     ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp)
        # Gamepad nav comes from Ui_FeedGamepadFromPads() (packed XInput slots). Disable
        # ImGui's built-in user-0-only XInput poll to avoid duplicate button events.
        target_compile_definitions(imgui PRIVATE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)
    else()
        target_sources(imgui PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp)
    endif()
    # A7v: SDL3 platform + SDL_Renderer backends on both hosts.
    target_link_libraries(imgui PUBLIC SDL3::SDL3)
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
if(WIN32)
    file(GLOB PLATFORM_SOURCES CONFIGURE_DEPENDS runtime/platform/win32/*.cpp)
else()
    file(GLOB PLATFORM_SOURCES CONFIGURE_DEPENDS runtime/platform/linux/*.cpp)
endif()
list(FILTER PLATFORM_SOURCES EXCLUDE REGEX "/sha1[.]cpp$")   # in scr_installer
list(FILTER RUNTIME_SOURCES EXCLUDE REGEX "/dxbc_fixup[.]cpp$")  # A7v: HLSL/DXBC retired
list(FILTER PLATFORM_SOURCES EXCLUDE REGEX "/d3dcompiler[.]cpp$")  # A7v
list(APPEND RUNTIME_SOURCES ${PLATFORM_SOURCES})
list(APPEND RUNTIME_SOURCES runtime/platform/run_process.cpp)
list(APPEND RUNTIME_SOURCES runtime/platform/sdl_gamepad.cpp)
add_executable(SonicColorsRecomp ${RUNTIME_SOURCES})
target_include_directories(SonicColorsRecomp PRIVATE runtime runtime/cpu generated)
if(TARGET vulkan_headers OR DEFINED vulkan_headers_SOURCE_DIR)
    target_include_directories(SonicColorsRecomp PRIVATE ${vulkan_headers_SOURCE_DIR}/include)
endif()
target_sources(SonicColorsRecomp PRIVATE $<TARGET_OBJECTS:ppcrecomp>)
# Identity of the manual-play binary (out/SonicColorsRecomp on Linux). The object
# depends on .git/HEAD and .git/index, so a new commit relinks the version before
# the next launch. tools/version.cmake rewrites the cpp only when the text changes.
set(SCR_VERSION_CPP ${CMAKE_BINARY_DIR}/scr_version.cpp)
set(SCR_VERSION_DEPS ${CMAKE_SOURCE_DIR}/tools/version.cmake)
if(EXISTS "${CMAKE_SOURCE_DIR}/.git/HEAD")
    list(APPEND SCR_VERSION_DEPS "${CMAKE_SOURCE_DIR}/.git/HEAD")
endif()
if(EXISTS "${CMAKE_SOURCE_DIR}/.git/index")
    list(APPEND SCR_VERSION_DEPS "${CMAKE_SOURCE_DIR}/.git/index")
endif()
add_custom_command(
    OUTPUT ${SCR_VERSION_CPP}
    COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
            -DVERSION_OUT=${SCR_VERSION_CPP}
            -DBUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DBUILD_DIR=${CMAKE_BINARY_DIR}
            -P ${CMAKE_SOURCE_DIR}/tools/version.cmake
    DEPENDS ${SCR_VERSION_DEPS}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Refreshing SonicColorsRecomp build identity"
    VERBATIM)
target_sources(SonicColorsRecomp PRIVATE ${SCR_VERSION_CPP})
message(STATUS "Manual-play binary: ${SCR_OUT_DIR}/SonicColorsRecomp (this build dir: ${CMAKE_BINARY_DIR})")
# PPC_OVERRIDE names must be forwarded by generated/. A configure that still has
# the pre-override recompiled bodies would link a binary that ignores the host path.
if(EXISTS "${CMAKE_SOURCE_DIR}/generated/ppc_recomp.h")
    execute_process(
        COMMAND grep -RhoE "PPC_OVERRIDE\\([A-Za-z0-9_]+\\)" runtime
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE SCR_OVR_RAW
        ERROR_QUIET)
    string(REGEX MATCHALL "PPC_OVERRIDE\\([A-Za-z0-9_]+\\)" SCR_OVERRIDES "${SCR_OVR_RAW}")
    list(REMOVE_DUPLICATES SCR_OVERRIDES)
    foreach(ovr ${SCR_OVERRIDES})
        string(REGEX MATCH "PPC_OVERRIDE\\(([A-Za-z0-9_]+)\\)" _ovr_hit "${ovr}")
        set(ovr_name "${CMAKE_MATCH_1}")
        # The macro definition itself is PPC_OVERRIDE(name).
        if(NOT ovr_name OR ovr_name STREQUAL "name")
            continue()
        endif()
        execute_process(
            COMMAND grep -Rql --include=*.h --include=*.cpp "ovr_${ovr_name}" generated
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            RESULT_VARIABLE ovr_found)
        if(NOT ovr_found EQUAL 0)
            message(WARNING
                "generated/ does not forward ovr_${ovr_name}. The manual binary will not "
                "call that host override until you run: python tools/build_generated.py")
        endif()
    endforeach()
endif()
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
                          winhttp windowscodecs bcrypt winmm ole32 uuid shell32
                          psapi ${SCR_XAUDIO_LIB} dbghelp dwmapi)
else()
    target_link_libraries(SonicColorsRecomp PRIVATE scr_installer imgui scr_archive scr_json SDL3::SDL3 pthread dl)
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
    target_link_options(SonicColorsRecomp PRIVATE /STACK:268435456 /SUBSYSTEM:CONSOLE /OPT:NOICF)
endif()
if(MINGW)
    set_target_properties(SonicColorsRecomp PROPERTIES WIN32_EXECUTABLE FALSE)
    target_compile_options(SonicColorsRecomp PRIVATE -include ${CMAKE_SOURCE_DIR}/runtime/platform/compat.h
                           -fno-strict-aliasing -Wno-unused-function -Wno-unused-variable -Wa,-mbig-obj)
    # Large guest fiber stacks; static libgcc/libstdc++ so the zip needs no MinGW DLLs.
    # -mconsole: force console subsystem (avoid WinMain).
    # Static libgcc/libstdc++. winpthread may still be dynamic; package_windows_cross.sh ships it.
    target_link_options(SonicColorsRecomp PRIVATE -mconsole -Wl,--stack,268435456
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
    # finds libSDL3 next to itself (out/ and the AppImage)
    set_target_properties(SonicColorsRecomp PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
    add_custom_command(TARGET SonicColorsRecomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_SONAME_FILE:SDL3-shared> ${DXVK_LIBS} $<TARGET_FILE_DIR:SonicColorsRecomp>
        VERBATIM)
endif()
