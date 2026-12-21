#include "native_shader_parameters.h"

#include "gx/shadergen.h"

#include <cstddef>
#include <cstring>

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

void FromLegacyConstantsInto(const VSConstants& vs, const PSConstants& ps, Parameters& out,
                             bool bulkLayout)
{
    // A118 bulk: vertex+fragment are fully overwritten — skip Parameters{} zero of 744 B.
    if (bulkLayout)
    {
        static_assert(sizeof(out.vertex) == sizeof(VSConstants), "VertexParams↔VSConstants");
        static_assert(sizeof(out.fragment) == sizeof(PSConstants), "FragmentParams↔PSConstants");
        static_assert(offsetof(VertexParams, projection) == offsetof(VSConstants, proj), "proj");
        static_assert(offsetof(VertexParams, depthScale) == offsetof(VSConstants, depth), "depth");
        static_assert(offsetof(VertexParams, channelMaterials) == offsetof(VSConstants, materials),
                      "materials");
        static_assert(offsetof(VertexParams, pixelOffset) == offsetof(VSConstants, pixelOffset),
                      "pixelOffset");
        static_assert(offsetof(FragmentParams, tevColors) == offsetof(PSConstants, colors), "colors");
        static_assert(offsetof(FragmentParams, fogParamF) == offsetof(PSConstants, fogF), "fogF");
        static_assert(offsetof(FragmentParams, depthParams) == offsetof(PSConstants, depthParams),
                      "depthParams");
        out.schemaVersion = 1;
        std::memset(out._pad0, 0, sizeof(out._pad0));
        std::memcpy(&out.vertex, &vs, sizeof(out.vertex));
        std::memcpy(&out.fragment, &ps, sizeof(out.fragment));
    }
    else
    {
        out = {};
        out.schemaVersion = 1;
        CopyArray2(out.vertex.projection, vs.proj);
        CopyArray(out.vertex.depthScale, vs.depth);
        CopyArray2(out.vertex.channelMaterials, vs.materials);
        CopyArray(out.vertex.pixelOffset, vs.pixelOffset);

        CopyArray2(out.fragment.tevColors, ps.colors);
        CopyArray2(out.fragment.tevKonst, ps.konst);
        CopyArray(out.fragment.alphaRef, ps.alphaRef);
        CopyArray2(out.fragment.textureSize, ps.texDim);
        CopyArray2(out.fragment.indTexScale, ps.indTexScale);
        CopyArray2(out.fragment.indTexMatrix, ps.indTexMtx);
        CopyArray2(out.fragment.zTextureBias, ps.zBias);
        CopyArray(out.fragment.fogParamF, ps.fogF);
        CopyArray(out.fragment.fogParamI, ps.fogI);
        CopyArray(out.fragment.fogColor, ps.fogColor);
        CopyArray2(out.fragment.fogRange, ps.fogRange);
        CopyArray(out.fragment.depthParams, ps.depthParams);
        CopyArray(out.fragment.tint, ps.tint);
    }
    s_stats.translations++;
}

Parameters FromLegacyConstants(const VSConstants& vs, const PSConstants& ps)
{
    Parameters p{};
    FromLegacyConstantsInto(vs, ps, p, false);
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
    CopyArray(ps.tint, p.fragment.tint);
}

void SerializeVertexInto(const VertexParams& in, GpuVertexUbo& out, bool bulkLayout)
{
    if (bulkLayout)
    {
        static_assert(sizeof(out) == sizeof(in), "GpuVertexUbo↔VertexParams");
        static_assert(offsetof(GpuVertexUbo, proj) == offsetof(VertexParams, projection), "proj");
        static_assert(offsetof(GpuVertexUbo, depthp) == offsetof(VertexParams, depthScale), "depth");
        static_assert(offsetof(GpuVertexUbo, materials) == offsetof(VertexParams, channelMaterials),
                      "materials");
        static_assert(offsetof(GpuVertexUbo, pixelOffset) == offsetof(VertexParams, pixelOffset),
                      "pixelOffset");
        std::memcpy(&out, &in, sizeof(out));
    }
    else
    {
        std::memset(&out, 0, sizeof(out));
        CopyArray2(out.proj, in.projection);
        CopyArray(out.depthp, in.depthScale);
        CopyArray2(out.materials, in.channelMaterials);
        CopyArray(out.pixelOffset, in.pixelOffset);
    }
    s_stats.serializeVs++;
}

void SerializeFragmentInto(const FragmentParams& in, GpuFragmentUbo& out, bool bulkLayout)
{
    if (bulkLayout)
    {
        static_assert(sizeof(out) == sizeof(in), "GpuFragmentUbo↔FragmentParams");
        static_assert(offsetof(GpuFragmentUbo, colors) == offsetof(FragmentParams, tevColors), "colors");
        static_assert(offsetof(GpuFragmentUbo, fogF) == offsetof(FragmentParams, fogParamF), "fogF");
        static_assert(offsetof(GpuFragmentUbo, depthParams) == offsetof(FragmentParams, depthParams),
                      "depthParams");
        std::memcpy(&out, &in, sizeof(out));
    }
    else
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
        CopyArray(out.tint, in.tint);
    }
    s_stats.serializePs++;
}

void SerializeVertex(const VertexParams& in, GpuVertexUbo& out)
{
    SerializeVertexInto(in, out, false);
}

void SerializeFragment(const FragmentParams& in, GpuFragmentUbo& out)
{
    SerializeFragmentInto(in, out, false);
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
