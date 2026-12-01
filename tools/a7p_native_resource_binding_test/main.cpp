// A7p: native shader resource layout + draw bindings (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_resource_layout.h"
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
    // tevOrder low: texmap0, texcoord0, texEnable=1
    b.psKey.tevOrder[0] = (1u << 6);
    b.psKey.colorComb[0] = 0x123456;
    b.vs.proj[0][0] = 1.f;
    b.tex[0].use = true;
    b.tex[0].key = 0xA7P1;
    b.tex[0].contentHash = 0xC0FFEE;
    b.tex[0].w = 8;
    b.tex[0].h = 8;
    b.tex[0].wrapU = 1;
    b.tex[0].magLinear = 1;
    b.usedMaps = 1;
    return b;
}

int main()
{
    NativeResource::ResetStats();
    NativeRender_ResetStats();
    NativeShader::ResetStats();

    // --- Layout from Program ---
    NativeShader::Program prog{};
    std::string err;
    VSKey vs{};
    PSKey ps{};
    vs.numTexGens = 1;
    ps.numTevStages = 1;
    ps.numTexGens = 1;
    ps.tevOrder[0] = (1u << 6); // texEnable map0
    Expect(NativeShader::FromGxKeys(vs, ps, prog, &err), "from keys");
    auto L1 = NativeResource::FromProgram(prog);
    auto L2 = NativeResource::FromProgram(prog);
    Expect(L1 == L2, "layout deterministic");
    Expect(L1.slotCount == 4, "4 slots");
    Expect(L1.slots[0].kind == NativeResource::Kind::StorageBuffer, "xf ssbo");
    Expect(L1.slots[1].kind == NativeResource::Kind::UniformBufferDynamic, "vs ubo");
    Expect(L1.slots[2].kind == NativeResource::Kind::UniformBufferDynamic, "ps ubo");
    Expect(L1.slots[3].kind == NativeResource::Kind::CombinedImageSampler && L1.slots[3].count == 8,
           "cis array");
    Expect((L1.requiredTexMask & 1) != 0, "tex0 required");

    const NativeResource::Layout* i1 = NativeResource::Intern(L1);
    const NativeResource::Layout* i2 = NativeResource::Intern(L2);
    Expect(i1 == i2, "intern shared");

    // Different requirements → different requiredTexMask
    ps.tevOrder[0] = (1u << 6) | 1u; // texmap 1
    NativeShader::Program prog2{};
    Expect(NativeShader::FromGxKeys(vs, ps, prog2, &err), "from keys 2");
    auto L3 = NativeResource::FromProgram(prog2);
    Expect(L3.requiredTexMask != L1.requiredTexMask, "mask differs");
    Expect(L3.slotCount == L1.slotCount, "same slot contract");

    // --- Bindings ---
    GfxTexBind tex[8]{};
    tex[0].use = true;
    tex[0].key = 0x11;
    tex[0].contentHash = 0x22;
    tex[0].wrapU = 2;
    tex[0].minLinear = 1;
    NativeResource::Bindings B{};
    Expect(NativeResource::BuildBindings(i1, tex, 1, true, B, &err), "build binds");
    Expect(B.sealed && B.usedMaps == 1, "sealed used");
    Expect(B.tex[0].image.imageKey == 0x11 && B.tex[0].image.contentHash == 0x22, "image id");
    Expect(B.tex[0].sampler.wrapU == 2 && B.tex[0].sampler.minLinear == 1, "sampler id");

    // Mutation of source bind after Build cannot change sealed B
    tex[0].key = 0xDEAD;
    tex[0].wrapU = 0;
    Expect(B.tex[0].image.imageKey == 0x11, "image immutable");
    Expect(B.tex[0].sampler.wrapU == 2, "sampler immutable");

    // Same image, different sampler → unequal bindings
    GfxTexBind texB[8]{};
    texB[0] = tex[0];
    texB[0].key = 0x11;
    texB[0].contentHash = 0x22;
    texB[0].use = true;
    texB[0].wrapU = 1; // different sampler
    NativeResource::Bindings B2{};
    Expect(NativeResource::BuildBindings(i1, texB, 1, true, B2, &err), "build binds2");
    // restore B from fresh
    tex[0].key = 0x11;
    tex[0].contentHash = 0x22;
    tex[0].wrapU = 2;
    tex[0].minLinear = 1;
    tex[0].use = true;
    Expect(NativeResource::BuildBindings(i1, tex, 1, true, B, &err), "rebuild B");
    Expect(B != B2, "sampler distinguishes");
    Expect(B.tex[0].image == B2.tex[0].image, "same image");

    // EFB path
    GfxTexBind efb[8]{};
    efb[0].use = true;
    efb[0].efbCopyAddr = 0xABCDE0;
    efb[0].key = 0xABCDE0ull | (1ull << 63);
    NativeResource::Bindings Be{};
    Expect(NativeResource::BuildBindings(i1, efb, 1, true, Be, &err), "efb bind");
    Expect(Be.tex[0].image.efbCopyKey == 0xABCDE0, "efb key");

    // Hash is accelerator — equality is exact (collision-safe Intern)
    Expect(NativeResource::Hash(L1) == NativeResource::Hash(L2), "hash stable");
    Expect(L1 != L3, "L1!=L3 by requiredTexMask");
    const NativeResource::Layout* i3 = NativeResource::Intern(L3);
    Expect(i3 != i1, "intern distinguishes by equality");

    // --- Packet assemble carries layout+bindings ---
    {
        auto batch = MakeBatch();
        // Need pixel data or identity-only: identity-only with use+key is ok for seal tex
        // SealTex identity path needs !rgba — leave rgba null.
        Expect(NativeRender_SealDrawBatch(batch), "seal");
        NativeDrawPacket pkt{};
        Expect(NativeRender_AssembleDrawPacket(batch, pkt), "assemble");
        Expect(pkt.resourceLayout != nullptr, "layout on packet");
        Expect(pkt.resourceBindings.sealed, "bindings sealed");
        Expect(NativeRender_DrawPacketIsComplete(pkt), "complete with resources");
        Expect(pkt.resourceBindings.tex[0].image.imageKey == 0xA7P1, "packet image");
        Expect(pkt.resourceBindings.layout == pkt.resourceLayout, "layout ptr match");

        // GX-shaped mutation after assemble
        batch.tex[0].key = 0;
        batch.usedMaps = 0;
        Expect(pkt.resourceBindings.tex[0].image.imageKey == 0xA7P1, "packet ignore mutation");
    }

    // Validate rejects bad layout pointer
    {
        NativeResource::Bindings bad{};
        bad.schemaVersion = 1;
        Expect(!NativeResource::Validate(bad, &err), "null layout fails");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7p_native_resource_binding_test: PASS\n");
    return 0;
}
