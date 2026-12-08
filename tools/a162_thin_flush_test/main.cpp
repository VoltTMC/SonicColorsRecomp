// A162: thin Vulkan flush eligibility — sticky identity → thin; key/tex change → full.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

struct VsKey
{
    uint32_t a = 0;
    bool operator==(const VsKey& o) const { return a == o.a; }
};
struct PsKey
{
    uint32_t a = 0;
    bool operator==(const PsKey& o) const { return a == o.a; }
};
struct TexBind
{
    bool use = false;
    uint64_t key = 0;
    uint64_t contentHash = 0;
};

static bool ThinTexKeyMatches(uint32_t usedMaps, const TexBind pkt[8], const TexBind batch[8])
{
    for (int i = 0; i < 8; i++)
    {
        if (!(usedMaps & (1u << i))) continue;
        if (pkt[i].use != batch[i].use || pkt[i].key != batch[i].key ||
            pkt[i].contentHash != batch[i].contentHash)
            return false;
    }
    return true;
}

static bool ThinEligible(bool enabled, bool candidate, bool sealed, bool hasKeys, VsKey bVs,
                         VsKey pVs, PsKey bPs, PsKey pPs, uint32_t usedMaps, const TexBind pkt[8],
                         const TexBind batch[8], bool pipeOk, bool layoutMatch)
{
    if (!enabled || !candidate || !sealed || !hasKeys) return false;
    if (!(bVs == pVs) || !(bPs == pPs)) return false;
    if (!ThinTexKeyMatches(usedMaps, pkt, batch)) return false;
    if (!pipeOk || !layoutMatch) return false;
    return true;
}

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");
    if (ParseOnUnlessZero("1") != 1) return Fail("explicit on");

    TexBind pkt[8]{};
    TexBind batch[8]{};
    pkt[0] = {true, 0xA, 0xB};
    batch[0] = pkt[0];
    const uint32_t maps = 1u;

    // Sticky identity → thin hit.
    if (!ThinEligible(true, true, true, true, {1}, {1}, {2}, {2}, maps, pkt, batch, true, true))
        return Fail("sticky hit");

    // vs/ps key change → full fallback.
    if (ThinEligible(true, true, true, true, {1}, {9}, {2}, {2}, maps, pkt, batch, true, true))
        return Fail("vs key miss");
    if (ThinEligible(true, true, true, true, {1}, {1}, {2}, {8}, maps, pkt, batch, true, true))
        return Fail("ps key miss");

    // Tex key/contentHash change → full fallback.
    batch[0].contentHash = 0xDEAD;
    if (ThinEligible(true, true, true, true, {1}, {1}, {2}, {2}, maps, pkt, batch, true, true))
        return Fail("tex miss");
    batch[0] = pkt[0];

    // Tex-partial candidate false → not thin.
    if (ThinEligible(true, /*candidate=*/false, true, true, {1}, {1}, {2}, {2}, maps, pkt, batch,
                     true, true))
        return Fail("candidate gate");

    // Env off → not thin.
    if (ThinEligible(false, true, true, true, {1}, {1}, {2}, {2}, maps, pkt, batch, true, true))
        return Fail("env off");

    // Layout mismatch after SealGeom → full fallback.
    if (ThinEligible(true, true, true, true, {1}, {1}, {2}, {2}, maps, pkt, batch, true, false))
        return Fail("layout miss");

    // Pipe/RT invalid → full fallback.
    if (ThinEligible(true, true, true, true, {1}, {1}, {2}, {2}, maps, pkt, batch, false, true))
        return Fail("pipe miss");

    // Candidate = a140PrepHit && !a160TexPartial.
    auto candidate = [](bool a140, bool texPartial) { return a140 && !texPartial; };
    if (!candidate(true, false)) return Fail("full sticky candidate");
    if (candidate(true, true)) return Fail("tex partial not candidate");
    if (candidate(false, false)) return Fail("a140 miss not candidate");

    std::printf("scr_a162_thin_flush_test OK\n");
    return 0;
}
