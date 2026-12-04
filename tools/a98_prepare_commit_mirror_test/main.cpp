// A98: Prepare does not mirror; Commit mirrors.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    auto ar = NativeBP::PrepareWord(0x41001234u);
    if (g_gx.bp[0x41] != 0) return Fail("premature mirror");
    NativeBP::CommitReg(0x41, ar.newValue);
    if (g_gx.bp[0x41] != 0x1234 || NativeBP::Reg(0x41) != 0x1234) return Fail("commit");
    std::printf("scr_a98_prepare_commit_mirror_test OK\n");
    return 0;
}
