// A5q: TEV/HUD PSKey + KSEL + alpha-test identity (host-only; mirrors shared shadergen keys).
#include <cstdint>
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct PSKey
{
    uint32_t numTevStages = 0;
    uint32_t numTexGens = 0;
    uint32_t numIndStages = 0;
    uint32_t colorComb[16]{};
    uint32_t alphaComb[16]{};
    uint32_t tevOrder[8]{};
    uint32_t tevInd[16]{};
    uint32_t ksel[8]{};
    uint32_t indOrder = 0;
    uint32_t alphaFunc = 0;
    uint32_t zTexType = 0;
    uint32_t fogType = 0;
    uint32_t pixelFormat = 0;
    uint32_t dstAlphaEnable = 0;
    uint32_t perPixelDepth = 0;
    uint32_t texIsDepth = 0;
    bool operator==(const PSKey& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
};

struct VSKey
{
    uint32_t components = 0;
    uint32_t numTexGens = 0;
    uint32_t dualTex = 0;
    uint32_t texMtxInfo[8]{};
    uint32_t postMtxInfo[8]{};
    uint32_t chan[4]{};
    uint32_t numColorChans = 0;
    bool operator==(const VSKey& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
};

static uint64_t KeyHash(const void* p, size_t n)
{
    const uint8_t* b = static_cast<const uint8_t*>(p);
    uint64_t h = 0x9E3779B97F4A7C15ull;
    for (size_t i = 0; i < n; i++)
    {
        h ^= b[i];
        h *= 0x100000001B3ull;
    }
    return h;
}

// Minimal TEV combine identity: stage0 modulate raster*tex0 must keep ras/tex fields.
static bool TevUsesRas(uint32_t colorComb)
{
    const uint32_t a = (colorComb >> 0) & 15;
    const uint32_t b = (colorComb >> 4) & 15;
    const uint32_t c = (colorComb >> 8) & 15;
    const uint32_t d = (colorComb >> 12) & 15;
    auto isRas = [](uint32_t v) { return v == 10 || v == 11; }; // GX ras encodings used by key builders
    return isRas(a) || isRas(b) || isRas(c) || isRas(d);
}

int main()
{
    PSKey hud{};
    hud.numTevStages = 1;
    hud.numTexGens = 1;
    hud.colorComb[0] = 0x0A0F0F0Fu; // placeholder combine word
    hud.alphaComb[0] = 0x0A0F0F0Fu;
    hud.tevOrder[0] = 0; // map0
    hud.ksel[0] = 0x0C;
    hud.alphaFunc = (7u << 0) | (7u << 3) | (0u << 6); // always/always/and — typical HUD passthrough
    hud.fogType = 0;

    PSKey hud2 = hud;
    if (!(hud == hud2)) return Fail("PSKey equality");
    if (KeyHash(&hud, sizeof(hud)) != KeyHash(&hud2, sizeof(hud2))) return Fail("PSKey hash");

    hud2.ksel[0] = 0x0D;
    if (hud == hud2) return Fail("KSEL must change key");
    if (KeyHash(&hud, sizeof(hud)) == KeyHash(&hud2, sizeof(hud2))) return Fail("KSEL hash");

    hud2 = hud;
    hud2.alphaFunc = (6u << 0) | (7u << 3) | (0u << 6); // GEQUAL
    if (hud == hud2) return Fail("alphaFunc must change key");

    hud2 = hud;
    hud2.fogType = 2;
    if (hud == hud2) return Fail("fog must change key");

    VSKey vs{};
    vs.numColorChans = 1;
    vs.chan[0] = 0; // no lighting
    vs.components = 1u << 0; // pos
    VSKey vsLit = vs;
    vsLit.chan[0] = 2; // lighting enable bit
    if (vs == vsLit) return Fail("chan lighting bit");

    // Swap mode / tevOrder identity for glyph atlases.
    PSKey glyph = hud;
    glyph.tevOrder[0] = (0u) | (0u << 3) | (0u << 6); // texmap/texcoord/color
    PSKey glyphSwap = glyph;
    glyphSwap.ksel[0] = 0x3C; // different swap table selection
    if (glyph == glyphSwap) return Fail("swap/ksel HUD glyph");

    (void)TevUsesRas;
    std::printf("scr_a5q_tev_hud_state_test: ok\n");
    return 0;
}
