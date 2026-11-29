// A5o: sticky shader/pipeline reuse + geometry copy size/opt model.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct PipeKey
{
    uint8_t topo = 0, cull = 0, depthWrite = 1, depthTest = 1, depthCompare = 3;
    uint8_t colorWriteMask = 0xF;
    uint8_t hasDestAlpha = 0;
    uint16_t blendMode = 0;
    uint64_t vsHash = 0, psHash = 0;
    bool operator==(const PipeKey& o) const
    {
        return topo == o.topo && cull == o.cull && depthWrite == o.depthWrite && depthTest == o.depthTest &&
               depthCompare == o.depthCompare && colorWriteMask == o.colorWriteMask &&
               hasDestAlpha == o.hasDestAlpha && blendMode == o.blendMode && vsHash == o.vsHash &&
               psHash == o.psHash;
    }
};

struct PipeKeyHash
{
    size_t operator()(const PipeKey& k) const
    {
        return (size_t)k.vsHash ^ (size_t)k.psHash ^ k.blendMode ^ k.topo;
    }
};

static uint64_t HashKeyBytes(const void* p, size_t n)
{
    const uint8_t* b = static_cast<const uint8_t*>(p);
    uint64_t h = 14695981039346656037ull;
    const uint64_t prime = 1099511628211ull;
    size_t i = 0;
    for (; i + 8 <= n; i += 8)
    {
        uint64_t v;
        memcpy(&v, b + i, 8);
        for (int j = 0; j < 8; j++)
        {
            h ^= (uint8_t)(v >> (8 * j));
            h *= prime;
        }
    }
    for (; i < n; i++)
    {
        h ^= b[i];
        h *= prime;
    }
    return h;
}

static void CopyGeomBytes(void* dst, const void* src, size_t n, bool opt)
{
    if (!opt || n < 256)
    {
        memcpy(dst, src, n);
        return;
    }
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    for (; i + 32 <= n; i += 32)
    {
        uint64_t a, b, c, e;
        memcpy(&a, s + i, 8);
        memcpy(&b, s + i + 8, 8);
        memcpy(&c, s + i + 16, 8);
        memcpy(&e, s + i + 24, 8);
        memcpy(d + i, &a, 8);
        memcpy(d + i + 8, &b, 8);
        memcpy(d + i + 16, &c, 8);
        memcpy(d + i + 24, &e, 8);
    }
    if (i < n) memcpy(d + i, s + i, n - i);
}

struct Model
{
    bool shOpt = false;
    bool copyOpt = false;
    std::unordered_map<uint64_t, int> vsMods;
    std::unordered_map<uint64_t, int> fsMods;
    std::unordered_map<PipeKey, int, PipeKeyHash> pipes;
    int nextMod = 1, nextPipe = 1;
    uint64_t stickyVs = 0, stickyPs = 0;
    int stickyVsMod = 0, stickyFsMod = 0;
    bool stickySh = false;
    PipeKey stickyPk{};
    int stickyPipe = 0;
    bool stickyPipeOk = false;
    uint64_t shStickHit = 0, shStickMiss = 0, pipeStickHit = 0, pipeStickMiss = 0;
    uint64_t pipeHits = 0, pipeMisses = 0;
    std::vector<uint8_t> vb, ib;
    size_t vbPos = 0, ibPos = 0;

    void Invalidate()
    {
        stickySh = false;
        stickyPipeOk = false;
    }

    bool Draw(const uint8_t* vsKey, size_t vsN, const uint8_t* psKey, size_t psN, PipeKey pk,
              const void* verts, size_t vbytes, const void* inds, size_t ibytes)
    {
        const uint64_t vh = HashKeyBytes(vsKey, vsN);
        const uint64_t ph = HashKeyBytes(psKey, psN);
        int vsMod = 0, fsMod = 0;
        if (shOpt && stickySh && vh == stickyVs && ph == stickyPs)
        {
            vsMod = stickyVsMod;
            fsMod = stickyFsMod;
            shStickHit++;
        }
        else
        {
            if (shOpt) shStickMiss++;
            auto vit = vsMods.find(vh);
            if (vit == vsMods.end())
            {
                vsMods[vh] = nextMod++;
                vit = vsMods.find(vh);
            }
            auto fit = fsMods.find(ph);
            if (fit == fsMods.end())
            {
                fsMods[ph] = nextMod++;
                fit = fsMods.find(ph);
            }
            vsMod = vit->second;
            fsMod = fit->second;
            if (shOpt)
            {
                stickyVs = vh;
                stickyPs = ph;
                stickyVsMod = vsMod;
                stickyFsMod = fsMod;
                stickySh = true;
            }
        }
        pk.vsHash = vh;
        pk.psHash = ph;
        int pipe = 0;
        if (shOpt && stickyPipeOk && pk == stickyPk)
        {
            pipe = stickyPipe;
            pipeStickHit++;
            pipeHits++;
        }
        else
        {
            if (shOpt) pipeStickMiss++;
            auto it = pipes.find(pk);
            if (it == pipes.end())
            {
                pipes[pk] = nextPipe++;
                it = pipes.find(pk);
                pipeMisses++;
            }
            else
                pipeHits++;
            pipe = it->second;
            if (shOpt)
            {
                stickyPk = pk;
                stickyPipe = pipe;
                stickyPipeOk = true;
            }
        }
        (void)vsMod;
        (void)fsMod;
        (void)pipe;
        if (vbPos + vbytes > vb.size() || ibPos + ibytes > ib.size()) return false;
        CopyGeomBytes(vb.data() + vbPos, verts, vbytes, copyOpt);
        CopyGeomBytes(ib.data() + ibPos, inds, ibytes, copyOpt);
        // Source mutation after copy must not affect destination.
        vbPos += vbytes;
        ibPos += ibytes;
        return true;
    }
};

int main()
{
    uint8_t vsA[32], vsB[32], psA[64], psB[64];
    memset(vsA, 1, sizeof(vsA));
    memset(vsB, 2, sizeof(vsB));
    memset(psA, 3, sizeof(psA));
    memset(psB, 4, sizeof(psB));
    // Hash identity: word-load path matches byte path for same bytes
    {
        uint8_t buf[17];
        for (int i = 0; i < 17; i++)
            buf[i] = (uint8_t)(i * 17 + 3);
        uint64_t h = HashKeyBytes(buf, 17);
        uint64_t h2 = 14695981039346656037ull;
        for (int i = 0; i < 17; i++)
        {
            h2 ^= buf[i];
            h2 *= 1099511628211ull;
        }
        if (h != h2) return Fail("hash fingerprint mismatch");
    }

    // Identical keys → sticky hit; different keys → miss and distinct pipes
    {
        Model m;
        m.shOpt = true;
        m.vb.assign(1 << 20, 0);
        m.ib.assign(1 << 20, 0);
        std::vector<uint8_t> verts(128, 9), inds(64, 1);
        PipeKey pk{};
        pk.topo = 0;
        pk.blendMode = 1;
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk, verts.data(), verts.size(), inds.data(),
                    inds.size()))
            return Fail("draw1");
        if (m.shStickMiss != 1 || m.pipeStickMiss != 1) return Fail("first miss");
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk, verts.data(), verts.size(), inds.data(),
                    inds.size()))
            return Fail("draw2");
        if (m.shStickHit != 1 || m.pipeStickHit != 1) return Fail("sticky hit");
        if (m.pipes.size() != 1) return Fail("pipe reuse");
        pk.blendMode = 2;
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk, verts.data(), verts.size(), inds.data(),
                    inds.size()))
            return Fail("draw3");
        if (m.pipes.size() != 2) return Fail("distinct blend pipes");
        if (!m.Draw(vsB, sizeof(vsB), psB, sizeof(psB), pk, verts.data(), verts.size(), inds.data(),
                    inds.size()))
            return Fail("draw4");
        if (m.vsMods.size() < 2 || m.fsMods.size() < 2) return Fail("distinct shader mods");
        m.Invalidate();
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk, verts.data(), verts.size(), inds.data(),
                    inds.size()))
            return Fail("after invalidate");
        if (m.shStickMiss < 2) return Fail("invalidate must miss sticky");
    }

    // Opt off: no sticky counters; still correct pipes
    {
        Model m;
        m.shOpt = false;
        m.vb.assign(4096, 0);
        m.ib.assign(4096, 0);
        std::vector<uint8_t> verts(64, 5), inds(32, 2);
        PipeKey pk{};
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk, verts.data(), 64, inds.data(), 32))
            return Fail("legacy draw");
        if (m.shStickHit || m.pipeStickHit) return Fail("legacy sticky");
        if (m.pipes.size() != 1) return Fail("legacy pipe");
    }

    // Geometry: large copy opt matches memcpy; source mutation isolated
    {
        std::vector<uint8_t> src(1024), dst0(1024), dst1(1024);
        for (size_t i = 0; i < src.size(); i++)
            src[i] = (uint8_t)(i * 3);
        CopyGeomBytes(dst0.data(), src.data(), src.size(), false);
        CopyGeomBytes(dst1.data(), src.data(), src.size(), true);
        if (memcmp(dst0.data(), dst1.data(), src.size()) != 0) return Fail("copy opt mismatch");
        src[0] = 0xFF;
        if (dst1[0] == 0xFF) return Fail("destination aliased source");
    }

    // Alignment / ring limit
    {
        Model m;
        m.copyOpt = true;
        m.vb.assign(512, 0);
        m.ib.assign(512, 0);
        std::vector<uint8_t> verts(400, 7), inds(100, 8);
        PipeKey pk{};
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk, verts.data(), 400, inds.data(), 100))
            return Fail("fit draw");
        if (m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk, verts.data(), 400, inds.data(), 100))
            return Fail("must reject overflow");
        if (memcmp(m.vb.data(), verts.data(), 400) != 0) return Fail("vb bytes");
        if (memcmp(m.ib.data(), inds.data(), 100) != 0) return Fail("ib bytes");
    }

    // Different pipeline keys must not collapse
    {
        Model m;
        m.shOpt = true;
        m.vb.assign(2048, 0);
        m.ib.assign(2048, 0);
        uint8_t v[16]{}, p[16]{};
        std::vector<uint8_t> verts(16, 1), inds(16, 1);
        PipeKey a{}, b{};
        a.depthTest = 1;
        b.depthTest = 0;
        if (!m.Draw(v, 16, p, 16, a, verts.data(), 16, inds.data(), 16)) return Fail("pk a");
        if (!m.Draw(v, 16, p, 16, b, verts.data(), 16, inds.data(), 16)) return Fail("pk b");
        if (m.pipes.size() != 2) return Fail("depth keys must differ");
    }

    std::printf("scr_a5o_vulkan_shader_geometry_test: ok\n");
    return 0;
}
