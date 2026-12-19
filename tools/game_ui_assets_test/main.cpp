// Checks the game UI art loader (runtime/ui/game_ui_assets.cpp).
//
//   scr_game_ui_assets_test [sonic2010_0.cpk] [out dir]
//
// Always: a synthetic U8 archive and TPL texture. When the CPK exists (default: the repo's
// game/SNCP8P/files/sonic2010_0.cpk): loads ui/ui_option_e.arc and ui/ui_game_e.arc, checks the
// casts the options menu needs, and writes every texture and those sprites as PNGs plus a cast
// listing (casts.txt) to the out dir, for a look by eye.
#include "ui/game_ui_assets.h"
#include "gx/texture_decode.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static int s_failures = 0;
#define CHECK(c)                                                                \
    do                                                                          \
    {                                                                           \
        if (!(c))                                                               \
        {                                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);        \
            s_failures++;                                                       \
        }                                                                       \
    } while (0)

// ---- minimal PNG writer (stored deflate blocks) ---------------------------------------------
static uint32_t Crc(const uint8_t* p, size_t n, uint32_t c = 0xFFFFFFFF)
{
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++)
        {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = (v & 1) ? 0xEDB88320 ^ (v >> 1) : v >> 1;
            table[i] = v;
        }
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c;
}

static void Put32(std::vector<uint8_t>& v, uint32_t x)
{
    for (int s = 24; s >= 0; s -= 8) v.push_back((uint8_t)(x >> s));
}

static void Chunk(std::vector<uint8_t>& png, const char* type, const std::vector<uint8_t>& data)
{
    Put32(png, (uint32_t)data.size());
    std::vector<uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    png.insert(png.end(), body.begin(), body.end());
    Put32(png, Crc(body.data(), body.size()) ^ 0xFFFFFFFF);
}

static bool SavePng(const fs::path& path, uint32_t w, uint32_t h, const uint32_t* rgba)
{
    std::vector<uint8_t> raw;
    raw.reserve((size_t)(w * 4 + 1) * h);
    for (uint32_t y = 0; y < h; y++)
    {
        raw.push_back(0);
        const uint8_t* row = (const uint8_t*)(rgba + (size_t)y * w);
        raw.insert(raw.end(), row, row + w * 4);
    }
    std::vector<uint8_t> z{ 0x78, 0x01 };
    uint32_t a = 1, b = 0;
    for (uint8_t c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    for (size_t off = 0; off < raw.size(); off += 65535)
    {
        size_t n = std::min<size_t>(65535, raw.size() - off);
        z.push_back(off + n >= raw.size() ? 1 : 0);
        z.push_back((uint8_t)n); z.push_back((uint8_t)(n >> 8));
        z.push_back((uint8_t)~n); z.push_back((uint8_t)(~n >> 8));
        z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
    }
    Put32(z, (b << 16) | a);
    std::vector<uint8_t> png{ 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    std::vector<uint8_t> ihdr;
    Put32(ihdr, w);
    Put32(ihdr, h);
    ihdr.insert(ihdr.end(), { 8, 6, 0, 0, 0 });
    Chunk(png, "IHDR", ihdr);
    Chunk(png, "IDAT", z);
    Chunk(png, "IEND", {});
    FILE* f = fopen(path.string().c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(png.data(), 1, png.size(), f) == png.size();
    return fclose(f) == 0 && ok;
}

// ---- synthetic fixtures ---------------------------------------------------------------------
static void Be32(std::vector<uint8_t>& v, size_t at, uint32_t x)
{
    for (int i = 0; i < 4; i++) v[at + i] = (uint8_t)(x >> (24 - 8 * i));
}

static void TestU8()
{
    // root, dir "arc" (nodes 1..2), file "arc/a.bin" (4 bytes), then file "b.bin" (2 bytes)
    const char names[] = "\0arc\0a.bin\0b.bin";   // offsets 0, 1, 5, 11
    const uint32_t root = 0x20, nodes = 4;
    std::vector<uint8_t> a(0x80, 0);
    Be32(a, 0, 0x55AA382D);
    Be32(a, 4, root);
    auto node = [&](uint32_t i, uint8_t type, uint32_t name, uint32_t off, uint32_t size) {
        Be32(a, root + i * 12, (uint32_t)(type << 24) | name);
        Be32(a, root + i * 12 + 4, off);
        Be32(a, root + i * 12 + 8, size);
    };
    node(0, 1, 0, 0, nodes);
    node(1, 1, 1, 0, 3);
    node(2, 0, 5, 0x70, 4);
    node(3, 0, 11, 0x74, 2);
    memcpy(&a[root + nodes * 12], names, sizeof(names));
    std::vector<GameUiArcFile> files;
    CHECK(GameUi_ListU8(a, files));
    CHECK(files.size() == 2);
    if (files.size() == 2)
    {
        CHECK(files[0].path == "arc/a.bin" && files[0].offset == 0x70 && files[0].size == 4);
        CHECK(files[1].path == "b.bin" && files[1].offset == 0x74 && files[1].size == 2);
    }
    a[0] = 0;
    CHECK(!GameUi_ListU8(a, files));
}

static void TestTpl()
{
    // one 4x4 IA8 texture: intensity = x * 16 + y, alpha = 0xFF
    std::vector<uint8_t> t(0x40 + 32, 0);
    Be32(t, 0, 0x0020AF30);
    Be32(t, 4, 1);
    Be32(t, 8, 0x0C);
    Be32(t, 0x0C, 0x20);   // image header
    t[0x20] = 0; t[0x21] = 4;   // height
    t[0x22] = 0; t[0x23] = 4;   // width
    Be32(t, 0x24, TF_IA8);
    Be32(t, 0x28, 0x40);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
        {
            t[0x40 + (y * 4 + x) * 2] = 0xFF;
            t[0x40 + (y * 4 + x) * 2 + 1] = (uint8_t)(x * 16 + y);
        }
    std::vector<GameUiImage> imgs;
    CHECK(GameUi_DecodeTpl(t.data(), t.size(), imgs));
    CHECK(imgs.size() == 1);
    if (imgs.size() == 1)
    {
        CHECK(imgs[0].width == 4 && imgs[0].height == 4);
        uint32_t px = imgs[0].rgba[2 * 4 + 3];   // x 3, y 2
        CHECK((px & 0xFF) == 3 * 16 + 2 && (px >> 24) == 0xFF);
    }
    CHECK(!GameUi_DecodeTpl(t.data(), 0x30, imgs));   // truncated pixel data
}

// ---- the real disc --------------------------------------------------------------------------
static void Crop(const GameUiImage& img, const GameUiSprite& s, const fs::path& path)
{
    // mirrored casts have swapped UVs: crop as drawn
    const bool fx = s.u1 < s.u0, fy = s.v1 < s.v0;
    int x0 = (int)(std::min(s.u0, s.u1) * img.width + 0.5f), y0 = (int)(std::min(s.v0, s.v1) * img.height + 0.5f);
    int x1 = (int)(std::max(s.u0, s.u1) * img.width + 0.5f), y1 = (int)(std::max(s.v0, s.v1) * img.height + 0.5f);
    if (x1 <= x0 || y1 <= y0) return;
    std::vector<uint32_t> px;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            px.push_back(img.rgba[(size_t)(fy ? y1 - 1 - (y - y0) : y) * img.width + (fx ? x1 - 1 - (x - x0) : x)]);
    SavePng(path, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0), px.data());
}

static void Dump(const GameUiPack& pack, const fs::path& out)
{
    fs::create_directories(out);
    FILE* list = fopen((out / "casts.txt").string().c_str(), "w");
    for (const GameUiPack::Project& p : pack.projects)
    {
        for (size_t i = 0; i < p.textures.size(); i++)
        {
            const GameUiImage& img = p.textures[i];
            char name[128];
            snprintf(name, sizeof(name), "%s_tex%02zu_%ux%u_fmt%u.png", p.name.c_str(), i, img.width,
                     img.height, img.gxFormat);
            CHECK(SavePng(out / name, img.width, img.height, img.rgba.data()));
        }
        if (!list) continue;
        for (const GameUiScene& s : p.csd.scenes)
        {
            fprintf(list, "%s / %s  (%zu casts, %zu sub-images, %.0f fps)\n", p.name.c_str(), s.name.c_str(),
                    s.casts.size(), s.subImages.size(), s.fps);
            for (const GameUiAnimation& a : s.animations)
            {
                fprintf(list, "  anim %-24s %5.0f frames  %zu tracks\n", a.name.c_str(), a.frames, a.tracks.size());
                for (const GameUiTrack& t : a.tracks)
                {
                    fprintf(list, "    cast %3d prop %2u:", t.cast, (unsigned)t.prop);
                    for (const GameUiKey& k : t.keys)
                    {
                        float fv;
                        std::memcpy(&fv, &k.value, 4);
                        fprintf(list, " %.0f=%g/%08X", k.frame, fv, k.value);
                    }
                    fprintf(list, "\n");
                }
            }
            for (size_t ci = 0; ci < s.casts.size(); ci++)
            {
                const GameUiCast& k = s.casts[ci];
                fprintf(list, "  [%2zu] %-22s type %u  %3ux%-3u parent %3d  pos %7.1f %7.1f  scale %.2f %.2f%s",
                        ci, k.name.c_str(), k.type, k.width, k.height, k.parent, k.x * 640, k.y * 480, k.scaleX,
                        k.scaleY, k.hidden ? "  hidden" : "");
                if (k.subImage >= 0)
                {
                    const GameUiSubImage& si = s.subImages[(size_t)k.subImage];
                    fprintf(list, "  tex %u uv %.4f %.4f %.4f %.4f", si.texture, si.u0, si.v0, si.u1, si.v1);
                }
                if (k.type == GameUiCast::Sprite)
                    fprintf(list, "  quad TL %.1f,%.1f BR %.1f,%.1f", k.quad[0] * 640, k.quad[1] * 480,
                            k.quad[6] * 640, k.quad[7] * 480);
                if (k.color != 0xFFFFFFFFu) fprintf(list, "  color %08X", k.color);
                if (k.gradient[0] | k.gradient[1] | k.gradient[2] | k.gradient[3])
                    fprintf(list, "  grad %08X %08X %08X %08X", k.gradient[0], k.gradient[1], k.gradient[2], k.gradient[3]);
                fprintf(list, "\n");
            }
        }
    }
    if (list) fclose(list);
}

static void TestDisc(const fs::path& cpkPath, const fs::path& out)
{
    GameUiCpk cpk;
    std::string error;
    CHECK(cpk.Open(cpkPath.string(), &error));
    if (!error.empty()) fprintf(stderr, "  %s\n", error.c_str());
    printf("CPK: %zu files\n", cpk.Entries().size());
    // the raw layouts, for looking at what the parser does not read yet
    for (const char* arcPath : { "ui/ui_option_e.arc", "ui/ui_game_e.arc" })
    {
        std::vector<uint8_t> arc;
        std::vector<GameUiArcFile> files;
        if (!cpk.Read(arcPath, arc, &error) || !GameUi_ListU8(arc, files)) continue;
        fs::create_directories(out / "raw");
        for (const GameUiArcFile& f : files)
            if (f.path.size() > 5 && f.path.compare(f.path.size() - 5, 5, ".gncp") == 0)
                if (FILE* o = fopen((out / "raw" / fs::path(f.path).filename()).string().c_str(), "wb"))
                {
                    fwrite(arc.data() + f.offset, 1, f.size, o);
                    fclose(o);
                }
    }

    GameUiPack option;
    CHECK(GameUi_LoadPack(cpk, "ui/ui_option_e.arc", option, &error));
    if (!error.empty()) fprintf(stderr, "  %s\n", error.c_str());
    const GameUiPack::Project* p = option.Find("ui_option");
    CHECK(p != nullptr);
    if (p)
    {
        CHECK(p->textures.size() == 13);
        for (const char* scene : { "option", "option_frame", "option_icon", "option_icon_cursor", "option_text_0",
                                   "option_text_0b", "option_text_1", "option_text_2" })
            CHECK(p->csd.Find(scene) != nullptr);
        // animations, against values read from the file by hand (19 Dec 2026)
        if (const GameUiScene* fr = p->csd.Find("option_frame"))
        {
            const GameUiAnimation* intro = fr->Animation("Intro_Anim");
            CHECK(intro && intro->frames == 15.0f);
            const int frame = 1;   // the "frame" cast: alpha 0 at frame 5, 255 at frame 10
            const GameUiTrack* t = intro ? intro->Find(frame, GameUiTrack::Color) : nullptr;
            CHECK(t && (t->Rgba(0) & 0xFF) == 0 && (t->Rgba(7.5f) & 0xFF) == 128 && (t->Rgba(12) & 0xFF) == 255);
            const GameUiAnimation* usual = fr->Animation("Usual_Anim");
            CHECK(usual && usual->frames == 480.0f);
            // the scanline's height repeats every 160 frames (keys 0, 40, 120, 160: 0, 1, 1, 0)
            const int scan = 41;
            const GameUiTrack* sy = usual ? usual->Find(scan, GameUiTrack::ScaleY) : nullptr;
            CHECK(sy && sy->repeat && sy->Float(80.0f) == 1.0f && sy->Float(160.0f + 80.0f) == 1.0f && sy->Float(320.0f + 20.0f) == 0.5f);
        }
        if (const GameUiScene* ic = p->csd.Find("option_icon"))
        {
            const GameUiAnimation* spin = ic->Animation("Intro_2_Anim_3");
            const GameUiTrack* t = spin ? spin->Find(10, GameUiTrack::Rotation) : nullptr;   // icon_4's glyph
            CHECK(t && t->Float(0) == 360.0f && t->Float(7) == -30.0f && t->Float(10) == 0.0f);
            if (t) printf("  icon spin: %.1f %.1f %.1f %.1f\n", t->Float(2), t->Float(4), t->Float(6), t->Float(8.5f));
        }
        // the casts the new options menu needs
        struct Want { const char* scene; const char* cast; };
        const Want want[] = {
            { "option_frame", "lt" }, { "option_frame", "rb" }, { "option_frame", "lm" }, { "option_frame", "lb" },
            { "option_frame", "ct" }, { "option_frame", "cb" }, { "option_frame", "cm" },
            { "option_frame", "scanline" }, { "option_icon", "icon_1" }, { "option_icon", "icon_img" },
            { "option_icon_cursor", "icon_brilliance" }, { "option_text_0", "bg_l" },
            { "option_text_0", "cursor_l1" }, { "option_text_0", "block_0" },
            { "option_text_0", "block_brilliance" }, { "option_text_0", "word_level" },
            { "option_text_0", "choice_level" }, { "option", "bg_0" }, { "option", "bg_t_l" },
            { "option", "word_result" },
        };
        fs::create_directories(out / "sprites");
        for (const Want& w : want)
        {
            GameUiSprite s;
            bool ok = option.Sprite("ui_option", w.scene, w.cast, s);
            if (!ok) fprintf(stderr, "  no sprite %s/%s\n", w.scene, w.cast);
            CHECK(ok);
            if (ok) Crop(p->textures[s.texture], s, out / "sprites" / (std::string(w.scene) + "__" + w.cast + ".png"));
        }
        // a known value: the frame corner is 19x19 on the 96x84 IA4 sheet
        GameUiSprite s;
        if (option.Sprite("ui_option", "option_frame", "lt", s))
        {
            CHECK(s.width == 19 && s.height == 19);
            CHECK(p->textures[s.texture].width == 96 && p->textures[s.texture].gxFormat == TF_IA4);
        }
        // rb is lt mirrored both ways
        GameUiSprite rb;
        if (option.Sprite("ui_option", "option_frame", "rb", rb))
            CHECK(rb.u0 == s.u1 && rb.u1 == s.u0 && rb.v0 == s.v1 && rb.v1 == s.v0);
        else
            CHECK(!"no option_frame/rb");
    }
    Dump(option, out / "ui_option");

    GameUiPack game;
    CHECK(GameUi_LoadPack(cpk, "ui/ui_game_e.arc", game, &error));
    const GameUiPack::Project* pause = game.Find("ui_pause");
    CHECK(pause != nullptr);
    if (pause)
    {
        CHECK(pause->textures.size() == 3);
        CHECK(pause->csd.Find("pause") != nullptr);
    }
    Dump(game, out / "ui_game");
    printf("textures and sprites written to %s\n", out.string().c_str());
}

int main(int argc, char** argv)
{
    TestU8();
    TestTpl();

    fs::path cpk = argc > 1 ? fs::path(argv[1]) : fs::path(SCR_GAME_UI_DEFAULT_CPK);
    fs::path out = argc > 2 ? fs::path(argv[2]) : fs::path(SCR_GAME_UI_DEFAULT_OUT);
    if (fs::exists(cpk))
        TestDisc(cpk, out);
    else
        printf("%s not found: skipped the disc checks\n", cpk.string().c_str());

    if (s_failures)
    {
        fprintf(stderr, "%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("game ui assets: OK\n");
    return 0;
}
