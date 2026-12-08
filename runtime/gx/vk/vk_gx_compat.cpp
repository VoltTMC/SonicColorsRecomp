// A7u / A190 — GX compatibility adapters for the native Vulkan backend.
// A190: live GxImmediateDraw → ephemeral packet fields → DrawIndexed (DX11 A4A shape).
// No SealGeom/Xf/Mat/Pipe/Assemble/Retain on the production draw path.
#include "vk_gx.h"
#include "../../render/gx_immediate_draw.h"
#include "../../render/native_draw.h"
#include "../../render/native_pipeline.h"
#include "../../render/native_render_target.h"
#include "../../render/native_shader_ir.h"
#include "../../render/native_shader_parameters.h"
#include "../../render/native_vertex_layout.h"
#include "../native_render.h"

#include <cstdlib>
#include <cstring>
#include <string>

#include "../../log.h"

void VkGx_NoteGxCompatDraw();
bool VkGx_DrawIndexedImmediate(const NativeDrawPacket& packet, std::string& error);

namespace
{
struct A4ASticky
{
    bool valid = false;
    VSKey vsKey{};
    PSKey psKey{};
    const NativeShader::Program* shader = nullptr;
    NativePipeline::Description pipeDesc{};
    NativeDraw::Command drawCmd{};
    NativeShader::Parameters params{};
    uint64_t paramGeneration = 1;
    VSConstants vs{};
    PSConstants ps{};
    bool paramsValid = false;
    const NativeRenderTarget::Target* rt = nullptr;
    uint64_t rtGen = 0;
    const NativeVertex::Layout* layout = nullptr;
    uint32_t indexCount = 0;
    uint32_t vertCount = 0;
    uint32_t stride = 0;
    NativeDraw::Topology topo = NativeDraw::Topology::TriangleList;
    NativePipeline::StateSnapshot pipeSnap{};
};
A4ASticky s_a4a{};
int s_a193ParamRefresh = -1; // SCR_A193_PARAM_REFRESH

bool A193ParamRefreshEnabled()
{
    if (s_a193ParamRefresh < 0)
    {
        // Default OFF: live vs/ps refresh on key-hit drops A128 stickyFull ~79→44 and
        // costs mid unique. Opt-in SCR_A193_PARAM_REFRESH=1 for correctness A/B.
        const char* e = std::getenv("SCR_A193_PARAM_REFRESH");
        s_a193ParamRefresh = (e && e[0] && e[0] != '0') ? 1 : 0;
        if (s_a193ParamRefresh)
            LOG_INFO("A193: PARAM_REFRESH=1 — A4A refreshes FromLegacyConstants on vs/ps delta");
        else
            LOG_INFO("A193: PARAM_REFRESH=0 (default) — A4A param sticky by shader keys only "
                     "(set SCR_A193_PARAM_REFRESH=1 to refresh on vs/ps change)");
    }
    return s_a193ParamRefresh != 0;
}

uint64_t Fnv1a64Keys(const void* data, size_t n)
{
    uint64_t h = 14695981039346656037ull;
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}
} // namespace

bool VkGx_DrawIndexedA4A(const GxImmediateDraw& draw, std::string& error)
{
    VkGx_NoteGxCompatDraw();
    if (draw.indexCount == 0) return true;
    if (!draw.indices || (draw.vertCount > 0 && !draw.verts) || !draw.hasShaderKeys)
    {
        error = "VkGx_DrawIndexedA4A: missing geom or shader keys";
        return false;
    }

    const NativeVertex::Layout* layout = draw.layout;
    if (!layout)
    {
        NativeVertex::Layout lay{};
        if (!NativeVertex::FromHostComponents(draw.vsKey.components, lay, &error))
            return false;
        layout = NativeVertex::Intern(lay);
    }
    const uint32_t stride =
        draw.vertStride ? draw.vertStride : (layout ? layout->stride : 0u);
    if (!stride || !layout)
    {
        error = "VkGx_DrawIndexedA4A: missing vertex stride/layout";
        return false;
    }

    const NativeDraw::Topology topo = NativeDraw::TopologyFromUint8((uint8_t)draw.topo);

    // Shader Program* — sticky by vs/ps keys (DX11 device cache shape).
    // A193: optional vs/ps refresh on key hit (memcmp skip when unchanged).
    const bool keysMatch =
        s_a4a.valid && s_a4a.vsKey == draw.vsKey && s_a4a.psKey == draw.psKey && s_a4a.shader;
    if (!keysMatch)
    {
        NativeShader::Program prog{};
        if (!NativeShader::FromMaterialSnapshot(draw.materialSnap, prog, &error))
            return false;
        s_a4a.shader = NativeShader::Intern(prog);
        s_a4a.vsKey = draw.vsKey;
        s_a4a.psKey = draw.psKey;
        NativeShader::FromLegacyConstantsInto(draw.vs, draw.ps, s_a4a.params, false);
        s_a4a.vs = draw.vs;
        s_a4a.ps = draw.ps;
        s_a4a.paramsValid = true;
        s_a4a.paramGeneration++;
    }
    else if (A193ParamRefreshEnabled() &&
             (!s_a4a.paramsValid || std::memcmp(&s_a4a.vs, &draw.vs, sizeof(draw.vs)) != 0 ||
              std::memcmp(&s_a4a.ps, &draw.ps, sizeof(draw.ps)) != 0))
    {
        NativeShader::FromLegacyConstantsInto(draw.vs, draw.ps, s_a4a.params, false);
        s_a4a.vs = draw.vs;
        s_a4a.ps = draw.ps;
        s_a4a.paramsValid = true;
        s_a4a.paramGeneration++;
    }

    // Draw command — sticky by topo/counts/layout.
    if (!s_a4a.valid || s_a4a.topo != topo || s_a4a.indexCount != draw.indexCount ||
        s_a4a.vertCount != draw.vertCount || s_a4a.stride != stride || s_a4a.layout != layout)
    {
        if (!NativeDraw::BuildCommand(topo, NativeDraw::IndexType::U32, draw.indexCount,
                                      draw.vertCount, stride, layout, s_a4a.drawCmd, &error))
            return false;
        s_a4a.topo = topo;
        s_a4a.indexCount = draw.indexCount;
        s_a4a.vertCount = draw.vertCount;
        s_a4a.stride = stride;
        s_a4a.layout = layout;
    }

    // Pipeline Description by value from live snap (no SealPipeline / Intern required for
    // packet pointer — GetOrCreatePipe keys off Description value inside DrawPacket).
    const bool pipeSnapMatch = s_a4a.valid && keysMatch && s_a4a.pipeSnap == draw.pipelineSnap &&
                               s_a4a.layout == layout && s_a4a.topo == topo;
    if (!pipeSnapMatch || !s_a4a.pipeDesc.schemaVersion)
    {
        NativePipeline::StateSnapshot snap = draw.pipelineSnap;
        if (!snap.sealed)
        {
            error = "VkGx_DrawIndexedA4A: pipeline StateSnapshot not sealed";
            return false;
        }
        std::memset(&s_a4a.pipeDesc, 0, sizeof(s_a4a.pipeDesc));
        s_a4a.pipeDesc.schemaVersion = 3;
        s_a4a.pipeDesc.topology = topo;
        NativePipeline::ApplyStateSnapshot(snap, s_a4a.pipeDesc);
        s_a4a.pipeDesc.sampleCount = 1;
        if (const NativeRenderTarget::Target* rt = NativeRenderTarget::CurrentPrimary())
        {
            s_a4a.pipeDesc.colorFormat = rt->compat.colorFormat;
            s_a4a.pipeDesc.depthFormat = rt->compat.depthFormat;
            s_a4a.pipeDesc.sampleCount = rt->compat.sampleCount ? rt->compat.sampleCount : 1;
        }
        const uint64_t vsH = s_a4a.shader ? NativeShader::Hash(s_a4a.shader->vs)
                                          : Fnv1a64Keys(&draw.vsKey, sizeof(draw.vsKey));
        const uint64_t psH = s_a4a.shader ? NativeShader::Hash(s_a4a.shader->ps)
                                          : Fnv1a64Keys(&draw.psKey, sizeof(draw.psKey));
        s_a4a.pipeDesc.vsKeyHash = vsH;
        s_a4a.pipeDesc.psKeyHash = psH;
        s_a4a.pipeDesc.layout = layout;
        s_a4a.pipeDesc.layoutHash = NativeVertex::Hash(*layout);
        s_a4a.pipeDesc.shader = s_a4a.shader;
        s_a4a.pipeDesc.shaderHash = s_a4a.shader ? NativeShader::Hash(*s_a4a.shader) : 0;
        s_a4a.pipeSnap = snap;
    }

    // Primary EFB target (boundary RT seal — not draw Seal/Assemble).
    const NativeRenderTarget::Target* live = NativeRenderTarget::CurrentPrimary();
    const uint64_t liveGen = live ? live->generation : 0;
    if (!s_a4a.rt || !s_a4a.rt->sealed || liveGen != s_a4a.rtGen)
    {
        s_a4a.rt = NativeRenderTarget::SealPrimary(&error);
        if (!s_a4a.rt || !s_a4a.rt->sealed) return false;
        s_a4a.rtGen = live ? live->generation : s_a4a.rt->generation;
    }

    NativeDrawPacket pkt{};
    pkt.schemaVersion = 1;
    pkt.sealed = 1;
    pkt.hasShaderKeys = 1;
    pkt.verts = draw.verts;
    pkt.indices = draw.indices;
    pkt.vertCount = draw.vertCount;
    pkt.vertStride = stride;
    pkt.indexCount = draw.indexCount;
    pkt.layout = layout;
    pkt.draw = &s_a4a.drawCmd;
    pkt.pipeline = &s_a4a.pipeDesc;
    pkt.shader = s_a4a.shader;
    pkt.xfmem = draw.xfmem; // live XF — no SealXf snap
    pkt.xfFloatCount = draw.xfFloatCount;
    pkt.xfDirty = draw.xfDirty ? 1 : 0;
    pkt.xfDirtyBegin = draw.xfDirtyBegin;
    pkt.xfDirtyEnd = draw.xfDirtyEnd;
    pkt.xfGeneration = draw.xfGeneration;
    pkt.shaderParams = s_a4a.params;
    pkt.hasShaderParams = 1;
    pkt.paramGeneration = s_a4a.paramGeneration;
    pkt.vsKey = draw.vsKey;
    pkt.psKey = draw.psKey;
    std::memcpy(pkt.tex, draw.tex, sizeof(pkt.tex));
    pkt.usedMaps = draw.usedMaps;
    pkt.renderTarget = s_a4a.rt;
    pkt.viewport = draw.viewport;
    pkt.scissor = draw.scissor;

    s_a4a.valid = true;
    return VkGx_DrawIndexedImmediate(pkt, error);
}

bool VkGx_Draw(const GfxDrawBatch& batch, std::string& error)
{
    // Legacy sealed assemble path (tests / SCR_A190_SEALED_DRAW). Production Flush uses A4A.
    NativeDrawPacket packet{};
    if (!NativeRender_AssembleDrawPacket(batch, packet))
    {
        error = "VkGx_Draw: AssembleDrawPacket failed";
        return false;
    }
    VkGx_NoteGxCompatDraw();
    return VkGx_DrawPacket(packet, error);
}

bool VkGx_DrawIndexedLive(GfxDrawBatch& batch, std::string& error)
{
    GxImmediateDraw d{};
    d.topo = batch.topo;
    d.viewport = batch.viewport;
    d.scissor = batch.scissor;
    d.verts = batch.verts;
    d.vertCount = batch.vertCount;
    d.vertStride = batch.vertStride;
    d.indices = batch.indices;
    d.indexCount = batch.indexCount;
    d.layout = batch.nativeVertexLayout;
    d.xfmem = batch.xfmem;
    d.xfFloatCount = batch.xfFloatCount;
    d.xfDirty = batch.xfDirty;
    d.xfDirtyBegin = batch.xfDirtyBegin;
    d.xfDirtyEnd = batch.xfDirtyEnd;
    d.xfGeneration = batch.xfGeneration;
    d.vs = batch.vs;
    d.ps = batch.ps;
    d.materialSnap = batch.materialSnap;
    d.vsKey = batch.vsKey;
    d.psKey = batch.psKey;
    d.hasShaderKeys = batch.hasShaderKeys;
    std::memcpy(d.tex, batch.tex, sizeof(d.tex));
    d.usedMaps = batch.usedMaps;
    d.pipelineSnap = batch.pipelineSnap;
    return VkGx_DrawIndexedA4A(d, error);
}

bool VkGx_CopyEfbToTexture(const GfxEfbCopyRequest& req, std::string& error)
{
    NativeEfbCopyRequest native{};
    native.sx = req.sx;
    native.sy = req.sy;
    native.sw = req.sw;
    native.sh = req.sh;
    native.destKey = req.destAddr;
    native.fmt = req.fmt;
    native.intensity = req.intensity;
    native.depthSrc = req.depthSrc;
    native.half = req.half;
    native.gxFrame = req.gxFrame;
    native.ramHash = req.ramHash;
    native.ramSize = req.ramSize;
    native.hasRamFingerprint = req.hasRamFingerprint;
    return VkGx_CopyEfbToTexture(native, error);
}
