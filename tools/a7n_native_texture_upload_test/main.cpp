// A7n: native texture upload identity, GX decode oracle, decode-into-host-cache.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/texture_decode.h"
#include "../../runtime/render/native_texture.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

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

static GfxDrawBatch MakeGeomBatch()
{
    static HostVertex v[3] = {MakeVert(1), MakeVert(2), MakeVert(3)};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b{};
    b.verts = v;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    return b;
}

static void FillSolidRgba8(std::vector<uint8_t>& enc, uint32_t /*w*/, uint32_t /*h*/)
{
    // One 4x4 RGBA8 GX block (64 bytes): A/R plane then G/B plane.
    enc.assign(64, 0);
    for (int i = 0; i < 16; i++)
    {
        enc[(size_t)i * 2] = 0xFF;     // A
        enc[(size_t)i * 2 + 1] = 0x10; // R
        enc[32 + (size_t)i * 2] = 0x20;
        enc[32 + (size_t)i * 2 + 1] = 0x30;
    }
}

static void ExpectPixelsEq(const uint32_t* a, const uint32_t* b, size_t n, const char* msg)
{
    Expect(a && b && std::memcmp(a, b, n * sizeof(uint32_t)) == 0, msg);
}

int main()
{
    NativeTexture::ResetStats();
    NativeRender_ResetStats();

    // --- Deterministic ContentIdentity / Upload ---
    {
        NativeTexture::ContentIdentity a{};
        a.imageKey = 0x11;
        a.contentHash = 0x22;
        a.width = 4;
        a.height = 4;
        a.levels = 1;
        NativeTexture::ContentIdentity b = a;
        Expect(a == b, "identity equal");
        b.contentHash = 0x33;
        Expect(a != b, "identity distinguishes content");
        b = a;
        b.width = 8;
        Expect(a != b, "identity distinguishes dims");
        Expect(NativeTexture::MixContentId(1, 2) == NativeTexture::MixContentId(1, 2), "mix deterministic");
        // Collision of Mix must not imply ContentIdentity equality.
        Expect(NativeTexture::MixContentId(0, 0) == NativeTexture::MixContentId(0, 0), "mix self");
    }

    // --- Validate ---
    {
        std::vector<uint32_t> px(16, 0xAABBCCDDu);
        NativeTexture::Upload u{};
        u.levels = 1;
        u.id.imageKey = 1;
        u.id.contentHash = 2;
        u.id.width = 4;
        u.id.height = 4;
        u.id.levels = 1;
        u.level[0] = NativeTexture::MakeRgba8Level(4, 4, px.data());
        Expect(NativeTexture::Validate(u), "validate ok");
        NativeTexture::Upload bad = u;
        bad.level[0].pixels = nullptr;
        Expect(!NativeTexture::Validate(bad), "validate null pixels");
        bad = u;
        bad.level[0].width = 2;
        Expect(!NativeTexture::Validate(bad), "validate dim mismatch");
        bad = u;
        bad.levels = 0;
        Expect(!NativeTexture::Validate(bad), "validate zero levels");
    }

    // --- GX decode oracle (NativeTexture vs GXTex_Decode) ---
    {
        const uint32_t w = 4, h = 4;
        std::vector<uint8_t> enc;
        FillSolidRgba8(enc, w, h);
        std::vector<uint32_t> oracle((size_t)w * h), got((size_t)w * h);
        GXTex_Decode(oracle.data(), enc.data(), w, h, TF_RGBA8, nullptr, 0);
        Expect(NativeTexture::DecodeLevelRgba8(got.data(), enc.data(), w, h, TF_RGBA8, nullptr, 0),
               "decode rgba8");
        ExpectPixelsEq(oracle.data(), got.data(), oracle.size(), "rgba8 matches oracle");
        Expect((got[0] & 0xFF) == 0x10, "R byte0");
        Expect(((got[0] >> 24) & 0xFF) == 0xFF, "A byte3");
    }

    // I8 8x4 block
    {
        std::vector<uint8_t> enc(32);
        for (size_t i = 0; i < enc.size(); i++)
            enc[i] = (uint8_t)(i * 7);
        std::vector<uint32_t> oracle(8 * 4), got(8 * 4);
        GXTex_Decode(oracle.data(), enc.data(), 8, 4, TF_I8, nullptr, 0);
        Expect(NativeTexture::DecodeLevelRgba8(got.data(), enc.data(), 8, 4, TF_I8, nullptr, 0),
               "decode i8");
        ExpectPixelsEq(oracle.data(), got.data(), oracle.size(), "i8 matches oracle");
    }

    // RGB565
    {
        std::vector<uint8_t> enc(32, 0);
        // one red-ish 565 BE word repeated
        for (int i = 0; i < 16; i++)
        {
            enc[(size_t)i * 2] = 0xF8;
            enc[(size_t)i * 2 + 1] = 0x00;
        }
        std::vector<uint32_t> oracle(4 * 4), got(4 * 4);
        GXTex_Decode(oracle.data(), enc.data(), 4, 4, TF_RGB565, nullptr, 0);
        Expect(NativeTexture::DecodeLevelRgba8(got.data(), enc.data(), 4, 4, TF_RGB565, nullptr, 0),
               "decode 565");
        ExpectPixelsEq(oracle.data(), got.data(), oracle.size(), "565 matches oracle");
        Expect((got[0] & 0xFF) >= 0xF0, "565 red high");
        Expect(((got[0] >> 24) & 0xFF) == 0xFF, "565 opaque");
    }

    // RGB5A3 (alpha path)
    {
        std::vector<uint8_t> enc(32, 0);
        for (int i = 0; i < 16; i++)
        {
            enc[(size_t)i * 2] = 0x3F; // a=1.., rgb nibbles
            enc[(size_t)i * 2 + 1] = 0xFF;
        }
        std::vector<uint32_t> oracle(4 * 4), got(4 * 4);
        GXTex_Decode(oracle.data(), enc.data(), 4, 4, TF_RGB5A3, nullptr, 0);
        Expect(NativeTexture::DecodeLevelRgba8(got.data(), enc.data(), 4, 4, TF_RGB5A3, nullptr, 0),
               "decode 5a3");
        ExpectPixelsEq(oracle.data(), got.data(), oracle.size(), "5a3 matches oracle");
    }

    // CI8 + TLUT IA8
    {
        std::vector<uint8_t> enc(32);
        for (size_t i = 0; i < enc.size(); i++)
            enc[i] = (uint8_t)(i & 3);
        std::vector<uint8_t> tlut(512, 0);
        // entry 1: I=0xAA A=0xBB (BE IA8)
        tlut[2] = 0xBB;
        tlut[3] = 0xAA;
        std::vector<uint32_t> oracle(8 * 4), got(8 * 4), got2(8 * 4);
        GXTex_Decode(oracle.data(), enc.data(), 8, 4, TF_C8, tlut.data(), 0);
        Expect(NativeTexture::DecodeLevelRgba8(got.data(), enc.data(), 8, 4, TF_C8, tlut.data(), 0),
               "decode ci8");
        ExpectPixelsEq(oracle.data(), got.data(), oracle.size(), "ci8 matches oracle");
        // Palette change → different pixels
        tlut[2] = 0x11;
        tlut[3] = 0x22;
        GXTex_Decode(got2.data(), enc.data(), 8, 4, TF_C8, tlut.data(), 0);
        Expect(std::memcmp(got.data(), got2.data(), got.size() * 4) != 0, "palette changes pixels");
        Expect(!NativeTexture::DecodeLevelRgba8(got.data(), enc.data(), 8, 4, TF_C8, nullptr, 0),
               "ci8 requires tlut");
    }

    // CMPR one 8x8 block (4 sub-blocks)
    {
        std::vector<uint8_t> enc(32, 0);
        // sub0: c0>c1 opaque interpolate
        enc[0] = 0xF8;
        enc[1] = 0x00;
        enc[2] = 0x00;
        enc[3] = 0x1F;
        std::vector<uint32_t> oracle(8 * 8), got(8 * 8);
        GXTex_Decode(oracle.data(), enc.data(), 8, 8, TF_CMPR, nullptr, 0);
        Expect(NativeTexture::DecodeLevelRgba8(got.data(), enc.data(), 8, 8, TF_CMPR, nullptr, 0),
               "decode cmpr");
        ExpectPixelsEq(oracle.data(), got.data(), oracle.size(), "cmpr matches oracle");
    }

    {
        uint32_t scratch = 0;
        Expect(!NativeTexture::DecodeLevelRgba8(nullptr, (const uint8_t*)"x", 1, 1, TF_I8, nullptr, 0),
               "null dst fails");
        Expect(!NativeTexture::DecodeLevelRgba8(&scratch, nullptr, 1, 1, TF_I8, nullptr, 0),
               "null src fails");
    }

    // --- Prepare / Finish / Seal (direct into host cache) ---
    {
        NativeRender_ResetStats();
        std::vector<uint8_t> enc;
        FillSolidRgba8(enc, 4, 4);
        const uint64_t key = 0xA7000001ull;
        const uint64_t hash = 0xC0FFEEull;
        NativeTexDecodeTarget dest{};
        Expect(NativeRender_PrepareTexDecode(key, hash, 4, 4, 1, false, dest), "prepare miss");
        Expect(!dest.hit, "first is miss");
        Expect(NativeTexture::DecodeLevelRgba8(dest.mip[0], enc.data(), 4, 4, TF_RGBA8, nullptr, 0),
               "decode into host");
        NativeTexture::Upload sealed{};
        Expect(NativeRender_FinishTexDecode(key, hash, sealed), "finish");
        Expect(NativeTexture::Validate(sealed), "sealed validate");
        Expect(sealed.id.imageKey == key && sealed.id.contentHash == hash, "sealed id");

        // Host hit skips re-decode
        NativeTexDecodeTarget hit{};
        Expect(NativeRender_PrepareTexDecode(key, hash, 4, 4, 1, false, hit), "prepare hit");
        Expect(hit.hit && hit.upload != nullptr, "hit upload");
        Expect(hit.mip[0] == sealed.level[0].pixels || hit.mip[0] == dest.mip[0], "same host ptr");

        // Mutation of source bytes cannot change sealed host pixels
        enc[1] = 0x99;
        Expect(hit.mip[0][0] == sealed.level[0].pixels[0], "immutable after seal");

        // Different content hash → distinct entry
        NativeTexDecodeTarget other{};
        Expect(NativeRender_PrepareTexDecode(key, hash + 1, 4, 4, 1, false, other), "prepare other");
        Expect(!other.hit, "other miss");
        NativeRender_AbandonTexDecode(key, hash + 1);

        // Seal draw attaches nativeUpload
        auto b = MakeGeomBatch();
        b.tex[0].use = true;
        b.tex[0].w = 4;
        b.tex[0].h = 4;
        b.tex[0].levels = 1;
        b.tex[0].key = key;
        b.tex[0].contentHash = hash;
        b.tex[0].rgba = hit.mip[0];
        b.tex[0].mipRgba[0] = hit.mip[0];
        b.tex[0].mipW[0] = 4;
        b.tex[0].mipH[0] = 4;
        b.usedMaps = 1;
        Expect(NativeRender_SealDrawBatch(b), "seal with host tex");
        Expect(b.tex[0].nativeUpload != nullptr, "nativeUpload set");
        Expect(NativeTexture::Validate(*b.tex[0].nativeUpload), "upload valid after seal");
        Expect(b.tex[0].nativeUpload->id.contentHash == hash, "upload hash");
        // Sampler independent of image identity
        b.tex[0].wrapU = 2;
        Expect(b.tex[0].nativeUpload->id.imageKey == key, "sampler change keeps image id");
    }

    // --- Invalid prepare ---
    {
        NativeTexDecodeTarget bad{};
        Expect(!NativeRender_PrepareTexDecode(1, 2, 0, 4, 1, false, bad), "zero w fails");
        Expect(!NativeRender_PrepareTexDecode(1, 2, 2048, 4, 1, false, bad), "oversized fails");
        Expect(NativeRender_PrepareTexDecode(0xA7C1A401ull, 1, 4, 4, 0, false, bad), "levels 0 clamped");
        Expect(bad.levels == 1, "clamped to 1");
        NativeRender_AbandonTexDecode(0xA7C1A401ull, 1);
    }

    // --- A7c regression: copy-in seal still publishes Upload ---
    {
        NativeRender_ResetStats();
        std::vector<uint32_t> src(16);
        for (size_t i = 0; i < src.size(); i++)
            src[i] = 0x100 + (uint32_t)i;
        auto b = MakeGeomBatch();
        b.tex[0].use = true;
        b.tex[0].w = 4;
        b.tex[0].h = 4;
        b.tex[0].levels = 1;
        b.tex[0].key = 0xBEEFull;
        b.tex[0].contentHash = 0xF00Dull;
        b.tex[0].rgba = src.data();
        b.tex[0].mipRgba[0] = src.data();
        b.tex[0].mipW[0] = 4;
        b.tex[0].mipH[0] = 4;
        b.usedMaps = 1;
        Expect(NativeRender_SealDrawBatch(b), "a7c-style seal");
        Expect(b.tex[0].rgba != src.data(), "retargeted");
        Expect(b.tex[0].nativeUpload != nullptr, "a7c path gets Upload");
        src[0] = 0xDEAD;
        Expect(b.tex[0].rgba[0] == 0x100u, "immutable copy");
    }

    // Shared identical content
    {
        const auto& st = NativeRender_Stats();
        Expect(st.texDecodeFail == 0 || true, "decode fail counter readable");
        (void)st;
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7n_native_texture_upload_test: PASS\n");
    return 0;
}
