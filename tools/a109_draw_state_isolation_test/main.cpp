// A109: Geometry A sealed under S0, XF→S1, B under S1; shared snap vs owned copies.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"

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

int main()
{
    // Default-on SCR_A109_XF_SEAL_REUSE (no setenv — MinGW lacks POSIX setenv).
    NativeRender_ResetStats();

    float live[0x680];
    for (uint32_t i = 0; i < 0x680; i++)
        live[i] = (float)(100 + i);

    // Seal A under S0.
    GfxDrawBatch a{};
    a.xfmem = live;
    a.xfFloatCount = 0x680;
    a.xfDirty = true;
    a.xfGeneration = 10;
    NativeRender_SealDrawBatch(a);
    Expect(NativeRender_XfIsSealed(a), "A sealed");
    Expect(a.xfmem[0] == 100.0f, "A snap S0");
    // Owned private copy — what deferred execution would require per packet.
    float ownedA[0x680];
    std::memcpy(ownedA, a.xfmem, sizeof(ownedA));
    const uint64_t genA = a.xfGeneration;

    // XF changes to S1 (Imm XF after barrier would write NativeTransform then dirty).
    live[0] = 200.0f;
    live[1] = 201.0f;

    GfxDrawBatch b{};
    b.xfmem = live;
    b.xfFloatCount = 0x680;
    b.xfDirty = true;
    b.xfGeneration = 11;
    NativeRender_SealDrawBatch(b);
    Expect(NativeRender_XfIsSealed(b), "B sealed");
    Expect(b.xfmem[0] == 200.0f, "B snap S1");
    Expect(b.xfGeneration == 11 && genA == 10, "distinct gens");

    float ownedB[0x680];
    std::memcpy(ownedB, b.xfmem, sizeof(ownedB));

    // Owned copies retain S0/S1; shared snap now equals S1 (A's sealed pointer aliases it).
    Expect(ownedA[0] == 100.0f && ownedA[1] == 101.0f, "owned A retains S0");
    Expect(ownedB[0] == 200.0f && ownedB[1] == 201.0f, "owned B retains S1");
    Expect(a.xfmem[0] == 200.0f, "shared snap: A pointer now sees S1 (deferral unsafe)");

    // Later transform mutation cannot change owned packets.
    live[0] = 300.0f;
    b.xfmem = live;
    b.xfGeneration = 12;
    b.xfDirty = true;
    NativeRender_SealDrawBatch(b);
    Expect(ownedA[0] == 100.0f, "owned A immune");
    Expect(ownedB[0] == 200.0f, "owned B immune");

    // Sync SubmitDraw still succeeds (empty geom) and preserves A7r Record→Execute.
    NativeRender_ResetStats();
    live[0] = 1.0f;
    GfxDrawBatch c{};
    c.xfmem = live;
    c.xfFloatCount = 16;
    c.xfDirty = true;
    c.xfGeneration = 1;
    std::string err;
    Expect(NativeRender_SubmitDraw(c, err), "SubmitDraw Sync ok");
    Expect(NativeRender_Stats().drawsSubmitted >= 1, "draw submitted");
    Expect(NativeRender_Stats().submitSealNs > 0 || NativeRender_Stats().submitAssembleNs > 0 ||
               NativeRender_Stats().drawsSubmitted >= 1,
           "submit path exercised");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a109_draw_state_isolation_test OK\n");
    return 0;
}
