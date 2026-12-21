#pragma once
// A7o — Host-native shader parameter blocks + explicit GPU UBO layouts.
//
// Compatibility boundary fills these from GX/XF/BP-derived VSConstants/PSConstants
// (or equivalent). Vulkan serializes GpuVertexUbo / GpuFragmentUbo into dynamic
// UBOs — it must not treat VSConstants/PSConstants or g_gx as authoritative.
//
// Gpu* layouts match existing GLSL VSConst / PSConst (std140-compatible packing
// already used by the runtime). Field-by-field serialization is tested.
#include <cstdint>
#include <cstring>

struct VSConstants;
struct PSConstants;

namespace NativeShader
{

// Host-facing vertex uniform values (semantic names; not GX register structs).
struct VertexParams
{
    float projection[4][4]{}; // row-major; matches GLSL layout(row_major) mat4
    float depthScale[4]{};    // far/2^24, zRange/2^24, flipX, flipY
    int32_t channelMaterials[4][4]{}; // amb0, amb1, mat0, mat1 (0..255)
    float pixelOffset[4]{};   // xy clip-space subpixel correction
};

// Host-facing fragment uniform values.
struct FragmentParams
{
    int32_t tevColors[4][4]{};
    int32_t tevKonst[4][4]{};
    int32_t alphaRef[4]{}; // ref0, ref1, dstAlpha
    int32_t textureSize[8][4]{};
    int32_t indTexScale[4][4]{};
    int32_t indTexMatrix[6][4]{};
    int32_t zTextureBias[2][4]{};
    float fogParamF[4]{};
    int32_t fogParamI[4]{};
    int32_t fogColor[4]{};
    float fogRange[3][4]{};
    float depthParams[4]{}; // farZ, zRange (24-bit units)
    float tint[4]{};        // netplay puppet tint (PSConstants::tint)
};

// Immutable per-draw parameter snapshot (not shader identity).
struct Parameters
{
    uint8_t schemaVersion = 1;
    uint8_t _pad0[7]{};
    VertexParams vertex{};
    FragmentParams fragment{};

    bool operator==(const Parameters& o) const;
    bool operator!=(const Parameters& o) const { return !(*this == o); }
};

// Exact GPU memory for binding=1 VSConst (160 bytes).
struct alignas(16) GpuVertexUbo
{
    float proj[4][4];
    float depthp[4];
    int32_t materials[4][4];
    float pixelOffset[4];
};

// Exact GPU memory for binding=2 PSConst (592 bytes).
struct alignas(16) GpuFragmentUbo
{
    int32_t colors[4][4];
    int32_t konst[4][4];
    int32_t alphaRef[4];
    int32_t texDim[8][4];
    int32_t indScale[4][4];
    int32_t indMtx[6][4];
    int32_t zBias[2][4];
    float fogF[4];
    int32_t fogI[4];
    int32_t fogColor[4];
    float fogRange[3][4];
    float depthParams[4];
    float tint[4];
};

static_assert(sizeof(GpuVertexUbo) == 160, "VSConst GPU size");
static_assert(sizeof(GpuFragmentUbo) == 592, "PSConst GPU size");
static_assert(alignof(GpuVertexUbo) == 16, "VSConst align");
static_assert(alignof(GpuFragmentUbo) == 16, "PSConst align");

struct ParamStats
{
    uint64_t translations = 0;
    uint64_t serializeVs = 0;
    uint64_t serializePs = 0;
    uint64_t layoutChecks = 0;
    uint64_t layoutFails = 0;
};

const ParamStats& GetParamStats();
void ResetParamStats();

// Boundary: copy legacy FillVS/FillPS output into host Parameters (byte-equivalent).
Parameters FromLegacyConstants(const VSConstants& vs, const PSConstants& ps);
// A118: write directly into an existing Parameters (avoids temporary return copy).
// bulkLayout=true uses two sizeof memcpys when VertexParams/FragmentParams match VS/PS layout.
void FromLegacyConstantsInto(const VSConstants& vs, const PSConstants& ps, Parameters& out,
                             bool bulkLayout = false);

// Round-trip helpers for tests / D3D adapters (not used by Vulkan upload).
void ToLegacyConstants(const Parameters& p, VSConstants& vs, PSConstants& ps);

void SerializeVertex(const VertexParams& in, GpuVertexUbo& out);
void SerializeFragment(const FragmentParams& in, GpuFragmentUbo& out);
// A120: write GPU UBOs; bulkLayout=true uses one memcpy when Vertex/FragmentParams
// match GpuVertexUbo/GpuFragmentUbo (same contract as ValidateGpuLayouts + A118).
void SerializeVertexInto(const VertexParams& in, GpuVertexUbo& out, bool bulkLayout = false);
void SerializeFragmentInto(const FragmentParams& in, GpuFragmentUbo& out, bool bulkLayout = false);

// Verify Gpu* member offsets match the documented GLSL/std140 contract.
bool ValidateGpuLayouts();

} // namespace NativeShader
