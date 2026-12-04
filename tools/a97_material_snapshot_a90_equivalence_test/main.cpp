// A97: NativeBP FillMaterialBpFields ≡ A90-style decode from same regs.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
#include <cstring>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
static void Oracle(NativeShader::MaterialSnapshot& snap) {
    auto BP = [](uint32_t r) { return NativeBP::Reg(r); };
    memset(&snap, 0, sizeof(snap));
    snap.schemaVersion = 1;
    uint32_t gen = BP(0x00);
    snap.numTexGens = gen & 15;
    snap.numColorChans = (gen >> 4) & 7;
    snap.psNumTexGens = gen & 15;
    snap.numTevStages = ((gen >> 10) & 15) + 1;
    snap.numIndStages = (gen >> 16) & 7;
    for (uint32_t i = 0; i < snap.numTevStages; i++) {
        snap.colorComb[i] = BP(0xC0 + 2 * i) & 0xFFFFFF;
        snap.alphaComb[i] = BP(0xC1 + 2 * i) & 0xFFFFFF;
        snap.tevInd[i] = BP(0x10 + i) & 0x1FFFFF;
    }
    for (uint32_t i = 0; i < 8; i++) {
        snap.tevOrder[i] = (i * 2 < snap.numTevStages) ? BP(0x28 + i) & 0xFFFFFF : 0;
        snap.ksel[i] = BP(0xF6 + i) & 0xFFFFFF;
    }
    snap.indOrder = snap.numIndStages ? BP(0x27) & 0xFFFFFF : 0;
    uint32_t af = BP(0xF3);
    snap.alphaFunc = ((af >> 16) & 7) | (((af >> 19) & 7) << 3) | (((af >> 22) & 3) << 6);
    snap.zTexType = (BP(0xF5) & 3) | (((BP(0xF5) >> 2) & 3) << 2);
    uint32_t fogc = BP(0xF1);
    uint32_t fsel = (fogc >> 21) & 7;
    snap.fogType = fsel | (((fogc >> 20) & 1) << 3) | (((BP(0xE8) >> 10) & 1) << 4);
    if (fsel < 2) snap.fogType = 0;
    snap.pixelFormat = BP(0x43) & 7;
    snap.dstAlphaEnable = (BP(0x42) >> 8) & 1;
    bool zEnable = BP(0x40) & 1;
    snap.perPixelDepth = ((snap.zTexType >> 2) & 3) != 0 && zEnable ? 1 : 0;
}
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0x0000040Au | (1u << 10) | (1u << 16));
    NativeBP::ApplyWord(0xC00000FFu); NativeBP::ApplyWord(0xC10000AAu);
    NativeBP::ApplyWord(0xC20000BBu); NativeBP::ApplyWord(0xC30000CCu);
    NativeBP::ApplyWord(0x28000041u); NativeBP::ApplyWord(0xF6000011u);
    NativeBP::ApplyWord(0x27009999u); NativeBP::ApplyWord(0x10000007u);
    NativeBP::ApplyWord(0xF3000000u | (4u << 16) | (6u << 19));
    NativeBP::ApplyWord(0xF5000005u); NativeBP::ApplyWord(0xF1000000u | (4u << 21));
    NativeBP::ApplyWord(0x43000001u); NativeBP::ApplyWord(0x42000100u);
    NativeBP::ApplyWord(0x40000001u);
    NativeShader::MaterialSnapshot native{}, oracle{};
    NativeBP::FillMaterialBpFields(native);
    Oracle(oracle);
    // Compare BP-derived fields (ignore sealed/components/XF).
    if (native.numTexGens != oracle.numTexGens || native.numTevStages != oracle.numTevStages)
        return Fail("counts");
    if (native.colorComb[0] != oracle.colorComb[0] || native.alphaComb[1] != oracle.alphaComb[1])
        return Fail("tev");
    if (native.alphaFunc != oracle.alphaFunc || native.fogType != oracle.fogType) return Fail("afog");
    if (native.pixelFormat != oracle.pixelFormat || native.perPixelDepth != oracle.perPixelDepth)
        return Fail("pix");
    std::printf("scr_a97_material_snapshot_a90_equivalence_test OK\n");
    return 0;
}
