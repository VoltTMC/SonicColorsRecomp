// A111: StateSnapshot identity fields + generation-gated reuse API.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_pipeline.h"

#include <cstdio>
#include <cstring>
#include <string>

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

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    NativePipeline::StateSnapshot a{};
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (5u << 5) | (4u << 8)),
                                         (uint8_t)(1u | (3u << 1) | 0x10u), 1, 1, a);
    if (!a.sealed) return Fail("sealed");
    if (a.blendEnable == 0) return Fail("blend on");
    if (a.depthTest == 0) return Fail("depth on");
    if (a.cull != NativePipeline::CullMode::Back) return Fail("cull back");

    NativePipeline::StateSnapshot b = a;
    if (!(a == b)) return Fail("equal copy");

    NativePipeline::StateSnapshot c{};
    NativePipeline::CaptureStateSnapshot(0, (uint8_t)(1u | (3u << 1) | 0x10u), 1, 1, c);
    if (a == c) return Fail("blend change differs");

    NativePipeline::StateSnapshot d{};
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (5u << 5) | (4u << 8)), 0, 1, 1, d);
    if (a == d) return Fail("depth change differs");

    NativePipeline::StateSnapshot e{};
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (5u << 5) | (4u << 8)),
                                         (uint8_t)(1u | (3u << 1) | 0x10u), 2, 1, e);
    if (a == e) return Fail("cull change differs");

    // Flush-side counter (generation match path in renderer.cpp).
    NativeRender_ResetStats();
    NativeRender_NotePipeSnapGenReuse();
    NativeRender_NotePipeSnapGenReuse();
    if (NativeRender_Stats().pipeSnapGenReuse != 2) return Fail("gen reuse count");

    // Hash is lookup accelerator; equality remains authoritative.
    if (NativePipeline::Hash(a) == NativePipeline::Hash(c) && a == c) return Fail("hash collide equal");

    std::printf("scr_a111_pipe_snap_gen_reuse_test OK\n");
    return 0;
}
