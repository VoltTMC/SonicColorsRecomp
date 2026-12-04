// A98: model GX_ApplyBpWord ordering — Flush predicate uses pre-commit cull.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
// Minimal model of ApplyBpWord ordering (no renderer).
static bool ModelApply(uint32_t word, uint32_t& flushCull, uint32_t& postCull) {
    auto ar = NativeBP::PrepareWord(word);
    if (ar.isMask || ar.reg >= 0x100) return false;
    const bool special = false;
    flushCull = NativeBP::GxCullBits();
    if (ar.changed || special) {
        // Flush would run here under flushCull
    }
    NativeBP::CommitReg(ar.reg, ar.newValue);
    postCull = NativeBP::GxCullBits();
    return true;
}
int main() {
    NativeBP::Reset();
    NativeBP::CommitReg(0, 0x1); // old
    uint32_t flushCull = 99, postCull = 99;
    if (!ModelApply(0x00000000u | (3u << 14) | 1u, flushCull, postCull)) return Fail("apply");
    if (flushCull != 0) return Fail("flush cull");
    if (postCull != 3) return Fail("post cull");
    std::printf("scr_a98_gen_mode_cull_pending_draw_order_test OK\n");
    return 0;
}
