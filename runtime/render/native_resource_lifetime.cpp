#include "native_resource_lifetime.h"

#include "gx/native_render.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace NativeLifetime
{
namespace
{
Stats s_stats{};
int s_retainReuse = -1; // SCR_A116_RETAIN_REUSE (default on)
int s_packetCopyOpt = -1; // SCR_A117_PACKET_COPY_OPT (default on)

bool RetainReuseEnabled()
{
    if (s_retainReuse < 0)
    {
        const char* e = std::getenv("SCR_A116_RETAIN_REUSE");
        s_retainReuse = (e && e[0] == '0') ? 0 : 1;
    }
    return s_retainReuse != 0;
}

bool PacketCopyOptEnabled()
{
    if (s_packetCopyOpt < 0)
    {
        const char* e = std::getenv("SCR_A117_PACKET_COPY_OPT");
        s_packetCopyOpt = (e && e[0] == '0') ? 0 : 1;
    }
    return s_packetCopyOpt != 0;
}

struct GenKey
{
    Kind kind;
    uint64_t id;
    bool operator==(const GenKey& o) const { return kind == o.kind && id == o.id; }
};
struct GenKeyHash
{
    size_t operator()(const GenKey& k) const
    {
        return (size_t)k.id ^ ((size_t)k.kind << 56);
    }
};
std::unordered_map<GenKey, uint64_t, GenKeyHash> s_gens;

bool Push(RetainTable& t, Kind kind, uint64_t id, uint64_t gen)
{
    if (t.count >= kMaxRetains) return false;
    Handle& h = t.items[t.count++];
    h = {};
    h.kind = kind;
    h.id = id;
    h.generation = gen;
    return true;
}

// A116: under A7r Sync, geom/XF pointers flip every draw while layout/draw/pipeline/
// shader/bindings/RT identity often holds. Sticky-reuse the sealed table and patch
// only GeomVerts / GeomIndices / XfSnapshot slots.
// Identity uses pointer equality + Bindings memcmp (no MixId/hash on the hit path).
struct StickyRetain
{
    bool valid = false;
    const NativeVertex::Layout* layout = nullptr;
    const NativeDraw::Command* draw = nullptr;
    const NativePipeline::Description* pipeline = nullptr;
    const NativeShader::Program* shader = nullptr;
    const NativeResource::Layout* resourceLayout = nullptr;
    const NativeRenderTarget::Target* renderTarget = nullptr;
    uint64_t rtGeneration = 0;
    uint32_t vertCount = 0;
    uint8_t hasShaderParams = 0;
    uint8_t hasXf = 0;
    uint8_t bindingsSealed = 0;
    uint8_t geomVertsSlot = 255;
    uint8_t geomIndicesSlot = 255;
    uint8_t xfSlot = 255;
    NativeResource::Bindings bindings{};
    RetainTable table{};
};
StickyRetain s_sticky{};

bool StickyMatches(const NativeDrawPacket& packet)
{
    if (!s_sticky.valid || !s_sticky.table.sealed) return false;
    if (packet.layout != s_sticky.layout || packet.draw != s_sticky.draw ||
        packet.pipeline != s_sticky.pipeline || packet.shader != s_sticky.shader ||
        packet.resourceLayout != s_sticky.resourceLayout ||
        packet.renderTarget != s_sticky.renderTarget)
        return false;
    if (packet.renderTarget && packet.renderTarget->generation != s_sticky.rtGeneration)
        return false;
    if ((packet.hasShaderParams ? 1 : 0) != s_sticky.hasShaderParams) return false;
    // ShaderParams retain id mixes vertCount — treat as stable-identity key.
    if (packet.vertCount != s_sticky.vertCount) return false;
    const uint8_t hasXf = (packet.xfmem && packet.xfFloatCount) ? 1 : 0;
    if (hasXf != s_sticky.hasXf) return false;
    const uint8_t bSeal = packet.resourceBindings.sealed ? 1 : 0;
    if (bSeal != s_sticky.bindingsSealed) return false;
    if (bSeal &&
        std::memcmp(&packet.resourceBindings, &s_sticky.bindings, sizeof(NativeResource::Bindings)) !=
            0)
        return false;
    return true;
}

bool PatchGeomXf(RetainTable& t, const NativeDrawPacket& packet)
{
    if (s_sticky.geomVertsSlot >= t.count || s_sticky.geomIndicesSlot >= t.count)
        return false;
    {
        Handle& h = t.items[s_sticky.geomVertsSlot];
        if (h.kind != Kind::GeomVerts) return false;
        // Geom arena ids are never NextGeneration'd on the retain hot path — gen stays 0.
        h.id = MixId((uint64_t)(uintptr_t)packet.verts, packet.vertCount);
        h.generation = 0;
    }
    {
        Handle& h = t.items[s_sticky.geomIndicesSlot];
        if (h.kind != Kind::GeomIndices) return false;
        h.id = MixId((uint64_t)(uintptr_t)packet.indices, packet.indexCount);
        h.generation = 0;
    }
    if (s_sticky.hasXf)
    {
        if (s_sticky.xfSlot >= t.count) return false;
        Handle& h = t.items[s_sticky.xfSlot];
        if (h.kind != Kind::XfSnapshot) return false;
        h.id = MixId((uint64_t)(uintptr_t)packet.xfmem, packet.xfGeneration);
        h.generation = packet.xfGeneration;
    }
    return true;
}

void CaptureSticky(const NativeDrawPacket& packet, const RetainTable& built)
{
    s_sticky = {};
    s_sticky.layout = packet.layout;
    s_sticky.draw = packet.draw;
    s_sticky.pipeline = packet.pipeline;
    s_sticky.shader = packet.shader;
    s_sticky.resourceLayout = packet.resourceLayout;
    s_sticky.renderTarget = packet.renderTarget;
    s_sticky.rtGeneration = packet.renderTarget ? packet.renderTarget->generation : 0;
    s_sticky.vertCount = packet.vertCount;
    s_sticky.hasShaderParams = packet.hasShaderParams ? 1 : 0;
    s_sticky.hasXf = (packet.xfmem && packet.xfFloatCount) ? 1 : 0;
    s_sticky.bindingsSealed = packet.resourceBindings.sealed ? 1 : 0;
    if (s_sticky.bindingsSealed) s_sticky.bindings = packet.resourceBindings;
    s_sticky.table = built;
    s_sticky.geomVertsSlot = s_sticky.geomIndicesSlot = s_sticky.xfSlot = 255;
    for (uint8_t i = 0; i < built.count; i++)
    {
        if (built.items[i].kind == Kind::GeomVerts && s_sticky.geomVertsSlot == 255)
            s_sticky.geomVertsSlot = i;
        else if (built.items[i].kind == Kind::GeomIndices && s_sticky.geomIndicesSlot == 255)
            s_sticky.geomIndicesSlot = i;
        else if (built.items[i].kind == Kind::XfSnapshot && s_sticky.xfSlot == 255)
            s_sticky.xfSlot = i;
    }
    s_sticky.valid = (s_sticky.geomVertsSlot != 255 && s_sticky.geomIndicesSlot != 255 &&
                      (!s_sticky.hasXf || s_sticky.xfSlot != 255));
}
} // namespace

const Stats& GetStats() { return s_stats; }

void ClearRetainSticky() { s_sticky = {}; }

void ResetStats()
{
    s_stats = {};
    s_gens.clear();
    s_sticky = {};
}

bool RetainTable::operator==(const RetainTable& o) const
{
    if (schemaVersion != o.schemaVersion || sealed != o.sealed || count != o.count) return false;
    for (uint8_t i = 0; i < count; i++)
        if (items[i] != o.items[i]) return false;
    return true;
}

uint64_t MixId(uint64_t a, uint64_t b)
{
    // SplitMix64-ish combine; not a proof of equality alone.
    uint64_t x = a + 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    x ^= b + 0x9e3779b97f4a7c15ull + (x << 6) + (x >> 2);
    return x;
}

uint64_t CurrentGeneration(Kind kind, uint64_t id)
{
    auto it = s_gens.find({kind, id});
    return it == s_gens.end() ? 0 : it->second;
}

uint64_t NextGeneration(Kind kind, uint64_t id)
{
    uint64_t& g = s_gens[{kind, id}];
    g++;
    return g;
}

void Invalidate(Kind kind, uint64_t id)
{
    NextGeneration(kind, id);
}

void PruneGenerations()
{
    // TexImage/TexSampler/FrameOp/DrawCommand ids mix in content hashes or pointers, so a
    // new entry is added for nearly every new texture or copy and the map grew without
    // bound over a long session. Entries still at 1 carry no history: dropping one and
    // registering it again gives the same generation. Bumped entries (>1) are kept so
    // stale-handle detection still works.
    constexpr size_t kPruneAbove = 1u << 16;
    static size_t s_pruneAt = kPruneAbove;
    if (s_gens.size() <= s_pruneAt) return;
    for (auto it = s_gens.begin(); it != s_gens.end();)
    {
        const Kind k = it->first.kind;
        const bool contentKind = k == Kind::TexImage || k == Kind::TexSampler || k == Kind::FrameOp ||
                                 k == Kind::DrawCommand;
        if (contentKind && it->second == 1)
            it = s_gens.erase(it);
        else
            ++it;
    }
    // If most entries had to stay, wait for real growth before scanning again.
    s_pruneAt = std::max(kPruneAbove, s_gens.size() * 2);
}

bool IsLive(const Handle& h)
{
    const uint64_t live = CurrentGeneration(h.kind, h.id);
    if (live != h.generation)
    {
        s_stats.staleDetections++;
        return false;
    }
    return true;
}

bool TableContains(const RetainTable& t, Kind kind, uint64_t id)
{
    for (uint8_t i = 0; i < t.count; i++)
        if (t.items[i].kind == kind && t.items[i].id == id) return true;
    return false;
}

bool ValidateRetains(const RetainTable& t, std::string* error)
{
    s_stats.validates++;
    if (t.schemaVersion != 1 || !t.sealed)
    {
        s_stats.validateFails++;
        if (error) *error = "retain table not sealed";
        return false;
    }
    if (t.count > kMaxRetains)
    {
        s_stats.validateFails++;
        if (error) *error = "retain count overflow";
        return false;
    }
    for (uint8_t i = 0; i < t.count; i++)
    {
        if ((uint8_t)t.items[i].kind == 0)
        {
            s_stats.validateFails++;
            if (error) *error = "retain kind empty";
            return false;
        }
    }
    return true;
}

bool BuildPacketRetains(const NativeDrawPacket& packet, RetainTable& out, std::string* error)
{
    if (packet.indexCount == 0)
    {
        out = {};
        out.schemaVersion = 1;
        out.sealed = 1;
        s_stats.retainsBuilt++;
        return true;
    }

    auto fail = [&](const char* msg) {
        s_stats.retainFails++;
        out = {};
        if (error) *error = msg;
        return false;
    };

    if (!packet.verts || !packet.indices || !packet.layout || !packet.draw || !packet.pipeline)
        return fail("packet missing core refs");

    // A116: sticky-reuse sealed retain table when stable identity matches; patch geom/XF only.
    // A117: if destination already holds sticky stable slots (LastDrawPacket), patch in place —
    // do not clear `out` before the sticky attempt (A115 memset-skip leaves prior retains).
    if (RetainReuseEnabled() && StickyMatches(packet))
    {
        // A117: prefer in-place patch when LastDrawPacket already holds sticky stable slots.
        bool needCopy = true;
        if (PacketCopyOptEnabled() && out.sealed && out.count == s_sticky.table.count &&
            out.schemaVersion == s_sticky.table.schemaVersion)
        {
            needCopy = false;
            for (uint8_t i = 0; i < out.count; i++)
            {
                if (i == s_sticky.geomVertsSlot || i == s_sticky.geomIndicesSlot ||
                    i == s_sticky.xfSlot)
                    continue;
                if (out.items[i] != s_sticky.table.items[i])
                {
                    needCopy = true;
                    break;
                }
            }
        }
        if (needCopy)
            out = s_sticky.table;
        if (PatchGeomXf(out, packet))
        {
            if (!needCopy) s_stats.retainInPlacePatch++;
            s_stats.retainStickyReuse++;
            s_stats.retainsBuilt++;
            return true;
        }
        s_sticky = {};
    }

    out = {};
    out.schemaVersion = 1;

    const uint64_t geomId = MixId((uint64_t)(uintptr_t)packet.verts, packet.vertCount);
    if (!Push(out, Kind::GeomVerts, geomId, CurrentGeneration(Kind::GeomVerts, geomId)))
        return fail("retain overflow verts");
    const uint64_t idxId = MixId((uint64_t)(uintptr_t)packet.indices, packet.indexCount);
    if (!Push(out, Kind::GeomIndices, idxId, CurrentGeneration(Kind::GeomIndices, idxId)))
        return fail("retain overflow indices");

    if (!Push(out, Kind::VertexLayout, (uint64_t)(uintptr_t)packet.layout,
              CurrentGeneration(Kind::VertexLayout, (uint64_t)(uintptr_t)packet.layout)))
        return fail("retain overflow layout");
    if (!Push(out, Kind::DrawCommand, (uint64_t)(uintptr_t)packet.draw,
              CurrentGeneration(Kind::DrawCommand, (uint64_t)(uintptr_t)packet.draw)))
        return fail("retain overflow draw");
    if (!Push(out, Kind::Pipeline, (uint64_t)(uintptr_t)packet.pipeline,
              CurrentGeneration(Kind::Pipeline, (uint64_t)(uintptr_t)packet.pipeline)))
        return fail("retain overflow pipeline");

    if (packet.shader)
    {
        if (!Push(out, Kind::ShaderProgram, (uint64_t)(uintptr_t)packet.shader,
                  CurrentGeneration(Kind::ShaderProgram, (uint64_t)(uintptr_t)packet.shader)))
            return fail("retain overflow shader");
    }
    if (packet.xfmem && packet.xfFloatCount)
    {
        const uint64_t xfId = MixId((uint64_t)(uintptr_t)packet.xfmem, packet.xfGeneration);
        if (!Push(out, Kind::XfSnapshot, xfId, packet.xfGeneration))
            return fail("retain overflow xf");
    }
    if (packet.hasShaderParams)
    {
        const uint64_t pid = MixId(packet.shaderParams.schemaVersion, packet.vertCount);
        if (!Push(out, Kind::ShaderParams, pid, CurrentGeneration(Kind::ShaderParams, pid)))
            return fail("retain overflow params");
    }
    if (packet.resourceLayout)
    {
        if (!Push(out, Kind::ResourceLayout, (uint64_t)(uintptr_t)packet.resourceLayout,
                  CurrentGeneration(Kind::ResourceLayout, (uint64_t)(uintptr_t)packet.resourceLayout)))
            return fail("retain overflow res layout");
    }
    if (packet.resourceBindings.sealed)
    {
        const uint64_t bid = MixId((uint64_t)(uintptr_t)packet.resourceBindings.layout,
                                   packet.resourceBindings.usedMaps);
        if (!Push(out, Kind::ResourceBindings, bid,
                  CurrentGeneration(Kind::ResourceBindings, bid)))
            return fail("retain overflow bindings");
        for (int i = 0; i < 8; i++)
        {
            if (!(packet.resourceBindings.usedMaps & (1u << i))) continue;
            const auto& tb = packet.resourceBindings.tex[i];
            if (!tb.image.used) continue;
            const uint64_t imgId = MixId(tb.image.imageKey, tb.image.contentHash);
            uint64_t gen = CurrentGeneration(Kind::TexImage, imgId);
            if (gen == 0) gen = NextGeneration(Kind::TexImage, imgId);
            if (!Push(out, Kind::TexImage, imgId, gen)) return fail("retain overflow tex");
            const uint64_t sampId =
                MixId(tb.sampler.wrapU | ((uint64_t)tb.sampler.wrapV << 8) |
                          ((uint64_t)tb.sampler.magLinear << 16),
                      tb.sampler.minLod);
            uint64_t sgen = CurrentGeneration(Kind::TexSampler, sampId);
            if (sgen == 0) sgen = NextGeneration(Kind::TexSampler, sampId);
            if (!Push(out, Kind::TexSampler, sampId, sgen)) return fail("retain overflow samp");
            s_stats.sharedReuse++; // counted when image retain recorded (shareable)
        }
    }

    // A7s/A7t: retain sealed render-target set + exact colour/depth attachment resources.
    if (packet.renderTarget && packet.renderTarget->sealed)
    {
        const uint64_t rtId = MixId(packet.renderTarget->targetId, packet.renderTarget->generation);
        uint64_t gen = CurrentGeneration(Kind::RenderTarget, rtId);
        if (gen == 0) gen = NextGeneration(Kind::RenderTarget, rtId);
        if (!Push(out, Kind::RenderTarget, rtId, gen)) return fail("retain overflow render target");
        s_stats.sharedReuse++;
        const auto& rt = *packet.renderTarget;
        if (rt.color.used && rt.color.acquired)
        {
            if (!Push(out, Kind::ColorAttachment, rt.color.imageId, rt.color.generation))
                return fail("retain overflow color attachment");
        }
        if (rt.depth.used && rt.depth.acquired)
        {
            if (!Push(out, Kind::DepthAttachment, rt.depth.imageId, rt.depth.generation))
                return fail("retain overflow depth attachment");
        }
    }

    out.sealed = 1;
    if (!ValidateRetains(out, error))
    {
        s_stats.retainFails++;
        out = {};
        return false;
    }
    if (RetainReuseEnabled())
    {
        CaptureSticky(packet, out);
        s_stats.retainStickyMiss++;
    }
    s_stats.retainsBuilt++;
    return true;
}

void FenceEpochModel::Reset() { *this = {}; }

uint64_t FenceEpochModel::MarkSubmit(int slot)
{
    if (slot < 0 || slot >= kFrameSlots) return 0;
    ++submitId;
    slotSubmitted[slot] = 1;
    slotRecording[slot] = 0;
    return submitId;
}

void FenceEpochModel::SignalComplete(int slot, uint64_t sid)
{
    if (slot < 0 || slot >= kFrameSlots) return;
    slotCompleted[slot] = sid;
}

void FenceEpochModel::BeginRecording(int slot)
{
    if (slot < 0 || slot >= kFrameSlots) return;
    slotSubmitted[slot] = 0; // ResetFences class — not waitable
    slotRecording[slot] = 1;
}

void FenceEpochModel::EndRecording(int slot)
{
    if (slot < 0 || slot >= kFrameSlots) return;
    slotRecording[slot] = 0;
}

bool FenceEpochModel::QueueRetire(uint64_t id, uint64_t generation, uint64_t afterSubmit,
                                  std::string* error)
{
    if (queueCount >= 64)
    {
        if (error) *error = "retire queue full";
        return false;
    }
    RetireEntry& e = queue[queueCount++];
    e = {};
    e.id = id;
    e.generation = generation;
    e.retireAfterSubmit = afterSubmit;
    s_stats.retireQueued++;
    return true;
}

int FenceEpochModel::WaitableSlotCount() const
{
    int n = 0;
    for (int i = 0; i < kFrameSlots; i++)
        if (slotSubmitted[i] && !slotRecording[i]) n++;
    return n;
}

void FenceEpochModel::WaitAllSubmittedTo(uint64_t need)
{
    for (int i = 0; i < kFrameSlots; i++)
    {
        if (!slotSubmitted[i] || slotRecording[i]) continue;
        if (slotCompleted[i] < need) slotCompleted[i] = need;
    }
}

int FenceEpochModel::DestroyReady()
{
    int n = 0;
    for (uint8_t i = 0; i < queueCount; i++)
    {
        RetireEntry& e = queue[i];
        if (e.destroyed) continue;
        // A5q conservative rule: every frame slot must have completed >= retireAfter.
        // Recording (Reset-but-not-submitted) slots never count as complete.
        bool ok = true;
        for (int s = 0; s < kFrameSlots; s++)
        {
            if (slotRecording[s] || slotCompleted[s] < e.retireAfterSubmit)
            {
                ok = false;
                break;
            }
        }
        if (!ok)
        {
            s_stats.retireBlocked++;
            continue;
        }
        e.destroyed = 1;
        s_stats.retireDestroyed++;
        n++;
    }
    return n;
}

} // namespace NativeLifetime
