#pragma once
// A7k / A88 / A89 — Host-native graphics pipeline description (backend-independent).
//
// Captures immutable pipeline identity: shaders, vertex layout, topology, raster,
// depth, blend, and colour-target compatibility. Viewport/scissor are dynamic
// (not in this key). No Vk* handles and no GX register types.
//
// A88: blend/depth fields are host-semantic. GX BP CMODE0 / ZMode lower into
// host BlendFactor / CompareOp (A91: at CapturePipelineSnapshot; SealPipeline
// consumes StateSnapshot only). Vulkan maps NativePipeline enums only.
// A89/A91: cull is host-semantic. GX GEN_MODE / GfxCull lower at capture;
// Vulkan maps CullMode only (no GfxCullHwMode).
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

// Host cull mode (which face is discarded). Values match D3D11_CULL_* / prior
// GfxCullHwMode output: Front = cull front faces, Back = cull back faces.
// GX GEN_MODE (1=cull back, 2=cull front) lowers via FromGxCullBits — not a cast.
enum class CullMode : uint8_t
{
    None = 0,
    Front = 1, // discard front-facing primitives
    Back = 2,  // discard back-facing primitives
};

// Host depth compare (Vulkan-ordered). GX Z-mode bits lower via FromGxDepthCompare.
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

// Host blend factors after GX src/dst table + dest-alpha resolution (A88).
enum class BlendFactor : uint8_t
{
    Zero = 0,
    One = 1,
    SrcColor = 2,
    OneMinusSrcColor = 3,
    DstColor = 4,
    OneMinusDstColor = 5,
    SrcAlpha = 6,
    OneMinusSrcAlpha = 7,
    DstAlpha = 8,
    OneMinusDstAlpha = 9,
};

enum class BlendOp : uint8_t
{
    Add = 0,
    ReverseSubtract = 1,
};

// GX CMODE0 logic-op encoding (0..15). Sealed for identity; Vulkan applies only
// when logicOpEnable is set (guest LOGIC mode). Blend mode remains the default path.
enum class LogicOp : uint8_t
{
    Clear = 0,
    And = 1,
    AndReverse = 2,
    Copy = 3,
    AndInverted = 4,
    Noop = 5,
    Xor = 6,
    Or = 7,
    Nor = 8,
    Equiv = 9,
    Invert = 10,
    OrReverse = 11,
    CopyInverted = 12,
    OrInverted = 13,
    Nand = 14,
    Set = 15,
};

// A91: typed pipeline semantics captured at Flush (no BP words / GfxCull).
// SealPipeline / FromSealedBatch consume this; GX lowering helpers remain for
// CapturePipelineSnapshot and legacy tests.
struct StateSnapshot
{
    uint8_t schemaVersion = 1;
    uint8_t sealed = 0;
    uint8_t _pad0[2]{};
    CullMode cull = CullMode::None;
    uint8_t frontFaceClockwise = 1;
    uint8_t depthTest = 1;
    uint8_t depthWrite = 1;
    CompareOp depthCompare = CompareOp::LessOrEqual;
    uint8_t blendEnable = 0;
    uint8_t blendSubtract = 0;
    BlendFactor srcColorFactor = BlendFactor::Zero;
    BlendFactor dstColorFactor = BlendFactor::Zero;
    BlendFactor srcAlphaFactor = BlendFactor::Zero;
    BlendFactor dstAlphaFactor = BlendFactor::Zero;
    BlendOp colorBlendOp = BlendOp::Add;
    BlendOp alphaBlendOp = BlendOp::Add;
    uint8_t logicOpEnable = 0;
    LogicOp logicOp = LogicOp::Copy;
    uint8_t colorWriteMask = 0xF;
    uint8_t hasDestAlpha = 0;
    uint8_t pixelFormat = 0; // guest pixel format (1 = RGBA6 dest-alpha)

    bool operator==(const StateSnapshot& o) const
    {
        return std::memcmp(this, &o, sizeof(*this)) == 0;
    }
    bool operator!=(const StateSnapshot& o) const { return !(*this == o); }
};

// Immutable pipeline identity. Padding must be zeroed before Intern/Hash.
struct Description
{
    uint8_t schemaVersion = 3; // A89: host CullMode (+ A88 blend/depth)
    NativeDraw::Topology topology = NativeDraw::Topology::TriangleList;
    CullMode cull = CullMode::None;
    uint8_t frontFaceClockwise = 1; // Colors: CW fronts (constant; not guest-toggled)
    uint8_t depthTest = 1;
    uint8_t depthWrite = 1;
    CompareOp depthCompare = CompareOp::LessOrEqual;
    uint8_t blendEnable = 0;
    uint8_t blendSubtract = 0; // GX subtract bit → ReverseSubtract
    BlendFactor srcColorFactor = BlendFactor::Zero;
    BlendFactor dstColorFactor = BlendFactor::Zero;
    BlendFactor srcAlphaFactor = BlendFactor::Zero;
    BlendFactor dstAlphaFactor = BlendFactor::Zero;
    BlendOp colorBlendOp = BlendOp::Add;
    BlendOp alphaBlendOp = BlendOp::Add;
    uint8_t logicOpEnable = 0;
    LogicOp logicOp = LogicOp::Copy;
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
// A91: raster/blend/depth/cull come from batch.pipelineSnap (typed); no GX decode.
bool FromSealedBatch(const GfxDrawBatch& batch, uint64_t vsKeyHash, uint64_t psKeyHash,
                     Description& out, std::string* error = nullptr);

// A91: apply typed capture into Description raster/blend/depth fields.
void ApplyStateSnapshot(const StateSnapshot& snap, Description& out);

// A91: GX BP/GEN_MODE → typed StateSnapshot (Flush / CapturePipelineSnapshot).
// zmode = BP(0x40) & 0x1F; cmode0 = BP(0x41) & 0xFFFF; gxCull = GEN_MODE bits 14..15.
void CaptureStateSnapshot(uint16_t cmode0, uint8_t zmode, uint32_t gxCull, uint8_t pixelFormat,
                          StateSnapshot& out);

// A91: tests that only fill legacy GfxDrawBatch fields → StateSnapshot.
void SnapshotFromLegacyBatch(const GfxDrawBatch& batch, StateSnapshot& out);

uint64_t Hash(const StateSnapshot& snap);

// GX BP CMODE0 (low 16) → raw factor indices (compat / tests). Prefer LowerBlendState.
void DecodeBlendMode(uint16_t blendMode, uint8_t& enable, uint8_t& subtract, uint8_t& src, uint8_t& dst);

// A88: GX Z-mode compare bits (0..7) → host CompareOp. Capture-boundary only.
CompareOp FromGxDepthCompare(uint8_t gxCmp);

// A89: GX GEN_MODE cull bits (0=none, 1=cull back, 2=cull front, 3=all→None;
// cull-all is early-out at Flush and never seals). Capture-boundary only.
CullMode FromGxCullBits(uint32_t gxCull);

// A89: Flush-time GfxCull (None/Front/Back) → host CullMode. Capture / legacy tests.
CullMode FromGfxCull(uint8_t gfxCull);

// A88: GX CMODE0 low-16 + dest-alpha capability → host blend/logic fields on `out`.
// Capture-boundary / tests only — not called from SealPipeline on the normal path.
void LowerBlendState(uint16_t cmode0, bool hasDestAlpha, Description& out);

// A88: colour-update / alpha-update bits → RGBA write mask (A only when hasDestAlpha).
uint8_t LowerColorWriteMask(uint16_t cmode0, bool hasDestAlpha);

} // namespace NativePipeline
