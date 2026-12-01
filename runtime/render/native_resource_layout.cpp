#include "native_resource_layout.h"

#include "gx/gfx_draw.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace NativeResource
{
namespace
{
Stats s_stats{};

struct LayoutEntry
{
    Layout layout{};
};

std::unordered_map<uint64_t, std::unique_ptr<LayoutEntry>> s_layouts;

uint64_t Fnv1a(const void* data, size_t n)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}
} // namespace

const Stats& GetStats() { return s_stats; }

void ResetStats()
{
    s_stats = {};
    s_layouts.clear();
}

bool Layout::operator==(const Layout& o) const
{
    if (schemaVersion != o.schemaVersion || slotCount != o.slotCount ||
        requiredTexMask != o.requiredTexMask)
        return false;
    for (uint8_t i = 0; i < slotCount && i < 8; i++)
    {
        if (slots[i].kind != o.slots[i].kind || slots[i].stages != o.slots[i].stages ||
            slots[i].binding != o.slots[i].binding || slots[i].count != o.slots[i].count)
            return false;
    }
    return true;
}

bool SamplerDesc::operator==(const SamplerDesc& o) const
{
    return wrapU == o.wrapU && wrapV == o.wrapV && magLinear == o.magLinear &&
           minLinear == o.minLinear && mipFilter == o.mipFilter && minLod == o.minLod &&
           maxLod == o.maxLod;
}

bool ImageBinding::operator==(const ImageBinding& o) const
{
    return used == o.used && imageKey == o.imageKey && contentHash == o.contentHash &&
           efbCopyKey == o.efbCopyKey;
}

bool TextureBinding::operator==(const TextureBinding& o) const
{
    return image == o.image && sampler == o.sampler;
}

bool Bindings::operator==(const Bindings& o) const
{
    if (schemaVersion != o.schemaVersion || sealed != o.sealed || hasXf != o.hasXf ||
        hasVsUbo != o.hasVsUbo || hasPsUbo != o.hasPsUbo || usedMaps != o.usedMaps ||
        layout != o.layout)
        return false;
    for (int i = 0; i < 8; i++)
        if (tex[i] != o.tex[i]) return false;
    return true;
}

uint8_t RequiredTexMask(const NativeShader::Program& program)
{
    uint8_t mask = 0;
    for (uint32_t i = 0; i < program.ps.numTevStages && i < 16; i++)
    {
        const auto& st = program.ps.stages[i];
        if (st.texEnable) mask = (uint8_t)(mask | (1u << (st.texmap & 7)));
    }
    for (uint32_t i = 0; i < program.ps.numIndStages && i < 4; i++)
        mask = (uint8_t)(mask | (1u << (program.ps.ind[i].texmap & 7)));
    return mask;
}

Layout FromProgram(const NativeShader::Program& program)
{
    Layout L{};
    L.schemaVersion = 1;
    L.requiredTexMask = RequiredTexMask(program);
    // Colors GLSL set=0 contract (A4e–A7o): XF SSBO, VS UBO, PS UBO, 8× CIS.
    L.slots[0] = {Kind::StorageBuffer, StageMask::Vertex, 0, 1};
    L.slots[1] = {Kind::UniformBufferDynamic, StageMask::Vertex, 1, 1};
    L.slots[2] = {Kind::UniformBufferDynamic, StageMask::Fragment, 2, 1};
    L.slots[3] = {Kind::CombinedImageSampler, StageMask::Fragment, 3, 8};
    L.slotCount = 4;
    s_stats.layoutsBuilt++;
    return L;
}

uint64_t Hash(const Layout& layout)
{
    return Fnv1a(&layout, sizeof(layout));
}

const Layout* Intern(const Layout& layout)
{
    const uint64_t h = Hash(layout);
    auto it = s_layouts.find(h);
    if (it != s_layouts.end() && it->second && it->second->layout == layout)
    {
        s_stats.layoutInternHits++;
        return &it->second->layout;
    }
    // Collision: scan
    for (auto& kv : s_layouts)
    {
        if (kv.second && kv.second->layout == layout)
        {
            s_stats.layoutInternHits++;
            return &kv.second->layout;
        }
    }
    auto owned = std::make_unique<LayoutEntry>();
    owned->layout = layout;
    const Layout* ptr = &owned->layout;
    uint64_t store = h;
    while (s_layouts.count(store))
        store ^= (store << 1) | 1;
    s_layouts[store] = std::move(owned);
    s_stats.layoutInternMisses++;
    s_stats.uniqueLayouts = s_layouts.size();
    return ptr;
}

SamplerDesc SamplerFromTexBind(const GfxTexBind& t)
{
    SamplerDesc s{};
    s.wrapU = t.wrapU;
    s.wrapV = t.wrapV;
    s.magLinear = t.magLinear;
    s.minLinear = t.minLinear;
    s.mipFilter = t.mipFilter;
    s.minLod = t.minLod;
    s.maxLod = t.maxLod;
    return s;
}

ImageBinding ImageFromTexBind(const GfxTexBind& t)
{
    ImageBinding img{};
    if (!t.use)
        return img;
    img.used = 1;
    img.imageKey = t.key;
    img.contentHash = t.contentHash;
    img.efbCopyKey = t.efbCopyAddr;
    return img;
}

bool BuildBindings(const Layout* layout, const GfxTexBind tex[8], uint32_t usedMaps,
                   bool hasShaderParams, Bindings& out, std::string* error)
{
    out = {};
    if (!layout || layout->schemaVersion != 1 || layout->slotCount == 0)
    {
        s_stats.bindingFails++;
        if (error) *error = "resource layout missing";
        return false;
    }
    out.schemaVersion = 1;
    out.layout = layout;
    out.hasXf = 1;
    out.hasVsUbo = hasShaderParams ? 1 : 0;
    out.hasPsUbo = hasShaderParams ? 1 : 0;
    out.usedMaps = 0;
    for (int i = 0; i < 8; i++)
    {
        if (!(usedMaps & (1u << i)) && !tex[i].use)
            continue;
        out.tex[i].image = ImageFromTexBind(tex[i]);
        out.tex[i].sampler = SamplerFromTexBind(tex[i]);
        if (out.tex[i].image.used)
            out.usedMaps = (uint8_t)(out.usedMaps | (1u << i));
    }
    // Unbound required maps remain used=0; Vulkan binds the white fallback for those
    // GLSL array slots (same as pre-A7p). Callers may treat requiredTexMask as advisory.
    if (!Validate(out, error))
    {
        s_stats.bindingFails++;
        return false;
    }
    out.sealed = 1;
    s_stats.bindingsBuilt++;
    return true;
}

bool Validate(const Bindings& b, std::string* error)
{
    s_stats.validates++;
    if (b.schemaVersion != 1 || !b.layout)
    {
        s_stats.validateFails++;
        if (error) *error = "bindings schema/layout";
        return false;
    }
    if (b.layout->schemaVersion != 1 || b.layout->slotCount < 4)
    {
        s_stats.validateFails++;
        if (error) *error = "layout incomplete";
        return false;
    }
    // Fixed Colors slot contract.
    const Slot& s0 = b.layout->slots[0];
    const Slot& s1 = b.layout->slots[1];
    const Slot& s2 = b.layout->slots[2];
    const Slot& s3 = b.layout->slots[3];
    if (s0.kind != Kind::StorageBuffer || s0.binding != 0 ||
        s1.kind != Kind::UniformBufferDynamic || s1.binding != 1 ||
        s2.kind != Kind::UniformBufferDynamic || s2.binding != 2 ||
        s3.kind != Kind::CombinedImageSampler || s3.binding != 3 || s3.count != 8)
    {
        s_stats.validateFails++;
        if (error) *error = "layout does not match Colors descriptor contract";
        return false;
    }
    if (!b.hasXf || (b.hasVsUbo != b.hasPsUbo))
    {
        s_stats.validateFails++;
        if (error) *error = "xf/ubo flags inconsistent";
        return false;
    }
    return true;
}

} // namespace NativeResource
