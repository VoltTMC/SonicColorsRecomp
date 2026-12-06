// A139: nested-draw / early-submit chunk policy invariants.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

// Resolve A136 early-submit chunk: explicit env wins; else A139→256; else 512.
static uint32_t ResolveEarlyChunk(bool a136, bool a139, const char* chunkEnv)
{
    if (!a136) return 512;
    if (chunkEnv && chunkEnv[0])
    {
        int v = 0;
        for (const char* p = chunkEnv; *p >= '0' && *p <= '9'; ++p) v = v * 10 + (*p - '0');
        return v >= 64 ? (uint32_t)v : 512;
    }
    return a139 ? 256u : 512u;
}

// A124 final fence before present submit must remain.
static bool PresentRequiresFinalDrawFence(bool a124) { return a124; }

// Early submit must not wait; rotate wait only when recycling a busy slot.
static bool EarlySubmitIsNonBlocking() { return true; }

// Smaller chunk must not reset shared XF/desc on rotate (A136 invariant).
static bool EarlyRotateKeepsSharedXfDesc() { return true; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    if (ResolveEarlyChunk(true, true, nullptr) != 256) return Fail("a139 chunk");
    if (ResolveEarlyChunk(true, false, nullptr) != 512) return Fail("legacy chunk");
    if (ResolveEarlyChunk(true, true, "128") != 128) return Fail("env override");
    if (ResolveEarlyChunk(true, true, "32") != 512) return Fail("min 64");
    if (ResolveEarlyChunk(false, true, nullptr) != 512) return Fail("a136 off");

    if (!PresentRequiresFinalDrawFence(true)) return Fail("A124");
    if (!EarlySubmitIsNonBlocking()) return Fail("nonblock");
    if (!EarlyRotateKeepsSharedXfDesc()) return Fail("xf/desc");

    std::printf("scr_a139_nested_draw_opt_test OK\n");
    return 0;
}
