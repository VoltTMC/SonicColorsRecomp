// A7q: native resource retain tables + fence-aware retirement model (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_resource_lifetime.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>
#include <cstring>
#include <string>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

bool VkGx_IsActive() { return false; }
bool VkGx_DrawPacket(const NativeDrawPacket&, std::string&) { return true; }
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string& error)
{
    if (cmd.kind == NativeRender::CmdKind::Draw && cmd.draw)
        return VkGx_DrawPacket(*cmd.draw, error);
    return true;
}
bool VkGx_ExecuteFrame(const NativeRender::Frame&, std::string&) { return true; }
bool VkGx_Draw(const GfxDrawBatch&, std::string&) { return true; }
bool VkGx_ClearEfb(int, int, int, int, float, float, float, float, float, bool, bool, std::string&)
{
    return true;
}
bool VkGx_PresentXfb(int, int, int, int, std::string&) { return true; }
bool VkGx_CopyEfbToTexture(const NativeEfbCopyRequest&, std::string&) { return true; }

static HostVertex MakeVert(float x)
{
    HostVertex v{};
    v.pos[0] = x;
    return v;
}

static GfxDrawBatch MakeBatch()
{
    static HostVertex v[3] = {MakeVert(1), MakeVert(2), MakeVert(3)};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b{};
    b.verts = v;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    b.hasShaderKeys = true;
    std::memset(&b.vsKey, 0, sizeof(b.vsKey));
    std::memset(&b.psKey, 0, sizeof(b.psKey));
    b.vsKey.components = 1;
    b.vsKey.numTexGens = 1;
    b.psKey.numTevStages = 1;
    b.psKey.numTexGens = 1;
    b.psKey.tevOrder[0] = (1u << 6);
    b.psKey.colorComb[0] = 0x123456;
    b.vs.proj[0][0] = 1.f;
    b.tex[0].use = true;
    b.tex[0].key = 0xA701;
    b.tex[0].contentHash = 0xBEEF;
    b.tex[0].w = 8;
    b.tex[0].h = 8;
    b.tex[0].wrapU = 1;
    b.usedMaps = 1;
    return b;
}

int main()
{
    NativeLifetime::ResetStats();
    NativeRender_ResetStats();

    // --- Generation / stale handle ---
    {
        using namespace NativeLifetime;
        const uint64_t id = 0xABC;
        Expect(CurrentGeneration(Kind::TexImage, id) == 0, "gen start 0");
        const uint64_t g1 = NextGeneration(Kind::TexImage, id);
        Handle h{Kind::TexImage, {}, id, g1};
        Expect(IsLive(h), "live g1");
        Invalidate(Kind::TexImage, id);
        Expect(!IsLive(h), "stale after invalidate");
        Expect(GetStats().staleDetections >= 1, "stale counted");
    }

    // --- FenceEpochModel: present-fence alone insufficient ---
    {
        NativeLifetime::FenceEpochModel m{};
        m.Reset();
        m.SignalComplete(0, 1); // "present" / slot0 done
        m.SignalComplete(1, 0); // still in flight
        m.SignalComplete(2, 0);
        Expect(m.QueueRetire(1, 1, 1), "queue");
        Expect(m.DestroyReady() == 0, "blocked while other slots lag");
        m.WaitAllSubmittedTo(1); // only advances waitable submitted — none marked
        Expect(m.DestroyReady() == 0, "still blocked");
        m.SignalComplete(1, 1);
        m.SignalComplete(2, 1);
        Expect(m.DestroyReady() == 1, "destroy after all slots catch up");
    }

    // Never treat Reset-but-not-submitted (recording) as complete
    {
        NativeLifetime::FenceEpochModel m{};
        m.SignalComplete(0, 1);
        m.SignalComplete(1, 1);
        m.SignalComplete(2, 1);
        m.BeginRecording(1); // open CB after ResetFences
        Expect(m.QueueRetire(9, 1, 1), "queue2");
        Expect(m.DestroyReady() == 0, "blocked while slot recording");
        m.EndRecording(1);
        m.MarkSubmit(1);
        m.SignalComplete(1, 1);
        Expect(m.DestroyReady() == 1, "destroy after recording ends");
    }

    // Cache eviction: queue retire without immediate destroy; replace id keeps old gen
    {
        NativeLifetime::FenceEpochModel m{};
        const uint64_t id = 42;
        const uint64_t gOld = NativeLifetime::NextGeneration(NativeLifetime::Kind::TexImage, id);
        m.MarkSubmit(0);
        m.MarkSubmit(1);
        m.MarkSubmit(2);
        m.SignalComplete(0, 0);
        m.SignalComplete(1, 0);
        m.SignalComplete(2, 0);
        Expect(m.QueueRetire(id, gOld, 5), "evict queue");
        NativeLifetime::Invalidate(NativeLifetime::Kind::TexImage, id); // new consumers get new gen
        NativeLifetime::Handle oldH{NativeLifetime::Kind::TexImage, {}, id, gOld};
        Expect(!NativeLifetime::IsLive(oldH), "old retain stale for new lookups");
        Expect(m.DestroyReady() == 0, "old alloc still pending GPU");
        m.WaitAllSubmittedTo(5);
        Expect(m.DestroyReady() == 1, "destroy once after fences");
        Expect(m.DestroyReady() == 0, "exactly once");
    }

    // Shared retain: two tables can hold same image identity
    {
        NativeLifetime::RetainTable a{}, b{};
        a.schemaVersion = 1;
        b.schemaVersion = 1;
        const uint64_t img = NativeLifetime::MixId(0x11, 0x22);
        const uint64_t g = NativeLifetime::NextGeneration(NativeLifetime::Kind::TexImage, img);
        a.items[0] = {NativeLifetime::Kind::TexImage, {}, img, g};
        a.count = 1;
        a.sealed = 1;
        b = a;
        Expect(a == b, "shared equal");
        Expect(NativeLifetime::IsLive(a.items[0]) && NativeLifetime::IsLive(b.items[0]), "both live");
    }

    // --- Packet assemble seals retains ---
    {
        auto batch = MakeBatch();
        Expect(NativeRender_SealDrawBatch(batch), "seal");
        NativeDrawPacket pkt{};
        Expect(NativeRender_AssembleDrawPacket(batch, pkt), "assemble");
        Expect(pkt.resourceRetains.sealed, "retains sealed");
        Expect(NativeRender_DrawPacketIsComplete(pkt), "complete");
        Expect(pkt.resourceRetains.count >= 5, "core retains present");
        Expect(NativeLifetime::TableContains(pkt.resourceRetains, NativeLifetime::Kind::GeomVerts,
                                            NativeLifetime::MixId((uint64_t)(uintptr_t)pkt.verts,
                                                                pkt.vertCount)),
               "verts retained");
        // Failed partial publish: clear packet leaves retains unsealed
        NativeDrawPacket empty{};
        Expect(!empty.resourceRetains.sealed, "fresh packet no retains");
    }

    // Validate rejects unsealed
    {
        NativeLifetime::RetainTable bad{};
        bad.schemaVersion = 1;
        Expect(!NativeLifetime::ValidateRetains(bad, nullptr), "unsealed fails");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7q_native_resource_lifetime_test: PASS\n");
    return 0;
}
