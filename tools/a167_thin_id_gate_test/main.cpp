// A167: thin Flush candidate without sticky prep; mat/pipe/tex gens gate reuse.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

static bool Candidate(bool texPartial) { return !texPartial; }

// A168: tex gen is not part of id — ThinTexKeyMatches covers maps.
static bool ThinIdOk(bool valid, uint64_t lastMat, uint64_t lastPipe, uint64_t mat, uint64_t pipe)
{
    return valid && mat == lastMat && pipe == lastPipe;
}

static bool ThinEligible(bool enabled, bool candidate, bool idOk, bool keysOk, bool texOk,
                         bool sealed)
{
    return enabled && candidate && idOk && keysOk && texOk && sealed;
}

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    // A167: sticky prep no longer required — only tex-partial blocks candidate.
    if (!Candidate(false)) return Fail("non-partial candidate");
    if (Candidate(true)) return Fail("tex partial blocked");

    if (!ThinIdOk(true, 1, 2, 1, 2)) return Fail("id hit");
    if (ThinIdOk(true, 1, 2, 1, 9)) return Fail("pipe gen miss");
    if (ThinIdOk(true, 1, 2, 4, 2)) return Fail("mat gen miss");
    if (ThinIdOk(false, 1, 2, 1, 2)) return Fail("cold id");

    // Scissor-only prep miss: gens match → thin.
    if (!ThinEligible(true, Candidate(false), ThinIdOk(true, 1, 2, 1, 2), true, true, true))
        return Fail("scissor-only thin");
    // Blend/Z pipe gen bump → full.
    if (ThinEligible(true, Candidate(false), ThinIdOk(true, 1, 2, 1, 8), true, true, true))
        return Fail("pipe bump full");
    // A168: tex-gen bump with matching ThinTexKeyMatches still thin.
    if (!ThinEligible(true, Candidate(false), ThinIdOk(true, 1, 2, 1, 2), true, true, true))
        return Fail("tex-gen bump still thin");

    std::printf("scr_a167_thin_id_gate_test OK\n");
    return 0;
}
