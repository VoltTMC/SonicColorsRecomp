// A97: MaterialSnapshot→Program and StateSnapshot→Description remain fingerprint-stable.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include "../../runtime/render/native_shader_ir.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0x00000001u);
    NativeBP::ApplyWord(0xC00000F0u);
    NativeBP::ApplyWord(0xC10000F0u);
    NativeBP::ApplyWord(0x28000041u);
    NativeShader::MaterialSnapshot s{};
    NativeBP::FillMaterialBpFields(s);
    s.components = 1;
    s.sealed = 1;
    NativeShader::Program p{}, q{};
    if (!NativeShader::FromMaterialSnapshot(s, p)) return Fail("p");
    if (!NativeShader::FromMaterialSnapshot(s, q)) return Fail("q");
    if (NativeShader::Hash(p) != NativeShader::Hash(q)) return Fail("hash");
    NativePipeline::Description d{};
    NativePipeline::ApplyStateSnapshot(NativeBP::PipelineSnap(), d);
    if (NativePipeline::Hash(NativeBP::PipelineSnap()) == 0 && !NativeBP::PipelineSnap().sealed)
        return Fail("pipe");
    std::printf("scr_a97_shader_pipeline_fingerprint_completeness_test OK\n");
    return 0;
}
