#pragma once
// A190 — DX11 A4A live draw POD (no sealed NativeDrawPacket / RetainTable).
// Filled at Flush from live GX/NativeBP state; consumed by VkGx_DrawIndexedA4A.
#include "native_pipeline.h"
#include "native_shader_ir.h"
#include "native_vertex_layout.h"
#include "../gx/gfx_draw.h"

#include <cstdint>
#include <string>

struct GxImmediateDraw
{
    GfxTopo topo = GfxTopo::TriList;
    GfxViewport viewport{};
    GfxScissor scissor{};

    const void* verts = nullptr;
    uint32_t vertCount = 0;
    uint32_t vertStride = 0;
    const uint32_t* indices = nullptr;
    uint32_t indexCount = 0;
    const NativeVertex::Layout* layout = nullptr;

    const float* xfmem = nullptr;
    uint32_t xfFloatCount = 0;
    bool xfDirty = true;
    uint32_t xfDirtyBegin = 0;
    uint32_t xfDirtyEnd = 0;
    uint64_t xfGeneration = 0;

    VSConstants vs{};
    PSConstants ps{};
    NativeShader::MaterialSnapshot materialSnap{};
    VSKey vsKey{};
    PSKey psKey{};
    bool hasShaderKeys = false;

    GfxTexBind tex[8]{};
    uint32_t usedMaps = 0;

    NativePipeline::StateSnapshot pipelineSnap{};
};

bool VkGx_DrawIndexedA4A(const GxImmediateDraw& draw, std::string& error);
