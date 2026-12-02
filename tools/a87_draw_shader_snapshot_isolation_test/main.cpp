// A87: sealed Program must not mutate when later GX keys / IR construction change.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_shader_ir.h"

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

static VSKey MakeVs()
{
    VSKey k{};
    k.components = 1 | 8;
    k.numTexGens = 1;
    k.numColorChans = 1;
    k.texMtxInfo[0] = (0 << 4) | (5 << 7);
    k.chan[0] = k.chan[2] = 0x41;
    return k;
}

static PSKey MakePs(uint32_t colorComb)
{
    PSKey k{};
    k.numTevStages = 1;
    k.numTexGens = 1;
    k.colorComb[0] = colorComb;
    k.alphaComb[0] = 0x00F000;
    k.tevOrder[0] = 0x41;
    k.alphaFunc = 7 | (7 << 3);
    k.pixelFormat = 1;
    return k;
}

int main()
{
    NativeRender_ResetStats();
    NativeShader::ResetStats();

    static HostVertex verts[3]{};
    static uint32_t idx[3] = {0, 1, 2};

    GfxDrawBatch b1{};
    b1.vsKey = MakeVs();
    b1.psKey = MakePs(0x00F000);
    b1.hasShaderKeys = true;
    b1.verts = verts;
    b1.vertCount = 3;
    b1.vertStride = (uint32_t)sizeof(HostVertex);
    b1.indices = idx;
    b1.indexCount = 3;
    b1.topo = GfxTopo::TriList;
    b1.depthCompare = 3;
    b1.colorWriteMask = 0xF;
    b1.pixelFormat = 1;

    if (!NativeRender_SealDrawBatch(b1)) return Fail("seal1");
    if (!b1.nativeShader) return Fail("ir1");
    const NativeShader::Program snap = *b1.nativeShader;
    const uint64_t hSnap = NativeShader::Hash(snap);

    // Second draw with different TEV between seals.
    GfxDrawBatch b2 = b1;
    b2.psKey = MakePs(0x00E100);
    // A90: sealed MaterialSnapshot is authoritative — refresh/clear when keys change.
    b2.materialSnap = {};
    NativeShader::SnapshotFromGxKeys(b2.vsKey, b2.psKey, b2.materialSnap);
    b2.nativeShader = nullptr;
    b2.nativePipeline = nullptr;
    // Force material reseal by clearing identity markers used by ParamsMatchSlot path.
    b2.hasShaderKeys = true;
    if (!NativeRender_SealDrawBatch(b2)) return Fail("seal2");
    if (!b2.nativeShader) return Fail("ir2");
    if (b2.nativeShader == b1.nativeShader) return Fail("shared wrongly");
    if (*b1.nativeShader != snap || NativeShader::Hash(*b1.nativeShader) != hSnap)
        return Fail("first mutated");

    // Mutate live keys after seal — sealed IR must ignore.
    b1.psKey.numTevStages = 8;
    if (*b1.nativeShader != snap) return Fail("key mutate");

    NativeDrawPacket pkt{};
    if (!NativeRender_AssembleDrawPacket(b1, pkt)) return Fail("packet");
    if (!pkt.shader || *pkt.shader != snap) return Fail("packet ir");

    std::printf("scr_a87_draw_shader_snapshot_isolation_test OK\n");
    return 0;
}
