// A163: geom-only sticky eligibility — same Program*/Pipeline* + warm tex → hit;
// pointer/EFB/tex miss → full resolve.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

struct TexBind
{
    bool use = false;
    uint64_t key = 0;
    uint64_t contentHash = 0;
    uint64_t efbCopyAddr = 0;
};

struct StickyTex
{
    bool valid = false;
    uint64_t key = 0;
    uint64_t contentHash = 0;
};

static bool GeomOnlyEligible(bool enabled, bool drawOpt, bool shPipeOpt, bool texOpt, bool stickySh,
                             bool stickyPipe, const void* shader, const void* pipeline,
                             const void* lastShader, const void* lastPipeline, bool pipeKeyMatch,
                             uint32_t usedMaps, const TexBind tex[8], const StickyTex sticky[8])
{
    if (!enabled || !drawOpt || !shPipeOpt || !texOpt) return false;
    if (!stickySh || !stickyPipe) return false;
    if (!shader || !pipeline) return false;
    if (shader != lastShader || pipeline != lastPipeline) return false;
    if (!pipeKeyMatch) return false;
    for (int i = 0; i < 8; i++)
    {
        if (!(usedMaps & (1u << i))) continue;
        if (tex[i].efbCopyAddr || tex[i].contentHash == 0) return false;
        if (!sticky[i].valid || sticky[i].key != tex[i].key ||
            sticky[i].contentHash != tex[i].contentHash)
            return false;
    }
    return true;
}

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");
    if (ParseOnUnlessZero("1") != 1) return Fail("explicit on");

    const void* sh = (const void*)0x1000;
    const void* pipe = (const void*)0x2000;
    TexBind tex[8]{};
    StickyTex sticky[8]{};
    tex[0] = {true, 0xA, 0xB, 0};
    sticky[0] = {true, 0xA, 0xB};
    const uint32_t maps = 1u;

    if (!GeomOnlyEligible(true, true, true, true, true, true, sh, pipe, sh, pipe, true, maps, tex,
                          sticky))
        return Fail("warm sticky hit");

    if (GeomOnlyEligible(true, true, true, true, true, true, sh, pipe, (const void*)0x1, pipe, true,
                         maps, tex, sticky))
        return Fail("shader ptr miss");
    if (GeomOnlyEligible(true, true, true, true, true, true, sh, pipe, sh, (const void*)0x2, true,
                         maps, tex, sticky))
        return Fail("pipeline ptr miss");
    if (GeomOnlyEligible(true, true, true, true, true, true, sh, pipe, sh, pipe, false, maps, tex,
                         sticky))
        return Fail("pipe key miss");

    sticky[0].contentHash = 0xDEAD;
    if (GeomOnlyEligible(true, true, true, true, true, true, sh, pipe, sh, pipe, true, maps, tex,
                         sticky))
        return Fail("tex miss");
    sticky[0].contentHash = 0xB;

    tex[0].efbCopyAddr = 1;
    if (GeomOnlyEligible(true, true, true, true, true, true, sh, pipe, sh, pipe, true, maps, tex,
                         sticky))
        return Fail("efb miss");
    tex[0].efbCopyAddr = 0;

    if (GeomOnlyEligible(false, true, true, true, true, true, sh, pipe, sh, pipe, true, maps, tex,
                         sticky))
        return Fail("disabled");
    if (GeomOnlyEligible(true, true, true, true, false, true, sh, pipe, sh, pipe, true, maps, tex,
                         sticky))
        return Fail("cold sticky sh");

    std::printf("scr_a163_geom_only_draw_test OK\n");
    return 0;
}
