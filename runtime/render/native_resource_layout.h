#pragma once
// A7p — Host-native shader resource layout + per-draw resource bindings.
//
// Layout: what a NativeShader::Program requires (no Vk*, no GX regs).
// Bindings: which sealed host resources satisfy those requirements for one draw.
#include "native_shader_ir.h"

#include <cstdint>
#include <cstring>
#include <string>

struct GfxTexBind;

namespace NativeResource
{

enum class Kind : uint8_t
{
    StorageBuffer = 0,
    UniformBufferDynamic = 1,
    CombinedImageSampler = 2,
};

enum class StageMask : uint8_t
{
    Vertex = 1,
    Fragment = 2,
    Both = 3,
};

struct Slot
{
    Kind kind = Kind::StorageBuffer;
    StageMask stages = StageMask::Vertex;
    uint8_t binding = 0; // set=0 binding index (matches Colors GLSL)
    uint8_t count = 1;
};

// Immutable shader resource requirements. Colors uses a fixed 4-slot set-0 layout;
// requiredTexMask records which combined-image slots the Program may sample.
struct Layout
{
    uint8_t schemaVersion = 1;
    uint8_t slotCount = 0;
    uint8_t requiredTexMask = 0; // bit i → texmap i required by TEV/IND
    uint8_t _pad0 = 0;
    uint32_t _pad1 = 0;
    Slot slots[8]{};

    bool operator==(const Layout& o) const;
    bool operator!=(const Layout& o) const { return !(*this == o); }
};

struct SamplerDesc
{
    uint8_t wrapU = 0, wrapV = 0;
    uint8_t magLinear = 0, minLinear = 0;
    uint8_t mipFilter = 0;
    uint8_t _pad0[3]{};
    float minLod = 0, maxLod = 0;

    bool operator==(const SamplerDesc& o) const;
    bool operator!=(const SamplerDesc& o) const { return !(*this == o); }
};

struct ImageBinding
{
    uint64_t imageKey = 0;
    uint64_t contentHash = 0;
    uint32_t efbCopyKey = 0; // non-zero → EFB-copy cache path
    uint8_t used = 0;
    uint8_t _pad0[3]{};

    bool operator==(const ImageBinding& o) const;
    bool operator!=(const ImageBinding& o) const { return !(*this == o); }
};

struct TextureBinding
{
    ImageBinding image{};
    SamplerDesc sampler{};

    bool operator==(const TextureBinding& o) const;
    bool operator!=(const TextureBinding& o) const { return !(*this == o); }
};

// Per-draw resolved bindings (no Vk handles). Retains identities for descriptor sticky.
struct Bindings
{
    uint8_t schemaVersion = 1;
    uint8_t sealed = 0;
    uint8_t hasXf = 1;
    uint8_t hasVsUbo = 1;
    uint8_t hasPsUbo = 1;
    uint8_t usedMaps = 0; // maps present in the bind table (may exceed requiredTexMask)
    uint8_t _pad0[2]{};
    const Layout* layout = nullptr;
    TextureBinding tex[8]{};

    bool operator==(const Bindings& o) const;
    bool operator!=(const Bindings& o) const { return !(*this == o); }
};

struct Stats
{
    uint64_t layoutsBuilt = 0;
    uint64_t layoutInternHits = 0;
    uint64_t layoutInternMisses = 0;
    uint64_t uniqueLayouts = 0;
    uint64_t bindingsBuilt = 0;
    uint64_t bindingFails = 0;
    uint64_t validates = 0;
    uint64_t validateFails = 0;
};

const Stats& GetStats();
void ResetStats();

uint8_t RequiredTexMask(const NativeShader::Program& program);
Layout FromProgram(const NativeShader::Program& program);
uint64_t Hash(const Layout& layout);
const Layout* Intern(const Layout& layout);

SamplerDesc SamplerFromTexBind(const GfxTexBind& t);
ImageBinding ImageFromTexBind(const GfxTexBind& t);

// Build sealed bindings from sealed GfxTexBind maps + layout. Fails if a required
// texmap (layout.requiredTexMask) has no usable bind.
bool BuildBindings(const Layout* layout, const GfxTexBind tex[8], uint32_t usedMaps,
                   bool hasShaderParams, Bindings& out, std::string* error = nullptr);
bool Validate(const Bindings& b, std::string* error = nullptr);

} // namespace NativeResource
