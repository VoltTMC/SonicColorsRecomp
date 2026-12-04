// A97: ApplyWord mirrors; SyncFromMirror restores native from g_gx.bp.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0x41000099u);
    if (g_gx.bp[0x41] != 0x99) return Fail("mirror");
    g_gx.bp[0x41] = 0x55;
    NativeBP::SyncFromMirror();
    if (NativeBP::Reg(0x41) != 0x55) return Fail("sync");
    std::printf("scr_a97_compatibility_mirror_sync_test OK\n");
    return 0;
}
