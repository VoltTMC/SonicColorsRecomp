#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
#include <string>

GXState g_gx;
void Log_Write(int, const std::string&) {}


static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    NativeBP::Reset();

    const uint64_t g0 = NativeBP::Generation();
    const uint64_t m0 = NativeBP::MaterialGeneration();
    const uint64_t p0 = NativeBP::PipelineGeneration();

    // 0x42: only bit 8 feeds dstAlphaEnable. Changing other bits must not bump semantic gens.
    NativeBP::CommitReg(0x42, 0x000100);
    const uint64_t g1 = NativeBP::Generation();
    const uint64_t m1 = NativeBP::MaterialGeneration();
    if (!(g1 > g0 && m1 > m0)) return Fail("initial 0x42 semantic bump");
    NativeBP::CommitReg(0x42, 0x010100); // irrelevant bit 16 changed, bit 8 unchanged
    if (NativeBP::Reg(0x42) != 0x010100) return Fail("reg store kept");
    if (NativeBP::MaterialGeneration() != m1) return Fail("dst alpha irrelevant bits bumped mat gen");
    if (NativeBP::Generation() != g1) return Fail("irrelevant bits bumped global gen");
    if (NativeBP::PipelineGeneration() != p0) return Fail("0x42 touched pipeline gen");

    // 0x41: only low 16 feed pipeline snapshot.
    NativeBP::CommitReg(0x41, 0x00123456);
    const uint64_t p1 = NativeBP::PipelineGeneration();
    if (!(p1 > p0)) return Fail("pipeline bump");
    const uint64_t g2 = NativeBP::Generation();
    NativeBP::CommitReg(0x41, 0x44123456); // top 8 are discarded; preserve different irrelevant upper bits inside 24-bit word
    if (NativeBP::Reg(0x41) != 0x123456) return Fail("cmode reg store kept");
    if (NativeBP::PipelineGeneration() != p1) return Fail("cmode irrelevant bits bumped pipe gen");
    if (NativeBP::Generation() != g2) return Fail("cmode irrelevant bits bumped global gen");

    // 0x43: low 3 bits affect both material and pipeline.
    const uint64_t m2 = NativeBP::MaterialGeneration();
    const uint64_t p2 = NativeBP::PipelineGeneration();
    NativeBP::CommitReg(0x43, 0x00000002);
    if (!(NativeBP::MaterialGeneration() > m2 && NativeBP::PipelineGeneration() > p2))
        return Fail("pixel format bump");

    std::printf("scr_a103_semantic_fastpath_test OK\n");
    return 0;
}
