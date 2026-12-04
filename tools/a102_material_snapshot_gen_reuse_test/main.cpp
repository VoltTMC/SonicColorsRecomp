// A102: MaterialSnapshot reuse identity = NativeBP::Generation + XF RegGeneration + components.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include "../../runtime/render/native_transform.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

GXState g_gx;

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct Cache
{
    bool sealed = false;
    uint64_t bpGen = 0;
    uint64_t xfRegGen = 0;
    uint32_t components = 0xFFFFFFFFu;
    NativeShader::MaterialSnapshot snap{};
};

static bool ShouldReuse(const Cache& c, uint64_t bpGen, uint64_t xfRegGen, uint32_t components)
{
    return c.sealed && bpGen == c.bpGen && xfRegGen == c.xfRegGen && components == c.components;
}

int main()
{
    NativeBP::Reset();
    NativeTransform::ResetRegs();

    NativeBP::ApplyWord(0x0000040Au | (1u << 10));
    NativeBP::ApplyWord(0xC00000FFu);
    NativeBP::ApplyWord(0xC10000AAu);
    NativeBP::ApplyWord(0xF6000011u);

    Cache c{};
    c.bpGen = NativeBP::Generation();
    c.xfRegGen = NativeTransform::RegGeneration();
    c.components = 0xF;
    NativeBP::FillMaterialBpFields(c.snap);
    c.snap.components = c.components;
    c.snap.sealed = 1;
    c.sealed = true;

    if (!ShouldReuse(c, NativeBP::Generation(), NativeTransform::RegGeneration(), 0xF))
        return Fail("stable gens reuse");

    // Identical BP write must not bump generation → still reusable.
    const uint64_t beforeIdent = NativeBP::Generation();
    NativeBP::CommitReg(0xC0, 0xFF); // same value
    if (NativeBP::Generation() != beforeIdent) return Fail("ident write bumped gen");
    if (!ShouldReuse(c, NativeBP::Generation(), NativeTransform::RegGeneration(), 0xF))
        return Fail("ident write still reuse");

    // Changing TEV must bump NativeBP gen → miss.
    NativeBP::ApplyWord(0xC00000EEu);
    if (ShouldReuse(c, NativeBP::Generation(), NativeTransform::RegGeneration(), 0xF))
        return Fail("tev change must miss");

    // Refresh cache after rebuild.
    c.bpGen = NativeBP::Generation();
    NativeBP::FillMaterialBpFields(c.snap);
    c.snap.sealed = 1;

    // XF register change (material-facing) bumps RegGeneration.
    const uint64_t xfBefore = NativeTransform::RegGeneration();
    const uint32_t chan = 0x41u;
    if (!NativeTransform::WriteRegWords(0x1000u + (uint32_t)XF_COLOR0CNTRL, 1, &chan))
        return Fail("xf write");
    if (NativeTransform::RegGeneration() == xfBefore) return Fail("xf reg gen");
    if (ShouldReuse(c, NativeBP::Generation(), NativeTransform::RegGeneration(), 0xF))
        return Fail("xf change must miss");

    c.xfRegGen = NativeTransform::RegGeneration();
    if (!ShouldReuse(c, NativeBP::Generation(), NativeTransform::RegGeneration(), 0xF))
        return Fail("after xf refresh");
    if (ShouldReuse(c, NativeBP::Generation(), NativeTransform::RegGeneration(), 0xE))
        return Fail("components miss");

    // Reset invalidates via generation bump.
    const uint64_t g0 = NativeBP::Generation();
    NativeBP::Reset();
    if (NativeBP::Generation() == g0) return Fail("reset gen");
    if (ShouldReuse(c, NativeBP::Generation(), NativeTransform::RegGeneration(), 0xF))
        return Fail("reset must miss");

    c.sealed = false;
    if (ShouldReuse(c, c.bpGen, c.xfRegGen, c.components)) return Fail("unsealed");

    // Draw isolation: value copy — mutating live NativeBP after copy must not alter snap.
    NativeBP::Reset();
    NativeBP::ApplyWord(0x0000040Au | (1u << 10));
    NativeBP::ApplyWord(0xC0000011u);
    NativeShader::MaterialSnapshot drawA{};
    NativeBP::FillMaterialBpFields(drawA);
    const uint32_t a0 = drawA.colorComb[0];
    NativeBP::ApplyWord(0xC0000022u);
    NativeShader::MaterialSnapshot drawB{};
    NativeBP::FillMaterialBpFields(drawB);
    if (drawA.colorComb[0] != a0) return Fail("drawA mutated");
    if (drawB.colorComb[0] == a0) return Fail("drawB should differ");

    std::printf("scr_a102_material_snapshot_gen_reuse_test OK\n");
    return 0;
}
