#pragma once

// Build identity of this executable, written by tools/version.cmake at build time.
// g_version is the release tag or `git describe --tags --always --dirty` of the
// source tree when this binary was linked. It is not the current HEAD.
extern const char g_version[];
extern const char g_buildType[];   // CMAKE_BUILD_TYPE
extern const char g_buildDir[];    // CMake binary dir that produced this exe
extern const char g_buildTime[];   // UTC timestamp of the identity refresh
extern const char g_sourceDir[];   // source tree the identity was taken from
