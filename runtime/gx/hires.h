#pragma once
#include <cstdint>
#include <string>

struct ID3D11ShaderResourceView;

// Dolphin-compatible custom texture packs: files named
//   tex1_<w>x<h>[_m]_<xxh64 of data>[_<xxh64 of used palette>|_$]_<fmt>.png/.dds
// anywhere under <pack dir>/<game ID> (the layout of Dolphin's Load/Textures), e.g. SNCP8P or SNC;
// packs in another release's folder (SNCE8P, SNCJ8P) load too, after the installed release's.
void HiRes_Init(const std::string& configuredDir);
bool HiRes_Enabled();   // a pack was found and replacements are switched on
// Switches replacements on or off while the game runs. Render thread. Loaded ones are kept
// (and age out as usual), so switching back soon is immediate. HiRes_Init switches them on.
void HiRes_SetActive(bool on);
size_t HiRes_LoadedCount();
// Drop HD replacements unused for a long time / over a hard cap (VRAM bound on long sessions).
// The renderer's frame number, stamped on each replacement texture as it is used.
void HiRes_SetFrame(uint32_t frame);
// Releases replacement textures last used before frame `cutoff` (0 = none), then
// enforces the hard cap. The renderer calls it about once a second.
void HiRes_EvictBefore(uint32_t cutoff);

// Looks up a replacement for a texture about to be decoded. `data` covers the base
// level, `tlut` the 512-byte-aligned TMEM palette (CI formats). Returns an SRV with
// a reference owned by the caller, or nullptr. Replacements are read and decoded on a
// loader thread: while one is, this returns nullptr with *pending set; draw the original
// and ask again on a later frame.
ID3D11ShaderResourceView* HiRes_Find(const uint8_t* data, uint32_t dataSize, const uint8_t* tlut, uint32_t tlutSize,
                                     uint32_t fmt, uint32_t w, uint32_t h, bool mipmapped, bool* pending = nullptr);

// --dump-textures: writes every decoded texture as <exe>/dump/textures/<game ID>/<name>.png
extern bool g_dumpTextures;
void HiRes_Dump(const uint8_t* data, uint32_t dataSize, const uint8_t* tlut, uint32_t tlutSize, uint32_t fmt, uint32_t w, uint32_t h,
                bool mipmapped, const uint32_t* rgba);
