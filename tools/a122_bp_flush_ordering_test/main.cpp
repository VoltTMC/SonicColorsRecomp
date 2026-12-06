#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// A84-style ordering: pending draws must observe prior BP; empty skip must not reorder.
struct Model
{
    uint32_t bpCull = 0; // GEN_MODE-ish
    uint32_t pending = 0;
    std::vector<uint32_t> sealedCull;
    uint32_t emptySkips = 0;
    uint32_t flushes = 0;
    bool skipOpt = true;

    void Draw(uint32_t n) { pending += n; }

    void Flush()
    {
        flushes++;
        if (!pending) return;
        sealedCull.push_back(bpCull);
        pending = 0;
    }

    void ApplyBp(uint32_t cull)
    {
        if (cull == bpCull) return; // ordinary identical nop
        if (pending || !skipOpt)
            Flush();
        else
            emptySkips++;
        bpCull = cull;
    }
};

int main()
{
    // Draw under cull=0, then BP cull-all, then another draw — first batch sealed at 0.
    {
        Model m;
        m.ApplyBp(1); // empty change → skip
        if (m.emptySkips != 1) return Fail("initial empty skip");
        m.ApplyBp(0); // empty change → skip; establish cull=0
        m.Draw(10);
        m.ApplyBp(7); // cull-all — must flush pending under 0
        if (m.sealedCull.size() != 1 || m.sealedCull[0] != 0) return Fail("seal under old cull");
        m.Draw(4);
        m.Flush();
        if (m.sealedCull.size() != 2 || m.sealedCull[1] != 7) return Fail("second under new cull");
    }

    // Empty BP stream: many skips, zero nonempty seals.
    {
        Model m;
        for (uint32_t i = 1; i <= 8; i++)
            m.ApplyBp(i);
        if (m.flushes != 0 || m.emptySkips != 8) return Fail("empty stream skips");
        if (!m.sealedCull.empty()) return Fail("no seals without draws");
    }

    // Opt-off never skips.
    {
        Model m;
        m.skipOpt = false;
        m.ApplyBp(1);
        m.ApplyBp(2);
        if (m.emptySkips != 0 || m.flushes != 2) return Fail("opt-off always flush");
    }

    std::printf("scr_a122_bp_flush_ordering_test OK\n");
    return 0;
}
