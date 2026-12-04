// A98: PrepareWord leaves regs unchanged; CommitReg applies after Flush point.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0x00000001u); // texgens=1, cull=0
    if (NativeBP::GxCullBits() != 0) return Fail("init cull");
    // Prepare cull-all (bits 14..15 = 3) without commit.
    auto ar = NativeBP::PrepareWord(0x00000000u | (3u << 14) | 1u);
    if (ar.reg != 0 || !ar.changed) return Fail("prep");
    if (NativeBP::Reg(0) != 1) return Fail("regs still old");
    if (NativeBP::GxCullBits() != 0) return Fail("cull still old");
    if (g_gx.bp[0] != 1) return Fail("mirror old");
    // Simulated Flush observes old cull (pending draws safe).
    if (((NativeBP::Reg(0) >> 14) & 3) == 3) return Fail("flush saw new");
    NativeBP::CommitReg(0, ar.newValue);
    if (NativeBP::GxCullBits() != 3) return Fail("committed");
    if (g_gx.bp[0] != ar.newValue) return Fail("mirror new");
    std::printf("scr_a98_bp_flush_before_commit_test OK\n");
    return 0;
}
