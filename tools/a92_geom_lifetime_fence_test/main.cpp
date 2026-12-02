// A92: sealed packed geometry from InputSnapshot decode survives pending append.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/kernel/memory.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

GXState g_gx{};
static uint8_t g_mem1[0x1000];
uint8_t* g_base = nullptr;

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

static void WriteBEF(uint8_t* p, float f)
{
    uint32_t u;
    std::memcpy(&u, &f, 4);
    p[0] = (uint8_t)(u >> 24);
    p[1] = (uint8_t)(u >> 16);
    p[2] = (uint8_t)(u >> 8);
    p[3] = (uint8_t)u;
}

int main()
{
    g_base = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(g_mem1) - 0x80000000ull);
    std::memset(g_mem1, 0, sizeof(g_mem1));
    std::memset(&g_gx, 0, sizeof(g_gx));

    VertexLayout gx{};
    gx.pos = 1;
    gx.posCnt = 1;
    gx.posFmt = 4;
    gx.size = 12;
    uint32_t bases[12]{};
    uint32_t strides[12]{};
    NativeVertex::InputSnapshot snap{};
    NativeVertex::CaptureInputSnapshotFromParts(0, gx, bases, strides, 0, 0, snap);

    std::vector<uint8_t> stream(12);
    WriteBEF(stream.data(), 1.f);
    WriteBEF(stream.data() + 4, 2.f);
    WriteBEF(stream.data() + 8, 3.f);

    NativeVertex::Layout lay{};
    if (!NativeVertex::FromHostComponents(VertexLoader_Components(gx), lay)) return Fail("lay");
    const NativeVertex::Layout* intern = NativeVertex::Intern(lay);

    NativeRender_ResetStats();
    uint8_t* dst = NativeRender_GeomAppendPacked(1, intern->stride, intern);
    if (!dst) return Fail("append");
    std::vector<uint8_t> skip;
    if (!VertexLoader_DecodePacked(snap, stream.data(), 1, *intern, dst, skip)) return Fail("decode");

    uint32_t idx[3] = {0, 0, 0};
    GfxDrawBatch b{};
    b.verts = NativeRender_GeomPendingVerts();
    b.vertCount = 1;
    b.vertStride = intern->stride;
    b.nativeVertexLayout = intern;
    b.indices = idx;
    b.indexCount = 3;
    b.hasShaderKeys = true;
    b.vsKey.components = VertexLoader_Components(gx);
    if (!NativeRender_SealDrawBatch(b)) return Fail("seal");
    if (!NativeRender_GeomIsSealed(b)) return Fail("sealed");

    const void* sealed = b.verts;
    std::vector<uint8_t> copy((const uint8_t*)sealed, (const uint8_t*)sealed + intern->stride);

    // Mutate guest arrays / append more — sealed bytes must remain
    g_gx.cp[CP_ARRAY_BASE] = 0xBEEF;
    uint8_t* dst2 = NativeRender_GeomAppendPacked(1, intern->stride, intern);
    if (!dst2) return Fail("append2");
    VertexLoader_DecodePacked(snap, stream.data(), 1, *intern, dst2, skip);
    if (std::memcmp(sealed, copy.data(), copy.size()) != 0) return Fail("clobber");

    NativeRender_GeomAbandonPending();
    std::printf("scr_a92_geom_lifetime_fence_test OK\n");
    return 0;
}
