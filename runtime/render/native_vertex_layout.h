#pragma once
// A7g/A7h/A7i/A92 — Host-native vertex layout + packed stream (backend-independent).
//
// A7g: GX VCD/VAT → presence + host formats.
// A7h: Layout describes the *packed* byte stream Vulkan uploads (compact stride).
// A7i: Vulkan decodes GX → packed bytes directly (VertexLoader_DecodePacked);
//      PackFromHostVertices remains the A7h/D3D/oracle bridge.
// A92: InputSnapshot seals CP/VAT/array/default-mtx semantics per draw for decode.
#include "native_shader_ir.h"
#include "../gx/gx_state.h"

#include <cstdint>
#include <cstring>
#include <string>

struct HostVertex;

namespace NativeVertex
{

enum class Semantic : uint8_t
{
    Position = 0,
    Normal,
    Binormal,
    Tangent,
    Color0,
    Color1,
    TexCoord0,
    TexCoord1,
    TexCoord2,
    TexCoord3,
    TexCoord4,
    TexCoord5,
    TexCoord6,
    TexCoord7,
    MatrixIndices,
};

enum class HostFormat : uint8_t
{
    F32x3 = 0,
    F32x2,
    Unorm8x4, // RGBA8 packed in uint32, R in low byte
    U32x3,    // packed matrix indices
};

enum class InputRate : uint8_t
{
    PerVertex = 0,
};

struct Attribute
{
    Semantic semantic = Semantic::Position;
    HostFormat format = HostFormat::F32x3;
    uint16_t offset = 0;
    uint8_t location = 0; // Vulkan / GLSL location (stable: pos=0 … mtx=14)
    uint8_t present = 0;  // 1 if GX VCD supplied this attr
    uint8_t normalized = 0;
    uint8_t _pad = 0;
};

// Immutable host vertex-layout identity (no Vk* handles, no guest pointers).
// schemaVersion 2 = packed stream (A7h); offsets/stride match uploaded bytes.
struct Layout
{
    uint32_t stride = 0;
    uint32_t binding = 0;
    uint32_t attribMask = 0; // NativeShader::VertAttrib / VC_* bits
    uint32_t attrCount = 0;
    InputRate rate = InputRate::PerVertex;
    uint8_t schemaVersion = 2; // 2 = packed native stream
    uint8_t _pad[3]{};
    Attribute attrs[16]{};

    bool operator==(const Layout& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
    bool operator!=(const Layout& o) const { return !(*this == o); }
};

// A92: immutable per-draw guest vertex-input description for decode/fetch.
// NativeVertex::Layout remains the sole packed host layout (A7g/A7h).
// VertexLayout fields are the resolved VCD/VAT attribute modes/formats (value).
struct InputSnapshot
{
    uint8_t schemaVersion = 1;
    uint8_t sealed = 0;
    uint8_t vat = 0;
    uint8_t _pad0 = 0;

    VertexLayout layout{};

    // Guest CP array table — effective addresses (PhysPtr resolved at decode).
    uint32_t arrayBaseEa[12]{};
    uint32_t arrayStride[12]{};

    // Default matrix indices from XF_MATINDEX_A/B at capture (6-bit each).
    uint8_t defaultMtx[9]{};
    uint8_t _pad1[3]{};

    bool operator==(const InputSnapshot& o) const
    {
        return std::memcmp(this, &o, sizeof(*this)) == 0;
    }
    bool operator!=(const InputSnapshot& o) const { return !(*this == o); }
};

struct TranslateStats
{
    uint64_t translations = 0;
    uint64_t uniqueLayouts = 0;
    uint64_t cacheHits = 0;
    uint64_t cacheMisses = 0;
    uint64_t collisions = 0;
    uint64_t fails = 0;
    uint64_t matchFails = 0;
    // A7h packing
    uint64_t packs = 0;
    uint64_t packFails = 0;
    uint64_t packBytesIn = 0;
    uint64_t packBytesOut = 0;
    // A92 input snapshot
    uint64_t inputCaptures = 0;
    uint64_t inputCaptureNs = 0;
};

const TranslateStats& Stats();
void ResetStats();

// Build a packed host-native layout for an attribute presence mask (A7h).
bool FromHostComponents(uint32_t attribMask, Layout& out, std::string* error = nullptr);

// GX VertexLayout (VCD/VAT-decoded) → packed host layout. Does not read g_gx.
bool FromGxVertexLayout(const VertexLayout& gx, Layout& out, std::string* error = nullptr);

// Shader input contract: layout must provide every attribute the VS reads.
bool MatchesShader(const Layout& layout, const NativeShader::VertexProgram& vs, std::string* error = nullptr);
bool MatchesShader(const Layout& layout, const NativeShader::Program& prog, std::string* error = nullptr);

uint64_t Hash(const Layout& l);
const Layout* Intern(const Layout& l);

uint32_t HostFormatBytes(HostFormat f);

// Pack HostVertex[] (loader output) into bytes matching `layout`.
// `outBytes` must hold layout.stride * vertCount bytes.
bool PackFromHostVertices(const Layout& layout, const HostVertex* src, uint32_t vertCount, void* outBytes,
                          std::string* error = nullptr);

// A92: build sealed InputSnapshot from explicit CP/XF words (no live g_gx).
void CaptureInputSnapshotFromParts(int vat, const VertexLayout& layout, const uint32_t arrayBaseEa[12],
                                   const uint32_t arrayStride[12], uint32_t matIndexA, uint32_t matIndexB,
                                   InputSnapshot& out);

uint64_t Hash(const InputSnapshot& snap);

} // namespace NativeVertex
