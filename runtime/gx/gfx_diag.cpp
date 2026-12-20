#include "gfx_diag.h"

#include "../log.h"
#include "../ui/overlay.h"

#include <cstdlib>
#include <string>

namespace GfxDiag
{
namespace
{
bool KeysOn()
{
    static const bool on = [] {
        const char* e = std::getenv("SCR_GFX_DIAG_KEYS");
        const bool v = e && e[0] && e[0] != '0';
        if (v)
            LOG_INFO("gfx-diag: F5 DL mesh, F6 DL replay, F7 bind cache, F8 CalcWorld skip, "
                     "F9 capture 3 frames (SCR_GFX_DIAG_KEYS)");
        return v;
    }();
    return on;
}

std::string Describe(uint32_t off)
{
    auto st = [&](uint32_t bit) { return (off & bit) ? "OFF" : "on"; };
    return std::string("mesh ") + st(kDlMeshOff) + ", replay " + st(kDlReplayOff) + ", bind " +
           st(kBindCacheOff) + ", calcworld skip " + st(kCalcWorldSkipOff);
}
}   // namespace

bool OnKeyDown(int vk)
{
    // VK_F5..VK_F9 (0x74..0x78); the same codes on both platforms.
    if (vk < 0x74 || vk > 0x78 || !KeysOn()) return false;
    if (vk == 0x78)
    {
        g_captureReq.store(3, std::memory_order_relaxed);
        LOG_INFO("gfx-diag: capturing the next 3 frames to capture.txt (state: {})",
                 Describe(g_off.load(std::memory_order_relaxed)));
        Overlay_Toast("Graphics capture: next 3 frames -> capture.txt", 2500);
        return true;
    }
    static const uint32_t bits[4] = { kDlMeshOff, kDlReplayOff, kBindCacheOff, kCalcWorldSkipOff };
    const uint32_t off = g_off.fetch_xor(bits[vk - 0x74], std::memory_order_relaxed) ^ bits[vk - 0x74];
    const std::string msg = Describe(off);
    LOG_INFO("gfx-diag: {}", msg);
    Overlay_Toast(msg.c_str(), 3000);
    return true;
}
}
