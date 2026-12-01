// Custom texture packs in Dolphin's format (see hires.h).
#include "hires.h"
#include "texture_decode.h"
#include "../log.h"
#include "../region.h"
#include "../platform/compat.h"
#include "../platform/image.h"
#include "../platform/platform.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

#define FOURCC(a, b, c, d) ((uint32_t)(uint8_t)(a) | ((uint32_t)(uint8_t)(b) << 8) | ((uint32_t)(uint8_t)(c) << 16) | ((uint32_t)(uint8_t)(d) << 24))

// File-scope so HiRes_TickEvict / HiRes_LoadedCount can manage VRAM across long sessions.
static std::unordered_map<std::string, fs::path> s_files;   // lowercase name -> file
static uint32_t s_hiresFrame = 1;

namespace
{
// ---------------------------------------------------------------- XXH64 (seed 0 use)
constexpr uint64_t P1 = 0x9E3779B185EBCA87ull, P2 = 0xC2B2AE3D27D4EB4Full, P3 = 0x165667B19E3779F9ull,
                   P4 = 0x85EBCA77C2B2AE63ull, P5 = 0x27D4EB2F165667C5ull;
inline uint64_t Rotl(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
inline uint64_t Rd64(const uint8_t* p) { uint64_t v; memcpy(&v, p, 8); return v; }
inline uint32_t Rd32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
inline uint64_t Round(uint64_t acc, uint64_t in) { acc += in * P2; acc = Rotl(acc, 31); return acc * P1; }
inline uint64_t Merge(uint64_t acc, uint64_t v) { acc ^= Round(0, v); return acc * P1 + P4; }

uint64_t XXH64(const uint8_t* p, size_t len, uint64_t seed = 0)
{
    const uint8_t* end = p + len;
    uint64_t h;
    if (len >= 32)
    {
        uint64_t v1 = seed + P1 + P2, v2 = seed + P2, v3 = seed, v4 = seed - P1;
        const uint8_t* limit = end - 32;
        do
        {
            v1 = Round(v1, Rd64(p)); v2 = Round(v2, Rd64(p + 8)); v3 = Round(v3, Rd64(p + 16)); v4 = Round(v4, Rd64(p + 24));
            p += 32;
        } while (p <= limit);
        h = Rotl(v1, 1) + Rotl(v2, 7) + Rotl(v3, 12) + Rotl(v4, 18);
        h = Merge(h, v1); h = Merge(h, v2); h = Merge(h, v3); h = Merge(h, v4);
    }
    else
        h = seed + P5;
    h += len;
    while (p + 8 <= end) { h ^= Round(0, Rd64(p)); h = Rotl(h, 27) * P1 + P4; p += 8; }
    if (p + 4 <= end) { h ^= (uint64_t)Rd32(p) * P1; h = Rotl(h, 23) * P2 + P3; p += 4; }
    while (p < end) { h ^= (*p++) * P5; h = Rotl(h, 11) * P1; }
    h ^= h >> 33; h *= P2; h ^= h >> 29; h *= P3; h ^= h >> 32;
    return h;
}

std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
    return s;
}

void Scan(const fs::path& dir)
{
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec) break;
        if (!it->is_regular_file(ec)) continue;
        std::string ext = Lower(it->path().extension().string());
        if (ext != ".png" && ext != ".dds") continue;
        std::string stem = Lower(it->path().stem().string());
        if (stem.rfind("tex1_", 0) != 0 || stem.find("_mip") != std::string::npos) continue;
        // .dds preferred over .png when both exist
        auto [pos, inserted] = s_files.emplace(stem, it->path());
        if (!inserted && ext == ".dds") pos->second = it->path();
    }
}

static void MakeNames(const uint8_t* data, uint32_t dataSize, const uint8_t* tlut, uint32_t tlutSize, uint32_t fmt, uint32_t w, uint32_t h,
                      bool mipmapped, std::string names[2])
{
    uint32_t palSize = fmt == TF_C4 ? 32 : fmt == TF_C8 ? 512 : fmt == TF_C14X2 ? 32768 : 0;
    uint64_t tlutHash = 0;
    if (palSize)
    {
        uint32_t mn = 0xFFFF, mx = 0;
        if (fmt == TF_C4)
            for (uint32_t i = 0; i < dataSize; i++) { mn = std::min({ mn, data[i] & 15u, (uint32_t)data[i] >> 4 }); mx = std::max({ mx, data[i] & 15u, (uint32_t)data[i] >> 4 }); }
        else if (fmt == TF_C8)
            for (uint32_t i = 0; i < dataSize; i++) { mn = std::min(mn, (uint32_t)data[i]); mx = std::max(mx, (uint32_t)data[i]); }
        else
            for (uint32_t i = 0; i < dataSize; i += 2) { uint32_t v = _byteswap_ushort(data[i]) & 0x3FFF; mn = std::min(mn, v); mx = std::max(mx, v); }
        uint32_t used = 2 * (mx + 1 - mn);
        if (2 * mn + used > tlutSize) return;
        tlutHash = XXH64(tlut + 2 * mn, used);
    }
    std::string base = std::format("tex1_{}x{}{}_{:016x}", w, h, mipmapped ? "_m" : "", XXH64(data, dataSize));
    if (palSize)
    {
        names[0] = std::format("{}_{:016x}_{}", base, tlutHash, fmt);
        names[1] = std::format("{}_$_{}", base, fmt);
    }
    else
        names[0] = std::format("{}_{}", base, fmt);
}
} // namespace

// A7v: D3D11 texture upload removed; pack scan + dump remain.

size_t HiRes_LoadedCount() { return 0; }

void HiRes_TickEvict(uint32_t frame) { s_hiresFrame = frame ? frame : s_hiresFrame; }

void HiRes_Init(const std::string& configuredDir)
{
    std::vector<fs::path> roots;
    if (!configuredDir.empty())
        roots.push_back(configuredDir);
    else
    {
        fs::path user = Platform_UserDir();   // the exe directory on Windows
        roots.push_back(user / "textures");
        roots.push_back(user / "game" / "textures");
        roots.push_back(user / ".." / "game" / "textures");
        if (fs::path dolphin = Platform_DolphinTextureDir(); !dolphin.empty()) roots.push_back(dolphin);
    }
    // the installed release's pack (Dolphin's folder names: game ID, its first four or three
    // characters); else another release's: the textures are the same
    std::error_code ec;
    std::string id = Region_Current().gameId;
    std::vector<std::string> ids = { id, id.substr(0, 4), id.substr(0, 3) };
    for (auto& r : kReleases)
        if (r.gameId != id) ids.push_back(r.gameId);
    for (size_t own = 3, i = 0; i < ids.size() && (i < own || s_files.empty()); i++)
        for (auto& r : roots)
            if (fs::is_directory(r / ids[i], ec)) Scan(r / ids[i]);
    if (s_files.empty()) return;
    Image_Init();
    LOG_INFO("texture pack: {} replacement textures", s_files.size());
}

bool HiRes_Enabled() { return !s_files.empty(); }
bool g_dumpTextures = false;

void HiRes_Dump(const uint8_t* data, uint32_t dataSize, const uint8_t* tlut, uint32_t tlutSize, uint32_t fmt, uint32_t w, uint32_t h,
                bool mipmapped, const uint32_t* rgba)
{
    static std::unordered_map<std::string, bool> done;
    static fs::path dir;
    if (dir.empty())
    {
        dir = Platform_UserDir() / "dump" / "textures" / Region_Current().gameId;
        std::error_code ec;
        fs::create_directories(dir, ec);
        Image_Init();
    }
    std::string names[2];
    MakeNames(data, dataSize, tlut, tlutSize, fmt, w, h, mipmapped, names);
    if (names[0].empty() || done[names[0]]) return;
    done[names[0]] = true;
    Image_SavePNG(dir / (names[0] + ".png"), w, h, rgba);
}
