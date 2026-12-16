#pragma once
// A7f / A90 — Host-native shader / material IR (backend-independent).
//
// GX state is translated at the compatibility boundary into this immutable
// representation. The Vulkan GLSL generator consumes NativeShaderProgram only —
// not g_gx, BP/CP/XF registers, or raw GX key bitfields.
//
// A90: normal sealing captures MaterialSnapshot then FromMaterialSnapshot → Program.
// VSKey/PSKey + FromGxKeys remain as a diagnostic / test oracle only.
// A87: Vulkan compiles sealed Program only — it must not call FromGxKeys.
#include <cstdint>
#include <cstring>
#include <string>

struct VSKey;
struct PSKey;

namespace NativeShader
{

// Host vertex attribute presence (mirrors loader VC_* bits as a host mask).
enum VertAttrib : uint32_t
{
    AttrPos3 = 1u << 0,
    AttrNrm = 1u << 1,
    AttrNbt = 1u << 2,
    AttrCol0 = 1u << 3,
    AttrCol1 = 1u << 4,
    AttrPosMtx = 1u << 5,
    AttrTex0 = 1u << 8, // bits 8..15 = texcoords
    AttrTexMtx0 = 1u << 16,
};

enum class TexGenType : uint8_t
{
    Matrix = 0,
    Emboss = 1,
    Color0 = 2,
    Color1 = 3,
};

enum class FogMode : uint8_t
{
    Off = 0,
    Lin = 2,
    Exp = 4,
    Exp2 = 5,
    BackwardsExp = 6,
    BackwardsExp2 = 7,
};

struct LightChannel
{
    bool matFromVertex = false;
    bool lightingEnable = false;
    bool ambFromVertex = false;
    uint8_t lightMask = 0;   // bit i → light i
    uint8_t diffuseMode = 0; // 0=none,1=sign,2=clamp
    uint8_t attnMode = 0;    // register bits: 0=none, 1=specular, 2=directional, 3=spot
};

struct TexGen
{
    bool projectionStq = false;
    bool inputFormAbc1 = false; // false → force z=1 (ab11)
    TexGenType type = TexGenType::Matrix;
    uint8_t srcRow = 0;
    uint8_t embossSrc = 0;
    uint8_t embossLight = 0;
    bool dualTex = false;
    bool postNormalize = false;
    uint8_t postMtxBase = 0; // float index into XF post-matrix region / 1
};

struct VertexProgram
{
    uint32_t attribMask = 0;
    uint32_t numTexGens = 0;
    uint32_t numColorChans = 0;
    LightChannel color[2]{}; // lighting0/1 colour half
    LightChannel alpha[2]{}; // lighting0/1 alpha half
    TexGen texGens[8]{};
};

struct TevStage
{
    uint8_t texmap = 0;
    uint8_t texcoord = 0;
    bool texEnable = false;
    uint8_t rasChannel = 0;

    uint8_t indBt = 0;
    uint8_t indFmt = 0;
    uint8_t indBias = 0;
    uint8_t indBs = 0;
    uint8_t indMid = 0;
    uint8_t indSw = 0;
    uint8_t indTw = 0;
    bool indAddPrev = false;

    uint8_t colorA = 0, colorB = 0, colorC = 0, colorD = 0;
    uint8_t alphaA = 0, alphaB = 0, alphaC = 0, alphaD = 0;
    uint8_t rasSwap = 0, texSwap = 0;
    uint8_t colorBias = 0, colorOp = 0, colorClamp = 0, colorScale = 0, colorDest = 0;
    uint8_t alphaBias = 0, alphaOp = 0, alphaClamp = 0, alphaScale = 0, alphaDest = 0;
    uint8_t konstColorSel = 0, konstAlphaSel = 0;
};

struct IndStage
{
    uint8_t texmap = 0;
    uint8_t texcoord = 0;
};

struct PixelProgram
{
    uint32_t numTevStages = 0;
    uint32_t numTexGens = 0;
    uint32_t numIndStages = 0;
    TevStage stages[16]{};
    IndStage ind[4]{};
    // Swap tables: 4 tables × rgba component indices (0..3).
    uint8_t swap[4][4]{};
    uint8_t alphaComp0 = 7, alphaComp1 = 7, alphaLogic = 0;
    uint8_t zTexType = 0; // 0..3
    uint8_t zTexOp = 0;   // 0=off,1=add,2=replace
    uint8_t fogSel = 0;
    bool fogPerspective = false;
    bool fogRangeAdj = false;
    uint8_t pixelFormat = 0;
    bool dstAlphaEnable = false;
    bool perPixelDepth = false;
    uint32_t texIsDepthMask = 0;
};

// Immutable host shader-program identity (no Vulkan handles, no guest pointers).
struct Program
{
    uint32_t schemaVersion = 1; // A87: bump when IR layout/semantics change
    uint32_t reserved = 0;
    VertexProgram vs{};
    PixelProgram ps{};

    bool operator==(const Program& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
    bool operator!=(const Program& o) const { return !(*this == o); }
};

struct TranslateStats
{
    uint64_t translations = 0;
    uint64_t uniquePrograms = 0;
    uint64_t cacheHits = 0;
    uint64_t cacheMisses = 0;
    uint64_t collisions = 0;
    uint64_t fails = 0;
};

const TranslateStats& Stats();
void ResetStats();

// A90: canonical shader/material semantics captured at Flush (not VSKey/PSKey).
// Field layout mirrors the historical GX key packing so FromGxKeys remains a
// byte-compatible oracle; consumers must use FromMaterialSnapshot on the hot path.
struct MaterialSnapshot
{
    uint8_t schemaVersion = 1;
    uint8_t sealed = 0;
    uint8_t _pad0[2]{};
    // Vertex (was VSKey)
    uint32_t components = 0;
    uint32_t numTexGens = 0;
    uint32_t dualTex = 0;
    uint32_t texMtxInfo[8]{};
    uint32_t postMtxInfo[8]{};
    uint32_t chan[4]{}; // color0, color1, alpha0, alpha1
    uint32_t numColorChans = 0;
    // Pixel (was PSKey)
    uint32_t numTevStages = 0;
    uint32_t psNumTexGens = 0;
    uint32_t numIndStages = 0;
    uint32_t colorComb[16]{};
    uint32_t alphaComb[16]{};
    uint32_t tevOrder[8]{};
    uint32_t tevInd[16]{};
    uint32_t ksel[8]{};
    uint32_t indOrder = 0;
    uint32_t alphaFunc = 0;
    uint32_t zTexType = 0;
    uint32_t fogType = 0;
    uint32_t pixelFormat = 0;
    uint32_t dstAlphaEnable = 0;
    uint32_t perPixelDepth = 0;
    uint32_t texIsDepth = 0;

    bool operator==(const MaterialSnapshot& o) const
    {
        return std::memcmp(this, &o, sizeof(*this)) == 0;
    }
    bool operator!=(const MaterialSnapshot& o) const { return !(*this == o); }
};

// Direct lowering (normal A90 path). Fails only on impossible counts.
bool FromMaterialSnapshot(const MaterialSnapshot& snap, Program& out, std::string* error = nullptr);

// Diagnostic / test oracle: GX keys → snapshot → Program (not used by SealMaterial).
bool FromGxKeys(const VSKey& vs, const PSKey& ps, Program& out, std::string* error = nullptr);

void SnapshotFromGxKeys(const VSKey& vs, const PSKey& ps, MaterialSnapshot& out);
void GxKeysFromSnapshot(const MaterialSnapshot& snap, VSKey& vs, PSKey& ps);

// Deterministic FNV-1a over canonical IR bytes (lookup accelerator only).
// A87: Vulkan module-cache / sticky identity uses Hash(vs) / Hash(ps), not VSKey/PSKey.
uint64_t Hash(const Program& p);
uint64_t Hash(const VertexProgram& vs);
uint64_t Hash(const PixelProgram& ps);
uint64_t Hash(const MaterialSnapshot& snap);

// Intern shared immutable copy; returns pointer valid until process exit / ResetIntern.
// Equality is memcmp; hash collisions fall back to equality scan.
const Program* Intern(const Program& p);

// A119: interned Program* is immutable — pointer equality ⇒ identical vs/ps IR bytes.
// ResolveVsPsHashes reuses cached FNV when `prog` matches the last pointer (opt path).
struct IrHashCache
{
    const Program* prog = nullptr;
    uint64_t vsHash = 0;
    uint64_t psHash = 0;
    uint64_t hits = 0;
    uint64_t misses = 0;
};
// When reuse=true and prog==cache.prog (non-null), copies cached hashes and increments hits.
// Otherwise computes Hash(vs)/Hash(ps), updates cache, increments misses. prog==nullptr clears cache.
void ResolveVsPsHashes(const Program* prog, uint64_t& vsHash, uint64_t& psHash, IrHashCache& cache,
                       bool reuse);

// Generate GLSL from native IR (Vulkan path).
std::string GenerateVertexGlsl(const VertexProgram& vs);
std::string GeneratePixelGlsl(const PixelProgram& ps);
std::string GenerateVertexGlsl(const Program& p);
std::string GeneratePixelGlsl(const Program& p);

} // namespace NativeShader
