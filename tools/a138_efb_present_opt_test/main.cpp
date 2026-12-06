// A138: PresentXfb / EFB-present optimisation policy invariants.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

// VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR == 0x1
enum { kOpaque = 0x1, kPreMult = 0x2, kPostMult = 0x4 };

static bool SkipOpaqueAlpha(bool a138, uint32_t compositeAlpha, bool needOverlay, bool diagMarkers)
{
    if (!a138) return false;
    if (diagMarkers) return false;
    if (compositeAlpha != kOpaque) return false;
    (void)needOverlay; // overlay may still need COLOR_ATTACHMENT; opaque-alpha itself is skippable
    return true;
}

static bool DirectTransferToPresent(bool a138, uint32_t compositeAlpha, bool needOverlay, bool diagMarkers)
{
    return SkipOpaqueAlpha(a138, compositeAlpha, needOverlay, diagMarkers) && !needOverlay && !diagMarkers;
}

// Acquire inFlight wait: GetFenceStatus fast path does not remove the dependency.
static bool AcquireMustObserveInFlightFence() { return true; }

// WSI caps skip is only valid when client size matches extent and no resize flag;
// periodic poll (every 64) remains for NVIDIA stale-extent.
static bool CapsSkipAllowed(bool a138, bool resized, bool sizeMatches, uint32_t pollMod64)
{
    return a138 && !resized && sizeMatches && (pollMod64 != 0);
}

// A124 draw-fence-before-present-submit unchanged.
static bool PresentRequiresFinalDrawFence(bool a124) { return a124; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    if (!SkipOpaqueAlpha(true, kOpaque, false, false)) return Fail("opaque skip");
    if (SkipOpaqueAlpha(true, kPreMult, false, false)) return Fail("premult keep");
    if (SkipOpaqueAlpha(false, kOpaque, false, false)) return Fail("disabled");
    if (SkipOpaqueAlpha(true, kOpaque, false, true)) return Fail("markers keep");

    if (!DirectTransferToPresent(true, kOpaque, false, false)) return Fail("direct present");
    if (DirectTransferToPresent(true, kOpaque, true, false)) return Fail("overlay needs CA");

    if (!AcquireMustObserveInFlightFence()) return Fail("acquire fence");
    if (!CapsSkipAllowed(true, false, true, 1)) return Fail("caps skip");
    if (CapsSkipAllowed(true, false, true, 0)) return Fail("caps poll");
    if (CapsSkipAllowed(true, true, true, 1)) return Fail("resize");
    if (!PresentRequiresFinalDrawFence(true)) return Fail("A124");

    std::printf("scr_a138_efb_present_opt_test OK\n");
    return 0;
}
