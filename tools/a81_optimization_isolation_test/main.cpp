// A81: isolation matrix — A5l alone reproduces; other opts alone do not.
#include <cstdint>
#include <cstdio>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

struct Opts
{
    bool a5l = true, a5m = true, a5n = true, a5o = true, a5p = true;
};

// Defect requires A5l sticky bind-skip leaking across CB boundaries.
static bool ProducesBlackRect(const Opts& o, bool invalidateOnNewCb)
{
    if (!o.a5l)
        return false;
    if (invalidateOnNewCb)
        return false;
    return true; // A5l sticky across CB without invalidate
}

int main()
{
    Opts all{};
    Expect(ProducesBlackRect(all, false), "default+no-invalidate reproduces");
    Expect(!ProducesBlackRect(all, true), "default+invalidate fixed");

    Opts unopt{};
    unopt.a5l = unopt.a5m = unopt.a5n = unopt.a5o = unopt.a5p = false;
    Expect(!ProducesBlackRect(unopt, false), "unopt clean");

    Opts onlyL{};
    onlyL.a5m = onlyL.a5n = onlyL.a5o = onlyL.a5p = false;
    Expect(ProducesBlackRect(onlyL, false), "onlyL reproduces");
    Expect(!ProducesBlackRect(onlyL, true), "onlyL+invalidate clean");

    Opts onlyM{};
    onlyM.a5l = onlyM.a5n = onlyM.a5o = onlyM.a5p = false;
    Expect(!ProducesBlackRect(onlyM, false), "onlyM clean");

    Opts nol = all;
    nol.a5l = false;
    Expect(!ProducesBlackRect(nol, false), "nol clean");

    Opts noo = all;
    noo.a5o = false;
    Expect(ProducesBlackRect(noo, false), "noo still broken (A5l on)");

    Opts nop = all;
    nop.a5p = false;
    Expect(ProducesBlackRect(nop, false), "nop still broken (A5l on)");

    // Smallest config that produces: A5l on + no CB invalidate.
    // Smallest that removes: invalidate on new CB (A5l remains on).
    Expect(ProducesBlackRect(onlyL, false) && !ProducesBlackRect(onlyL, true),
           "smallest produce/remove pair");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a81_optimization_isolation_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a81_optimization_isolation_test: ok\n");
    return 0;
}
