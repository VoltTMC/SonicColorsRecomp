// A121: CB-local sticky texture view/sampler identity and invalidation.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

struct TexBind
{
    uint64_t key = 0;
    uint64_t contentHash = 0;
    uint32_t efbCopyAddr = 0;
    uint32_t sampKey = 0;
    float minLod = 0, maxLod = 0;
    uint64_t view = 0;
    uint64_t samp = 0;
};

struct Sticky
{
    bool valid = false;
    uint64_t key = 0;
    uint64_t contentHash = 0;
    uint32_t sampKey = 0;
    float minLod = 0, maxLod = 0;
    uint64_t view = 0;
    uint64_t samp = 0;
};

struct SlotResolver
{
    Sticky sticky[8]{};
    uint64_t hits = 0, misses = 0, efbForce = 0;
    uint64_t allocSeq = 0;
    bool opt = true;

    void Invalidate()
    {
        for (auto& s : sticky) s = {};
    }

    uint64_t Resolve(int i, const TexBind& t)
    {
        if (t.efbCopyAddr)
        {
            efbForce++;
            sticky[i] = {};
            misses++;
            return 0xEFB00000ull + t.efbCopyAddr;
        }
        if (opt && t.contentHash != 0 && sticky[i].valid && sticky[i].key == t.key &&
            sticky[i].contentHash == t.contentHash && sticky[i].sampKey == t.sampKey &&
            sticky[i].minLod == t.minLod && sticky[i].maxLod == t.maxLod)
        {
            hits++;
            return sticky[i].view;
        }
        misses++;
        const uint64_t v = t.view ? t.view : (0xD0000000ull + (++allocSeq));
        const uint64_t s = t.samp ? t.samp : (0x50000000ull + t.sampKey);
        if (opt && t.contentHash != 0)
        {
            sticky[i].valid = true;
            sticky[i].key = t.key;
            sticky[i].contentHash = t.contentHash;
            sticky[i].sampKey = t.sampKey;
            sticky[i].minLod = t.minLod;
            sticky[i].maxLod = t.maxLod;
            sticky[i].view = v;
            sticky[i].samp = s;
        }
        else
            sticky[i] = {};
        return v;
    }
};

static TexBind Make(uint64_t key, uint64_t hash, uint32_t samp, uint64_t view = 0)
{
    TexBind t{};
    t.key = key;
    t.contentHash = hash;
    t.sampKey = samp;
    t.view = view;
    t.samp = 0x50000000ull + samp;
    return t;
}

int main()
{
    SlotResolver r;

    TexBind a = Make(0x11, 0xAA, 1, 0x1001);
    const uint64_t v0 = r.Resolve(0, a);
    Expect(v0 == 0x1001 && r.misses == 1 && r.hits == 0, "cold miss");

    // Identical complete state → sticky hit.
    Expect(r.Resolve(0, a) == v0 && r.hits == 1, "identical sticky hit");

    // Content hash change → miss (required upload / new view).
    TexBind a2 = a;
    a2.contentHash = 0xBB;
    a2.view = 0x1002;
    Expect(r.Resolve(0, a2) == 0x1002 && r.misses == 2, "content change miss");

    // Key / image-view replacement → miss.
    TexBind b = Make(0x22, 0xAA, 1, 0x2001);
    Expect(r.Resolve(0, b) != 0x1002 && r.misses == 3, "key change miss");

    // Sampler change visible.
    TexBind bSamp = b;
    bSamp.sampKey = 9;
    bSamp.view = 0x2001;
    Expect(r.Resolve(0, bSamp) == 0x2001 && r.misses == 4, "sampler miss");
    Expect(r.Resolve(0, bSamp) == 0x2001 && r.hits == 2, "sampler sticky");

    // Lod change invalidates sticky even if sampKey equal.
    TexBind bLod = bSamp;
    bLod.minLod = 1.0f;
    Expect(r.Resolve(0, bLod) == 0x2001 && r.misses == 5, "lod miss");

    // EFB always forced resolve; never sticky.
    TexBind efb{};
    efb.efbCopyAddr = 0x40;
    efb.contentHash = 0x1;
    const uint64_t e0 = r.Resolve(1, efb);
    const uint64_t e1 = r.Resolve(1, efb);
    Expect(e0 == e1 && r.efbForce == 2 && !r.sticky[1].valid, "efb never sticky");

    // contentHash==0 → incomplete identity → miss every time (efb already added 2 misses).
    const uint64_t missBeforeUnk = r.misses;
    TexBind unk = Make(0x33, 0, 2, 0x3001);
    Expect(r.Resolve(2, unk) == 0x3001 && r.misses == missBeforeUnk + 1, "hash0 first");
    Expect(r.Resolve(2, unk) == 0x3001 && r.misses == missBeforeUnk + 2 && r.hits == 2,
           "hash0 no sticky");

    // CB invalidate clears sticky.
    r.Resolve(0, a);
    const uint64_t beforeHits = r.hits;
    r.Invalidate();
    Expect(!r.sticky[0].valid, "invalidate clears");
    Expect(r.Resolve(0, a) == 0x1001 && r.hits == beforeHits, "post-inval miss");

    // Null / missing (hash 0) → resolve but no sticky.
    TexBind missing{};
    (void)r.Resolve(3, missing);
    Expect(!r.sticky[3].valid, "missing not sticky");

    // Independent slots.
    r.Invalidate();
    r.hits = r.misses = 0;
    Expect(r.Resolve(0, a) == 0x1001, "slot0");
    Expect(r.Resolve(1, b) == 0x2001, "slot1");
    Expect(r.Resolve(0, a) == 0x1001 && r.hits == 1, "slot0 sticky independent");
    Expect(r.Resolve(1, b) == 0x2001 && r.hits == 2, "slot1 sticky independent");

    // Opt-off: never sticky.
    SlotResolver rOff;
    rOff.opt = false;
    Expect(rOff.Resolve(0, a) == 0x1001 && rOff.misses == 1, "opt0 first");
    Expect(rOff.Resolve(0, a) == 0x1001 && rOff.misses == 2 && rOff.hits == 0, "opt0 no hit");

    // DescCacheKey interaction: view identity change must surface (A120 miss).
    Expect(a.view != a2.view, "view identity differs on content replace");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a121_sticky_tex_test OK\n");
    return 0;
}
