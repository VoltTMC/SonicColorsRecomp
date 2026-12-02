#pragma once
// A7k — Host-native graphics pipeline description (backend-independent).
//
// Captures immutable pipeline identity: shaders, vertex layout, topology, raster,
// depth, blend, and colour-target compatibility. Viewport/scissor are dynamic
// (not in this key). No Vk* handles and no GX register types.
#include "native_draw.h"
#include "native_render_target.h"
#include "native_shader_ir.h"
#include "native_vertex_layout.h"

#include <cstdint>
#include <cstring>
#include <string>

struct GfxDrawBatch;

namespace NativePipeline
{

enum class CullMode : uint8_t
{
    None = 0,
    Front = 1,
    Back = 2,
};

// Host depth/stencil compare; numeric values match GX Z-mode encoding (0..7).
enum class CompareOp : uint8_t
{
    Never = 0,
    Less = 1,
    Equal = 2,
    LessOrEqual = 3,
    Greater = 4,
    NotEqual = 5,
    GreaterOrEqual = 6,
    Always = 7,
};

// Host blend factors; numeric values match GX BP blend factor encoding (0..7).
enum class BlendFactor : uint8_t
{
    Zero = 0,
    One = 1,
    // Colour factors (src/dst differ in GX tables; stored as raw GX factor index).
    DstColorOrSrcColor = 2,
    InvDstColorOrInvSrcColor = 3,
    SrcAlpha = 4,
    InvSrcAlpha = 5,
    DstAlpha = 6,
    InvDstAlpha = 7,
};

enum class BlendOp : uint8_t
{
    Add = 0,
    ReverseSubtract = 1,
};

// Immutable pipeline identity. Padding must be zeroed before Intern/Hash.
struct Description
{
    uint8_t schemaVersion = 1;
    NativeDraw::Topology topology = NativeDraw::Topology::TriangleList;
    CullMode cull = CullMode::None;
    uint8_t frontFaceClockwise = 1; // Colors: CW fronts
    uint8_t depthTest = 1;
    uint8_t depthWrite = 1;
    CompareOp depthCompare = CompareOp::LessOrEqual;
    uint8_t blendEnable = 0;
    uint8_t blendSubtract = 0; // GX subtract bit → ReverseSubtract
    uint8_t blendSrcFactor = 0;
    uint8_t blendDstFactor = 0;
    BlendOp colorBlendOp = BlendOp::Add;
    BlendOp alphaBlendOp = BlendOp::Add;
    uint8_t colorWriteMask = 0xF;
    uint8_t hasDestAlpha = 0; // RGBA6 dest-alpha path
    uint8_t sampleCount = 1;
    // A7s: attachment formats for pipeline compatibility (not image identity / viewport).
    NativeRenderTarget::ColorFormat colorFormat = NativeRenderTarget::ColorFormat::B8G8R8A8_Unorm;
    NativeRenderTarget::DepthFormat depthFormat = NativeRenderTarget::DepthFormat::D32_Sfloat;
    uint8_t _pad0 = 0;
    // A87: module-cache keys from NativeShader::Hash(vs/ps) — not raw VSKey/PSKey bytes.
    uint64_t vsKeyHash = 0;
    uint64_t psKeyHash = 0;
    uint64_t layoutHash = 0;
    uint64_t shaderHash = 0; // NativeShader::Hash(Program) when present
    const NativeShader::Program* shader = nullptr;
    const NativeVertex::Layout* layout = nullptr;

    bool operator==(const Description& o) const;
    bool operator!=(const Description& o) const { return !(*this == o); }
};

struct Stats
{
    uint64_t translations = 0;
    uint64_t uniqueDescriptions = 0;
    uint64_t internHits = 0;
    uint64_t internMisses = 0;
    uint64_t collisions = 0;
    uint64_t fails = 0;
};

const Stats& GetStats();
void ResetStats();

uint64_t Hash(const Description& d);
const Description* Intern(const Description& d);

// Build from a sealed GfxDrawBatch (geom/draw/material already sealed).
// vsKeyHash/psKeyHash must match Vulkan module-cache keys (NativeShader IR hashes).
bool FromSealedBatch(const GfxDrawBatch& batch, uint64_t vsKeyHash, uint64_t psKeyHash,
                     Description& out, std::string* error = nullptr);

// Decode GX BP blend (low 16) into host blend fields (no GX types retained).
void DecodeBlendMode(uint16_t blendMode, uint8_t& enable, uint8_t& subtract, uint8_t& src, uint8_t& dst);

} // namespace NativePipeline
