#pragma once
#include <cstdint>
#include <string>

// Dolphin-compatible custom texture packs: files named
//   tex1_<w>x<h>[_m]_<xxh64 of data>[_<xxh64 of used palette>|_$]_<fmt>.png/.dds
// anywhere under <pack dir>/<game ID> (the layout of Dolphin's Load/Textures), e.g. RENE8P.
// A7v: pack discovery remains; GPU replacement upload is not wired on Vulkan yet.
void HiRes_Init(const std::string& configuredDir);
bool HiRes_Enabled();
size_t HiRes_LoadedCount();
void HiRes_TickEvict(uint32_t frame);

// --dump-textures: writes every decoded texture as <exe>/dump/textures/<game ID>/<name>.png
extern bool g_dumpTextures;
void HiRes_Dump(const uint8_t* data, uint32_t dataSize, const uint8_t* tlut, uint32_t tlutSize, uint32_t fmt, uint32_t w, uint32_t h,
                bool mipmapped, const uint32_t* rgba);
