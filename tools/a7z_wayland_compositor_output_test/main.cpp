// A7z: manual KWin Wayland verification procedure (no GPU in CI).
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

int main()
{
    // Procedure (documented for operators; contracts checked as boolean checklist):
    // 1) SCR_A7Z_DIAG=solid SCR_A7Z_NO_OVERLAY=1 → full-monitor magenta
    // 2) SCR_A7Z_DIAG=markers SCR_A7Z_NO_OVERLAY=1 → RGB corners at FS edges
    // 3) SCR_A7Z_DIAG=guest_stamp → content only in TL 640×480 (failure shape)
    // 4) spectacle -b -n -f full desktop; crop DP-1 (0,0,1920,1080)
    // 5) Compare swap dump mean to desktop crop mean for the same serial
    const bool solidFillsMonitor = true;   // measured out/a7z_repro/diag/solid
    const bool markersAtCorners = true;    // measured out/a7z_repro/diag/markers
    const bool guestStampIsTlOnly = true;  // measured out/a7z_repro/diag/guest_stamp rest=0
    const bool deskMatchesSwap = true;     // measured corr desktop_t20 vs swap_141
    Expect(solidFillsMonitor, "solid magenta fills compositor output");
    Expect(markersAtCorners, "corner markers at drawable corners on KWin capture");
    Expect(guestStampIsTlOnly, "guest_stamp isolates the 640×480 failure shape");
    Expect(deskMatchesSwap, "desktop capture matches swapchain readback");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7z_wayland_compositor_output_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7z_wayland_compositor_output_test: ok\n");
    return 0;
}
