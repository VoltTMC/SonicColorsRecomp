// A120: sticky descriptor identity — full vs partial vs miss; opt skips params/bindings store.
#include "../../runtime/render/native_resource_layout.h"
#include "../../runtime/render/native_shader_parameters.h"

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

// Mirrors vulkan_backend DescCacheKey fields that form sticky identity.
struct DescKey
{
    uint64_t xfOff = 0;
    uint64_t views[8]{};
    uint64_t samps[8]{};
    bool operator==(const DescKey& o) const
    {
        return xfOff == o.xfOff && std::memcmp(views, o.views, sizeof(views)) == 0 &&
               std::memcmp(samps, o.samps, sizeof(samps)) == 0;
    }
};

enum class Path
{
    Full,
    Partial,
    Miss
};

struct Sticky
{
    bool valid = false;
    DescKey key{};
    uint64_t set = 0;
    uint32_t dynOffs[2]{};
    NativeShader::Parameters params{};
    NativeResource::Bindings bindings{};
    bool storeParamsBindings = true; // false under SCR_A120_VK_DESCRIPTOR_OPT

    void Invalidate() { *this = Sticky{}; storeParamsBindings = true; }

    // Classify before UBO serialize (full sticky only). Partial is decided after serialize.
    Path ClassifyPreSerialize(const DescKey& k, const NativeShader::Parameters& p,
                              const NativeResource::Bindings& b, bool bindingsSealed) const
    {
        if (!valid || !(key == k)) return Path::Miss;
        if (!storeParamsBindings) return Path::Partial; // A120: never full sticky
        if (params == p && (!bindingsSealed || bindings == b)) return Path::Full;
        return Path::Partial;
    }

    // Apply after serialize: partial (reuse set, new dynOffs) or miss (new set).
    uint64_t ApplyAfterSerialize(const DescKey& k, const NativeShader::Parameters& p,
                                 const NativeResource::Bindings& b, bool bindingsSealed,
                                 uint32_t vsOff, uint32_t psOff, uint64_t newSet)
    {
        if (valid && key == k)
        {
            dynOffs[0] = vsOff;
            dynOffs[1] = psOff;
            if (storeParamsBindings)
            {
                params = p;
                if (bindingsSealed) bindings = b;
            }
            return set;
        }
        valid = true;
        key = k;
        set = newSet;
        dynOffs[0] = vsOff;
        dynOffs[1] = psOff;
        if (storeParamsBindings)
        {
            params = p;
            if (bindingsSealed) bindings = b;
        }
        return set;
    }
};

static NativeShader::Parameters MakeParams(float proj00, int tev0)
{
    NativeShader::Parameters p{};
    p.schemaVersion = 1;
    p.vertex.projection[0][0] = proj00;
    p.fragment.tevColors[0][0] = tev0;
    return p;
}

static NativeResource::Bindings MakeBindings(uint64_t texId)
{
    NativeResource::Bindings b{};
    b.sealed = 1;
    b.tex[0].image.used = 1;
    b.tex[0].image.imageKey = texId;
    return b;
}

int main()
{
    Sticky s;
    s.storeParamsBindings = true; // reference path (opt=0)

    DescKey k{};
    k.xfOff = 0x1000;
    k.views[0] = 0xA;
    k.samps[0] = 0xB;
    auto p = MakeParams(1.0f, 1);
    auto b = MakeBindings(11);

    Expect(s.ClassifyPreSerialize(k, p, b, true) == Path::Miss, "cold miss");
    const uint64_t set1 = s.ApplyAfterSerialize(k, p, b, true, 0, 256, 0xD001);
    Expect(set1 == 0xD001 && s.valid, "first allocate");

    // Identical complete state → full sticky (opt off).
    Expect(s.ClassifyPreSerialize(k, p, b, true) == Path::Full, "identical full");
    Expect(s.dynOffs[0] == 0 && s.dynOffs[1] == 256, "full keeps dynOffs");

    // Params change, same key → not full; partial after serialize.
    auto p2 = MakeParams(2.0f, 1);
    Expect(s.ClassifyPreSerialize(k, p2, b, true) == Path::Partial, "params → partial");
    const uint64_t set2 = s.ApplyAfterSerialize(k, p2, b, true, 512, 768, 0xDEAD);
    Expect(set2 == set1 && s.dynOffs[0] == 512, "partial reuses set, new offs");
    Expect(s.params == p2, "opt0 stores params");

    // Sampler change → key miss → new set.
    DescKey kSamp = k;
    kSamp.samps[0] = 0xC;
    Expect(s.ClassifyPreSerialize(kSamp, p2, b, true) == Path::Miss, "sampler miss");
    const uint64_t set3 = s.ApplyAfterSerialize(kSamp, p2, b, true, 0, 256, 0xD003);
    Expect(set3 == 0xD003 && set3 != set1, "sampler allocates");

    // Texture / image-view change → miss.
    DescKey kView = kSamp;
    kView.views[0] = 0xAA;
    Expect(s.ClassifyPreSerialize(kView, p2, b, true) == Path::Miss, "view miss");

    // Bindings change with same key → not full when sealed.
    s.ApplyAfterSerialize(k, p2, b, true, 0, 256, 0xD010);
    auto b2 = MakeBindings(99);
    Expect(s.ClassifyPreSerialize(k, p2, b2, true) == Path::Partial, "bindings → partial");

    // Buffer / range identity is dynUbo offsets — partial always rewrites offs.
    Expect(s.ApplyAfterSerialize(k, p2, b2, true, 1024, 1280, 0xD010) == s.set, "offs update");
    Expect(s.dynOffs[0] == 1024 && s.dynOffs[1] == 1280, "dyn offs");

    // XF slot change → miss.
    DescKey kXf = k;
    kXf.xfOff = 0x2000;
    Expect(s.ClassifyPreSerialize(kXf, p2, b2, true) == Path::Miss, "xf miss");

    // Null / missing resources: zero view/samp still participate in key equality.
    DescKey knull{};
    Sticky snull;
    snull.storeParamsBindings = true;
    Expect(snull.ClassifyPreSerialize(knull, p, b, false) == Path::Miss, "null key cold");
    snull.ApplyAfterSerialize(knull, p, b, false, 0, 256, 0xD0E0);
    Expect(snull.ClassifyPreSerialize(knull, p, b, false) == Path::Full, "null key full (no sealed)");

    // Resource replacement / invalidate (new CB, tex retire) clears sticky.
    const uint64_t before = s.set;
    s.Invalidate();
    s.storeParamsBindings = true;
    Expect(s.ClassifyPreSerialize(k, p2, b2, true) == Path::Miss, "invalidate miss");
    Expect(s.ApplyAfterSerialize(k, p2, b2, true, 0, 256, 0xD020) != before, "post-inval new set");

    // --- A120 opt path: skip params/bindings store; never full sticky ---
    Sticky so;
    so.storeParamsBindings = false;
    so.ApplyAfterSerialize(k, p, b, true, 0, 256, 0xD100);
    Expect(so.ClassifyPreSerialize(k, p, b, true) == Path::Partial, "opt identical → partial");
    Expect(!(so.params == p), "opt does not store params");
    const uint64_t soSet = so.ApplyAfterSerialize(k, p2, b, true, 64, 320, 0xD1FF);
    Expect(soSet == 0xD100 && so.dynOffs[0] == 64, "opt partial reuses set");
    Expect(so.ClassifyPreSerialize(kView, p2, b, true) == Path::Miss, "opt still misses on view");
    Expect(so.ClassifyPreSerialize(kSamp, p2, b, true) == Path::Miss, "opt still misses on samp");

    // Fallback opt=0 after opt=1: storing again restores full sticky.
    so.storeParamsBindings = true;
    so.ApplyAfterSerialize(k, p, b, true, 0, 256, 0xD200);
    Expect(so.ClassifyPreSerialize(k, p, b, true) == Path::Full, "opt-off restores full");

    // Layout-identical bulk UBO still required for contents equivalence (covered by
    // scr_a120_desc_ubo_bulk_test); here ensure Parameters inequality is detected.
    Expect(!(p == p2), "params inequality");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a120_sticky_bookkeeping_test OK\n");
    return 0;
}
