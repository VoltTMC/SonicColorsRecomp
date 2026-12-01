#include "native_shader_parameters.h"

#include "gx/shadergen.h"

#include <cstddef>

namespace NativeShader
{
namespace
{
ParamStats s_stats{};

template <typename T, size_t N>
void CopyArray(T (&dst)[N], const T (&src)[N])
{
    std::memcpy(dst, src, sizeof(dst));
}

template <typename T, size_t A, size_t B>
void CopyArray2(T (&dst)[A][B], const T (&src)[A][B])
{
    std::memcpy(dst, src, sizeof(dst));
}
} // namespace

const ParamStats& GetParamStats() { return s_stats; }

void ResetParamStats() { s_stats = {}; }

bool Parameters::operator==(const Parameters& o) const
{
    return schemaVersion == o.schemaVersion &&
           std::memcmp(&vertex, &o.vertex, sizeof(vertex)) == 0 &&
           std::memcmp(&fragment, &o.fragment, sizeof(fragment)) == 0;
}

Parameters FromLegacyConstants(const VSConstants& vs, const PSConstants& ps)
{
    Parameters p{};
    p.schemaVersion = 1;
    CopyArray2(p.vertex.projection, vs.proj);
    CopyArray(p.vertex.depthScale, vs.depth);
    CopyArray2(p.vertex.channelMaterials, vs.materials);
    CopyArray(p.vertex.pixelOffset, vs.pixelOffset);

    CopyArray2(p.fragment.tevColors, ps.colors);
    CopyArray2(p.fragment.tevKonst, ps.konst);
    CopyArray(p.fragment.alphaRef, ps.alphaRef);
    CopyArray2(p.fragment.textureSize, ps.texDim);
    CopyArray2(p.fragment.indTexScale, ps.indTexScale);
    CopyArray2(p.fragment.indTexMatrix, ps.indTexMtx);
    CopyArray2(p.fragment.zTextureBias, ps.zBias);
    CopyArray(p.fragment.fogParamF, ps.fogF);
    CopyArray(p.fragment.fogParamI, ps.fogI);
    CopyArray(p.fragment.fogColor, ps.fogColor);
    CopyArray2(p.fragment.fogRange, ps.fogRange);
    CopyArray(p.fragment.depthParams, ps.depthParams);
    s_stats.translations++;
    return p;
}

void ToLegacyConstants(const Parameters& p, VSConstants& vs, PSConstants& ps)
{
    std::memset(&vs, 0, sizeof(vs));
    std::memset(&ps, 0, sizeof(ps));
    CopyArray2(vs.proj, p.vertex.projection);
    CopyArray(vs.depth, p.vertex.depthScale);
    CopyArray2(vs.materials, p.vertex.channelMaterials);
    CopyArray(vs.pixelOffset, p.vertex.pixelOffset);

    CopyArray2(ps.colors, p.fragment.tevColors);
    CopyArray2(ps.konst, p.fragment.tevKonst);
    CopyArray(ps.alphaRef, p.fragment.alphaRef);
    CopyArray2(ps.texDim, p.fragment.textureSize);
    CopyArray2(ps.indTexScale, p.fragment.indTexScale);
    CopyArray2(ps.indTexMtx, p.fragment.indTexMatrix);
    CopyArray2(ps.zBias, p.fragment.zTextureBias);
    CopyArray(ps.fogF, p.fragment.fogParamF);
    CopyArray(ps.fogI, p.fragment.fogParamI);
    CopyArray(ps.fogColor, p.fragment.fogColor);
    CopyArray2(ps.fogRange, p.fragment.fogRange);
    CopyArray(ps.depthParams, p.fragment.depthParams);
}

void SerializeVertex(const VertexParams& in, GpuVertexUbo& out)
{
    std::memset(&out, 0, sizeof(out));
    CopyArray2(out.proj, in.projection);
    CopyArray(out.depthp, in.depthScale);
    CopyArray2(out.materials, in.channelMaterials);
    CopyArray(out.pixelOffset, in.pixelOffset);
    s_stats.serializeVs++;
}

void SerializeFragment(const FragmentParams& in, GpuFragmentUbo& out)
{
    std::memset(&out, 0, sizeof(out));
    CopyArray2(out.colors, in.tevColors);
    CopyArray2(out.konst, in.tevKonst);
    CopyArray(out.alphaRef, in.alphaRef);
    CopyArray2(out.texDim, in.textureSize);
    CopyArray2(out.indScale, in.indTexScale);
    CopyArray2(out.indMtx, in.indTexMatrix);
    CopyArray2(out.zBias, in.zTextureBias);
    CopyArray(out.fogF, in.fogParamF);
    CopyArray(out.fogI, in.fogParamI);
    CopyArray(out.fogColor, in.fogColor);
    CopyArray2(out.fogRange, in.fogRange);
    CopyArray(out.depthParams, in.depthParams);
    s_stats.serializePs++;
}

bool ValidateGpuLayouts()
{
    s_stats.layoutChecks++;
    // Documented contract vs legacy VSConstants/PSConstants (same bytes as GLSL UBOs).
    const bool ok =
        sizeof(GpuVertexUbo) == sizeof(VSConstants) && sizeof(GpuFragmentUbo) == sizeof(PSConstants) &&
        offsetof(GpuVertexUbo, proj) == offsetof(VSConstants, proj) &&
        offsetof(GpuVertexUbo, depthp) == offsetof(VSConstants, depth) &&
        offsetof(GpuVertexUbo, materials) == offsetof(VSConstants, materials) &&
        offsetof(GpuVertexUbo, pixelOffset) == offsetof(VSConstants, pixelOffset) &&
        offsetof(GpuFragmentUbo, colors) == offsetof(PSConstants, colors) &&
        offsetof(GpuFragmentUbo, konst) == offsetof(PSConstants, konst) &&
        offsetof(GpuFragmentUbo, alphaRef) == offsetof(PSConstants, alphaRef) &&
        offsetof(GpuFragmentUbo, texDim) == offsetof(PSConstants, texDim) &&
        offsetof(GpuFragmentUbo, indScale) == offsetof(PSConstants, indTexScale) &&
        offsetof(GpuFragmentUbo, indMtx) == offsetof(PSConstants, indTexMtx) &&
        offsetof(GpuFragmentUbo, zBias) == offsetof(PSConstants, zBias) &&
        offsetof(GpuFragmentUbo, fogF) == offsetof(PSConstants, fogF) &&
        offsetof(GpuFragmentUbo, fogI) == offsetof(PSConstants, fogI) &&
        offsetof(GpuFragmentUbo, fogColor) == offsetof(PSConstants, fogColor) &&
        offsetof(GpuFragmentUbo, fogRange) == offsetof(PSConstants, fogRange) &&
        offsetof(GpuFragmentUbo, depthParams) == offsetof(PSConstants, depthParams);
    if (!ok) s_stats.layoutFails++;
    return ok;
}

} // namespace NativeShader
