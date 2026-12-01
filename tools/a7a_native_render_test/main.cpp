// A7a: host XF seal ownership + SubmitDraw contract (no GPU required).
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

// Stubs — native_render.cpp links VkGx_*; unit test never needs a device.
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

    float guestXf[0x680];
    for (uint32_t i = 0; i < 0x680; i++)
        guestXf[i] = (float)i * 0.25f;

    GfxDrawBatch batch{};
    batch.xfmem = guestXf;
    batch.xfFloatCount = 0x680;
    batch.xfDirty = true;

    Expect(!NativeRender_XfIsSealed(batch), "pre-seal not sealed");
    NativeRender_SealDrawBatch(batch);
    Expect(NativeRender_XfIsSealed(batch), "post-seal sealed");
    Expect(batch.xfmem != guestXf, "xfmem retargeted off guest");
    Expect(batch.xfmem[0] == 0.0f && batch.xfmem[7] == 1.75f, "snapshot bytes match");

    // Mutate guest after seal — snapshot must be unaffected.
    guestXf[0] = 999.0f;
    Expect(batch.xfmem[0] == 0.0f, "snapshot independent of guest mutation");

    const auto& st1 = NativeRender_Stats();
    Expect(st1.xfSeals == 1, "one seal counted");
    Expect(st1.xfSealBytes == 0x680ull * sizeof(float), "seal byte count");

    // Idempotent when already sealed and not dirty.
    batch.xfDirty = false;
    NativeRender_SealDrawBatch(batch);
    Expect(NativeRender_Stats().xfAlreadySealed == 1, "already-sealed short-circuit");
    Expect(NativeRender_Stats().xfSeals == 1, "no extra seal copy");

    // Dirty re-seal from a new guest buffer.
    float guest2[16];
    for (int i = 0; i < 16; i++) guest2[i] = (float)(100 + i);
    batch.xfmem = guest2;
    batch.xfFloatCount = 16;
    batch.xfDirty = true;
    NativeRender_SealDrawBatch(batch);
    Expect(NativeRender_XfIsSealed(batch), "re-seal sealed");
    Expect(batch.xfmem[3] == 103.0f, "re-seal contents");
    Expect(NativeRender_Stats().xfSeals == 2, "second seal counted");

    // SubmitDraw seals then forwards (stub VkGx_Draw succeeds).
    float guest3[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    GfxDrawBatch b2{};
    b2.xfmem = guest3;
    b2.xfFloatCount = 8;
    b2.xfDirty = true;
    std::string err;
    Expect(NativeRender_SubmitDraw(b2, err), "SubmitDraw ok with stub");
    Expect(NativeRender_XfIsSealed(b2), "SubmitDraw sealed");
    Expect(b2.xfmem[7] == 8.0f, "SubmitDraw snapshot");
    Expect(NativeRender_Stats().drawsSubmitted >= 1, "draw submitted");
    Expect(NativeRender_Stats().drawFails == 0, "no draw fails");

    // Lifetime: after seal, guest pointer must not be required.
    const float* sealed = b2.xfmem;
    std::memset(guest3, 0xCD, sizeof(guest3));
    Expect(sealed[0] == 1.0f && sealed[7] == 8.0f, "no live guest ref after seal");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7a_native_render_test: OK\n");
    return 0;
}
