// A90: sealed Program/snapshot isolation across consecutive draws.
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

static NativeShader::MaterialSnapshot MakeSnap(uint32_t colorComb)
{
    VSKey vs{};
    vs.components = 1 | 8;
    vs.numTexGens = 1;
    vs.numColorChans = 1;
    vs.texMtxInfo[0] = (0 << 4) | (5 << 7);
    vs.chan[0] = vs.chan[2] = 0x41;
    PSKey ps{};
    ps.numTevStages = 1;
    ps.numTexGens = 1;
    ps.colorComb[0] = colorComb;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;
    NativeShader::MaterialSnapshot s{};
    NativeShader::SnapshotFromGxKeys(vs, ps, s);
    return s;
}

int main()
{
    NativeRender_ResetStats();
    NativeShader::ResetStats();

    static HostVertex verts[3]{};
    static uint32_t idx[3] = {0, 1, 2};

    GfxDrawBatch b1{};
    b1.materialSnap = MakeSnap(0x00F000);
    NativeShader::GxKeysFromSnapshot(b1.materialSnap, b1.vsKey, b1.psKey);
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
    const NativeShader::Program snapProg = *b1.nativeShader;
    const NativeShader::MaterialSnapshot snapMat = b1.materialSnap;
    const uint64_t hSnap = NativeShader::Hash(snapProg);

    GfxDrawBatch b2 = b1;
    b2.materialSnap = MakeSnap(0x00E100);
    NativeShader::GxKeysFromSnapshot(b2.materialSnap, b2.vsKey, b2.psKey);
    b2.nativeShader = nullptr;
    b2.nativePipeline = nullptr;
    if (!NativeRender_SealDrawBatch(b2)) return Fail("seal2");
    if (!b2.nativeShader) return Fail("ir2");
    if (b2.nativeShader == b1.nativeShader) return Fail("shared");
    if (*b1.nativeShader != snapProg || NativeShader::Hash(*b1.nativeShader) != hSnap)
        return Fail("mutated");
    if (b1.materialSnap != snapMat) return Fail("mat mutated");

    // Mutate sealed batch snapshot after seal — IR must ignore.
    b1.materialSnap.colorComb[0] ^= 0xFF;
    b1.psKey.numTevStages = 8;
    if (*b1.nativeShader != snapProg) return Fail("post mutate");

    NativeDrawPacket pkt{};
    if (!NativeRender_AssembleDrawPacket(b1, pkt)) return Fail("packet");
    if (!pkt.shader || *pkt.shader != snapProg) return Fail("packet ir");

    std::printf("scr_a90_draw_material_snapshot_isolation_test OK\n");
    return 0;
}
