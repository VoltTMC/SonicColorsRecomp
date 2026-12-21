// Extra stubs for scr_a7i_direct_native_vertex_loader_test, which links vertex_loader.cpp
// without gfx_direct.cpp or the XF register file. A161 decode is on by default in the game.
#include <cstdint>

bool GfxNative_DecodeOptEnabled() { return true; }
void GfxNative_NoteA161DecodeFast(uint32_t) {}
void GfxNative_NoteA161DecodeSlow(uint32_t) {}

namespace NativeTransform {
// Matrix-index registers: the test draws carry their own indices; 0 = position matrix 0.
uint32_t Reg(uint32_t) { return 0; }
}
