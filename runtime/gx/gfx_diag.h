#pragma once
// Live graphics bisect switches. With SCR_GFX_DIAG_KEYS=1, F5-F8 each turn one
// renderer cache or skip off (press again to turn it back on) and F9 logs every
// draw of the next three frames, so a rendering fault can be traced to one of
// them in a single run. The switches are header-only atomics so the display-list
// replay and its standalone test need nothing else to link.
#include <atomic>
#include <cstdint>

namespace GfxDiag
{
enum : uint32_t
{
    kDlMeshOff = 1u << 0,        // F5: display-list GPU mesh reuse (same as SCR_DL_MESH=0)
    kDlReplayOff = 1u << 1,      // F6: display-list IR replay (same as SCR_A177_DL_REPLAY=0)
    kBindCacheOff = 1u << 2,     // F7: Flush bind / constant / texture reuse (same as SCR_A3T_BIND_CACHE=0)
    kCalcWorldSkipOff = 1u << 3, // F8: static-model CalcWorld skip
};

inline std::atomic<uint32_t> g_off{ 0 };
// Frames for the renderer to log, taken by the GX thread at its next draw.
inline std::atomic<uint32_t> g_captureReq{ 0 };

inline bool Off(uint32_t bit) { return (g_off.load(std::memory_order_relaxed) & bit) != 0; }

// Window thread, on a key press (not auto-repeat). Returns true when the key was
// one of the diagnostic keys and SCR_GFX_DIAG_KEYS=1, so the game should not see it.
bool OnKeyDown(int vk);
}
