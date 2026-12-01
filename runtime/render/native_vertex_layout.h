#pragma once
// A7g — Host-native vertex layout (backend-independent).
//
// GX VCD/VAT is decoded by the vertex loader into HostVertex bytes. This IR
// describes the *host* buffer the Vulkan backend binds — not GX registers.
// FromGxVertexLayout / FromHostComponents are the compatibility bridges.
#include "native_shader_ir.h"

#include <cstdint>
#include <cstring>
#include <string>

struct VertexLayout; // gx_state.h — GX-shaped adapter only at the boundary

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
    U32x3,    // packed matrix indices (HostVertex::mtx)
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
    uint8_t location = 0; // Vulkan / GLSL location
    uint8_t present = 0;  // 1 if GX VCD provided this attr (loader may still write defaults)
    uint8_t normalized = 0;
    uint8_t _pad = 0;
};

// Immutable host vertex-layout identity (no Vk* handles, no guest pointers).
struct Layout
{
    uint32_t stride = 0;
    uint32_t binding = 0;
    uint32_t attribMask = 0; // NativeShader::VertAttrib / VC_* bits
    uint32_t attrCount = 0;
    InputRate rate = InputRate::PerVertex;
    uint8_t schemaVersion = 1; // HostVertex schema generation
    uint8_t _pad[3]{};
    Attribute attrs[16]{};

    bool operator==(const Layout& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
    bool operator!=(const Layout& o) const { return !(*this == o); }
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
};

const TranslateStats& Stats();
void ResetStats();

// Build the canonical HostVertex attribute table for an attribute presence mask.
bool FromHostComponents(uint32_t attribMask, Layout& out, std::string* error = nullptr);

// GX VertexLayout (VCD/VAT-decoded) → host layout. Does not read g_gx.
bool FromGxVertexLayout(const VertexLayout& gx, Layout& out, std::string* error = nullptr);

// Shader input contract: layout presence must cover shader attribMask requirements.
bool MatchesShader(const Layout& layout, const NativeShader::VertexProgram& vs, std::string* error = nullptr);
bool MatchesShader(const Layout& layout, const NativeShader::Program& prog, std::string* error = nullptr);

uint64_t Hash(const Layout& l);
const Layout* Intern(const Layout& l);

// Host attribute byte size (for validation).
uint32_t HostFormatBytes(HostFormat f);

} // namespace NativeVertex
