// A120: bulk Gpu UBO serialize ≡ field-wise; layout contract; sticky identity notes.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_parameters.h"

#include <cstdio>
#include <cstring>
#include <string>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

int main()
{
    Expect(NativeShader::ValidateGpuLayouts(), "ValidateGpuLayouts");
    Expect(sizeof(NativeShader::VertexParams) == sizeof(NativeShader::GpuVertexUbo), "vs size");
    Expect(sizeof(NativeShader::FragmentParams) == sizeof(NativeShader::GpuFragmentUbo), "ps size");

    NativeShader::Parameters p{};
    p.schemaVersion = 1;
    p.vertex.projection[0][0] = 1.25f;
    p.vertex.depthScale[1] = 0.5f;
    p.vertex.channelMaterials[2][3] = 42;
    p.vertex.pixelOffset[0] = 0.1f;
    p.fragment.tevColors[0][0] = 7;
    p.fragment.fogParamF[2] = 3.0f;
    p.fragment.depthParams[1] = 9.0f;
    p.fragment.textureSize[3][0] = 64;

    NativeShader::GpuVertexUbo fieldVs{}, bulkVs{};
    NativeShader::GpuFragmentUbo fieldPs{}, bulkPs{};
    NativeShader::SerializeVertex(p.vertex, fieldVs);
    NativeShader::SerializeFragment(p.fragment, fieldPs);
    NativeShader::SerializeVertexInto(p.vertex, bulkVs, true);
    NativeShader::SerializeFragmentInto(p.fragment, bulkPs, true);
    Expect(std::memcmp(&fieldVs, &bulkVs, sizeof(fieldVs)) == 0, "bulk VS == field");
    Expect(std::memcmp(&fieldPs, &bulkPs, sizeof(fieldPs)) == 0, "bulk PS == field");

    // Direct Parameters → Gpu memcpy (execution path) matches Serialize.
    NativeShader::GpuVertexUbo directVs{};
    NativeShader::GpuFragmentUbo directPs{};
    std::memcpy(&directVs, &p.vertex, sizeof(directVs));
    std::memcpy(&directPs, &p.fragment, sizeof(directPs));
    Expect(std::memcmp(&fieldVs, &directVs, sizeof(fieldVs)) == 0, "direct VS");
    Expect(std::memcmp(&fieldPs, &directPs, sizeof(fieldPs)) == 0, "direct PS");

    // Changed fragment must not match previous bulk.
    p.fragment.tevColors[0][0] = 99;
    NativeShader::GpuFragmentUbo changed{};
    NativeShader::SerializeFragmentInto(p.fragment, changed, true);
    Expect(std::memcmp(&bulkPs, &changed, sizeof(changed)) != 0, "param change visible");

    // Legacy FromLegacy → Parameters → bulk serialize round-trip.
    VSConstants vs{};
    PSConstants ps{};
    vs.proj[1][1] = 2.0f;
    ps.colors[1][2] = 11;
    NativeShader::Parameters fromLegacy = NativeShader::FromLegacyConstants(vs, ps);
    NativeShader::GpuVertexUbo lv{}, lb{};
    NativeShader::SerializeVertex(fromLegacy.vertex, lv);
    NativeShader::SerializeVertexInto(fromLegacy.vertex, lb, true);
    Expect(std::memcmp(&lv, &lb, sizeof(lv)) == 0, "legacy path bulk");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a120_desc_ubo_bulk_test OK\n");
    return 0;
}
