#include "native_texture.h"

#include "gx/texture_decode.h"

namespace NativeTexture
{
namespace
{
Stats s_stats{};
} // namespace

const Stats& GetStats() { return s_stats; }

void ResetStats() { s_stats = {}; }

uint64_t MixContentId(uint64_t imageKey, uint64_t contentHash)
{
    return imageKey ^ (contentHash * 0x9E3779B97F4A7C15ull);
}

Level MakeRgba8Level(uint32_t w, uint32_t h, const uint32_t* pixels)
{
    Level lv{};
    lv.width = w;
    lv.height = h;
    lv.rowPitchBytes = w ? w * 4u : 0u;
    lv.pixels = pixels;
    return lv;
}

bool Upload::operator==(const Upload& o) const
{
    if (schemaVersion != o.schemaVersion || format != o.format || levels != o.levels || id != o.id)
        return false;
    for (uint32_t i = 0; i < levels && i < 16u; i++)
    {
        if (level[i].width != o.level[i].width || level[i].height != o.level[i].height ||
            level[i].rowPitchBytes != o.level[i].rowPitchBytes ||
            level[i].pixels != o.level[i].pixels)
            return false;
    }
    return true;
}

bool Validate(const Upload& u)
{
    s_stats.validates++;
    if (u.schemaVersion != 1 || u.format != HostPixelFormat::Rgba8Unorm)
    {
        s_stats.validateFails++;
        return false;
    }
    if (u.levels == 0 || u.levels > 16 || u.id.levels != u.levels)
    {
        s_stats.validateFails++;
        return false;
    }
    if (u.id.width == 0 || u.id.height == 0)
    {
        s_stats.validateFails++;
        return false;
    }
    if (u.level[0].width != u.id.width || u.level[0].height != u.id.height)
    {
        s_stats.validateFails++;
        return false;
    }
    uint32_t expectW = u.id.width, expectH = u.id.height;
    for (uint32_t lv = 0; lv < u.levels; lv++)
    {
        const Level& L = u.level[lv];
        if (!L.pixels || L.width == 0 || L.height == 0)
        {
            s_stats.validateFails++;
            return false;
        }
        if (L.width != expectW || L.height != expectH)
        {
            s_stats.validateFails++;
            return false;
        }
        const uint64_t pitchNeed = (uint64_t)L.width * 4u;
        if (L.rowPitchBytes < pitchNeed || L.rowPitchBytes % 4u != 0)
        {
            s_stats.validateFails++;
            return false;
        }
        // Overflow guard for pixel footprint.
        const uint64_t px = (uint64_t)L.width * (uint64_t)L.height;
        if (px != 0 && px / L.width != L.height)
        {
            s_stats.validateFails++;
            return false;
        }
        expectW = expectW > 1 ? expectW / 2 : 1;
        expectH = expectH > 1 ? expectH / 2 : 1;
    }
    return true;
}

bool DecodeLevelRgba8(uint32_t* dst, const uint8_t* src, uint32_t w, uint32_t h, uint32_t gxFmt,
                      const uint8_t* tlut, uint32_t tlutFmt)
{
    if (!dst || !src || w == 0 || h == 0)
    {
        s_stats.decodeFails++;
        return false;
    }
    const uint64_t px = (uint64_t)w * (uint64_t)h;
    if (px / w != h)
    {
        s_stats.decodeFails++;
        return false;
    }
    // CI formats require a palette pointer.
    const bool needsTlut = (gxFmt == TF_C4 || gxFmt == TF_C8 || gxFmt == TF_C14X2);
    if (needsTlut && !tlut)
    {
        s_stats.decodeFails++;
        return false;
    }
    GXTex_Decode(dst, src, w, h, gxFmt, tlut, tlutFmt);
    s_stats.decodes++;
    s_stats.decodeLevels++;
    return true;
}

} // namespace NativeTexture
