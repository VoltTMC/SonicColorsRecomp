// A81: A5l sticky pipe/viewport/scissor must not skip binds across CB boundaries.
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

struct StickyBind
{
    bool opt = true;
    uint64_t boundPipe = 0;
    bool haveVp = false;
    bool haveSc = false;
    float vpX = 0;
    int scX = 0;
    uint64_t pipeBinds = 0;
    uint64_t vpBinds = 0;
    uint64_t scBinds = 0;
    uint64_t pipeSkip = 0;
    uint64_t vpSkip = 0;
    uint64_t scSkip = 0;

    void InvalidateOnNewCb()
    {
        boundPipe = 0;
        haveVp = false;
        haveSc = false;
    }

    void BindPipe(uint64_t pipe)
    {
        if (opt && boundPipe == pipe)
        {
            pipeSkip++;
            return;
        }
        boundPipe = pipe;
        pipeBinds++;
    }

    void BindVp(float x)
    {
        if (opt && haveVp && x == vpX)
        {
            vpSkip++;
            return;
        }
        vpX = x;
        haveVp = true;
        vpBinds++;
    }

    void BindSc(int x)
    {
        if (opt && haveSc && x == scX)
        {
            scSkip++;
            return;
        }
        scX = x;
        haveSc = true;
        scBinds++;
    }
};

int main()
{
    // Within one CB: identical pipe/vp/scissor may skip.
    {
        StickyBind s;
        s.BindPipe(7);
        s.BindVp(0.f);
        s.BindSc(0);
        s.BindPipe(7);
        s.BindVp(0.f);
        s.BindSc(0);
        Expect(s.pipeBinds == 1 && s.pipeSkip == 1, "in-CB pipe skip");
        Expect(s.vpBinds == 1 && s.vpSkip == 1, "in-CB vp skip");
        Expect(s.scBinds == 1 && s.scSkip == 1, "in-CB scissor skip");
    }

    // BUG model (pre-A81): sticky survives EndCommandBuffer → Present → new CB.
    // Identical first draw skips binds → undefined Vulkan dynamic state.
    {
        StickyBind buggy;
        buggy.BindPipe(11);
        buggy.BindVp(1.f);
        buggy.BindSc(16);
        // simulate EndCB / Present without invalidate
        buggy.BindPipe(11);
        buggy.BindVp(1.f);
        buggy.BindSc(16);
        Expect(buggy.pipeSkip == 1 && buggy.vpSkip == 1 && buggy.scSkip == 1,
               "pre-A81 would skip across CB (defect)");
    }

    // Fixed model: InvalidateStickyDesc on every new recording CB begin.
    {
        StickyBind fixed;
        fixed.BindPipe(11);
        fixed.BindVp(1.f);
        fixed.BindSc(16);
        fixed.InvalidateOnNewCb(); // EnsureFrameRecording / SoftSubmitContinue / Present
        fixed.BindPipe(11);
        fixed.BindVp(1.f);
        fixed.BindSc(16);
        Expect(fixed.pipeBinds == 2 && fixed.pipeSkip == 0, "rebind pipe after new CB");
        Expect(fixed.vpBinds == 2 && fixed.vpSkip == 0, "rebind vp after new CB");
        Expect(fixed.scBinds == 2 && fixed.scSkip == 0, "rebind scissor after new CB");
        // Second identical draw in the new CB may still skip.
        fixed.BindPipe(11);
        fixed.BindVp(1.f);
        fixed.BindSc(16);
        Expect(fixed.pipeSkip == 1 && fixed.vpSkip == 1 && fixed.scSkip == 1,
               "in-CB skip retained after fix");
    }

    // SoftSubmitContinue mid-frame: new CB must rebind even when values match.
    {
        StickyBind soft;
        soft.BindPipe(3);
        soft.BindVp(640.f);
        soft.InvalidateOnNewCb();
        soft.BindPipe(3);
        soft.BindVp(640.f);
        Expect(soft.pipeBinds == 2 && soft.vpBinds == 2, "soft-submit new CB rebinds");
    }

    // EFB-copy pass binds a different pipe + small scissor without updating sticky
    // (pre-A81). Next GX draw with matching sticky identity must not skip.
    {
        StickyBind s;
        s.BindPipe(0x51);
        s.BindVp(640.f);
        s.BindSc(0);
        // copy pass mutates GPU state; sticky tracker unaware until Invalidate
        // GPU now: pipe=copy, scissor=104×72. Sticky still 0x51 / full.
        Expect(s.pipeSkip == 0, "pre-copy baseline");
        // Without invalidate, identical GX draw would skip — defect.
        StickyBind buggy = s;
        buggy.BindPipe(0x51);
        buggy.BindSc(0);
        Expect(buggy.pipeSkip == 1 && buggy.scSkip == 1, "pre-A81 skip after silent copy bind");
        // Fixed: invalidate after copy recording.
        s.InvalidateOnNewCb();
        s.BindPipe(0x51);
        s.BindVp(640.f);
        s.BindSc(0);
        Expect(s.pipeBinds == 2 && s.scBinds == 2 && s.pipeSkip == 0, "rebind after EFB-copy invalidate");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a81_sticky_dynamic_state_correctness_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a81_sticky_dynamic_state_correctness_test: ok\n");
    return 0;
}
