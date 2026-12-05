// A110: SealXf miss counters — gen / pointer / first.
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
    NativeRender_ResetStats();

    float xfA[0x680];
    float xfB[0x680];
    for (uint32_t i = 0; i < 0x680; i++)
    {
        xfA[i] = (float)i;
        xfB[i] = (float)i;
    }

    GfxDrawBatch first{};
    first.xfmem = xfA;
    first.xfFloatCount = 0x680;
    first.xfDirty = true;
    first.xfGeneration = 1;
    NativeRender_SealDrawBatch(first);
    Expect(NativeRender_Stats().xfSeals == 1, "first memcpy");
    Expect(NativeRender_Stats().xfSealMissFirst == 1, "first miss");
    Expect(NativeRender_Stats().xfSealReuse == 0, "no reuse");

    // Same pointer + gen → reuse (not a miss).
    GfxDrawBatch reuse{};
    reuse.xfmem = xfA;
    reuse.xfFloatCount = 0x680;
    reuse.xfGeneration = 1;
    NativeRender_SealDrawBatch(reuse);
    Expect(NativeRender_Stats().xfSealReuse == 1, "reuse hit");
    Expect(NativeRender_Stats().xfSealMissGen == 0, "no gen miss yet");
    Expect(NativeRender_Stats().xfSealMissPtr == 0, "no ptr miss yet");

    // Generation bump with same pointer → gen miss (before any ptr change).
    xfA[0] = 42.0f;
    GfxDrawBatch genMiss{};
    genMiss.xfmem = xfA;
    genMiss.xfFloatCount = 0x680;
    genMiss.xfDirty = true;
    genMiss.xfGeneration = 2;
    NativeRender_SealDrawBatch(genMiss);
    Expect(NativeRender_Stats().xfSeals == 2, "gen miss memcpy");
    Expect(NativeRender_Stats().xfSealMissGen == 1, "gen miss counted");
    Expect(genMiss.xfmem[0] == 42.0f, "snap has new contents");

    // Same generation, different source pointer → ptr miss (identity rules keep the memcpy).
    xfB[0] = 42.0f;
    GfxDrawBatch ptrMiss{};
    ptrMiss.xfmem = xfB;
    ptrMiss.xfFloatCount = 0x680;
    ptrMiss.xfGeneration = 2;
    NativeRender_SealDrawBatch(ptrMiss);
    Expect(NativeRender_Stats().xfSeals == 3, "ptr miss memcpy");
    Expect(NativeRender_Stats().xfSealMissPtr == 1, "ptr miss counted");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a110_xf_miss_reasons_test OK\n");
    return 0;
}
