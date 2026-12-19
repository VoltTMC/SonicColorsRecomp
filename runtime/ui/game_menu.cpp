// Render side of the in-game settings (game_menu.h): our fifth Options icon, the settings page,
// the pause-menu prompt and the restart prompt, drawn with the game's own UI art.
//
// Layout units are the game's 640x480 CSD layout. Measured on the Options screen (16:9,
// 1920x1080, 19 Dec 2026): the icon scene is anchored to the right edge of the picture, y is
// 480 units over the picture height, and x is that scale times kWideX. 4:3 is not measured:
// there the layout is assumed to be centred with no stretch.
#include "game_menu.h"
#include "game_ui_assets_gpu.h"
#include "settings_model.h"
#include "../config.h"
#include "../gx/present_layout.h"
#include "../gx/video.h"
#include "../log.h"
#include "../perf.h"
#include "../platform/platform.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

void App_Restart();

namespace
{
std::atomic<uint32_t> s_where{ (uint32_t)GameMenuWhere::None };
std::atomic<int> s_gameTabs{ 4 };
std::atomic<uint32_t> s_buttons{ 0 };
std::atomic<uint32_t> s_sounds{ 0 };
std::atomic<bool> s_closed{ false };
std::atomic<bool> s_pauseRequest{ false };
std::atomic<bool> s_introStarted{ false };
std::atomic<float> s_screenBlack{ 0.0f };
double s_introAt = -1e9;   // render thread: when the Options icons' intro started
// The game's menu clock (seconds): the dt the menus' updates get, added up by the hooks. The
// game steps its CSD scenes by it (frame += dt x 30 x speed), so our animations keep time with
// the game's own, whatever the frame rate.
std::atomic<double> s_gameClock{ 0.0 };
double GameClock() { return s_gameClock.load(std::memory_order_relaxed); }
std::atomic<uint64_t> s_whereMs{ 0 };      // when a hook last set s_where
std::atomic<uint64_t> s_whereFrame{ 0 };   // the guest step it was set in
ImFont* s_font = nullptr;

// render thread only
int s_cursor = 0;          // index into the selectable rows
int s_scroll = 0;          // first visible row (all rows, headers included)
bool s_restartPrompt = false;
bool s_wasPage = false;
// open / close animation (seconds of ImGui time)
double s_openAt = 0, s_closeAt = 0, s_promptAt = 0, s_tabAt = 0;
double s_rowAt = 0;     // the selected row's loop (option_text_0 Usual_Anim_<row>) restarts on a move
int s_rowLast = -1;
bool s_closing = false;

constexpr float kWideX = 1.0387f;     // x stretch of the layout in 16:9 (see the top)
constexpr float kIconStep = 55.0f;    // icon_1..4 are 55 units apart
constexpr float kIconX0 = -320.0f + 72.0f, kIconY = -172.0f;   // icon_1, right-anchored

const ImU32 kCyan = IM_COL32(0, 255, 255, 255);
const ImU32 kYellow = IM_COL32(255, 255, 0, 255);
const ImU32 kGlyph = IM_COL32(0, 84, 150, 255);
const ImU32 kWhite = IM_COL32(235, 245, 255, 255);

struct View
{
    float x = 0, y = 0, w = 0, h = 0;   // the game picture in window pixels
    float sx = 1, sy = 1;               // window pixels per layout unit
    bool wide = true;
    ImVec2 Center(float lx, float ly) const { return ImVec2(x + w * 0.5f + lx * sx, y + h * 0.5f + ly * sy); }
    // the icon scene (root at x -320, anchored to the right edge in 16:9)
    ImVec2 Icon(float lx, float ly) const
    {
        if (wide) return ImVec2(x + w + lx * sx, y + h * 0.5f + ly * sy);
        return ImVec2(x + w * 0.5f + (lx + 320.0f) * sx, y + h * 0.5f + ly * sy);
    }
};

View MakeView(float winW, float winH)
{
    const PresentLetterbox r = Present_ComputeLetterbox(winW, winH, g_videoConfig.widescreen, g_videoConfig.integerScale);
    View v;
    v.x = r.x;
    v.y = r.y;
    v.w = r.w;
    v.h = r.h;
    v.wide = g_videoConfig.widescreen;
    v.sy = r.h / 480.0f;
    v.sx = v.sy * (v.wide ? kWideX : 1.0f);
    return v;
}

// ---- the game's art ----
const GameUiPack* Pack() { return GameUiAssets_Pack("ui_option"); }

const GameUiScene* Scene(const char* name)
{
    const GameUiPack* p = Pack();
    const GameUiPack::Project* pr = p ? p->Find("ui_option") : nullptr;
    return pr ? pr->csd.Find(name) : nullptr;
}

// A cast's own image (by index, so casts that share a name can be told apart)
bool CastSprite(const GameUiScene& scene, int index, GameUiDrawSprite& out)
{
    if (index < 0 || index >= (int)scene.casts.size()) return false;
    const GameUiCast& c = scene.casts[index];
    if (c.subImage < 0 || c.subImage >= (int)scene.subImages.size()) return false;
    const GameUiSubImage& s = scene.subImages[c.subImage];
    out.texture = GameUiAssets_Texture(Pack(), "ui_option", s.texture);
    if (!out.texture) return false;
    float u0 = s.u0, v0 = s.v0, u1 = s.u1, v1 = s.v1;
    if (c.flags & GameUiCast::kFlipX) std::swap(u0, u1);
    if (c.flags & GameUiCast::kFlipY) std::swap(v0, v1);
    out.uv0 = ImVec2(u0, v0);
    out.uv1 = ImVec2(u1, v1);
    out.size = ImVec2((float)c.width, (float)c.height);
    return true;
}

int FindCast(const GameUiScene& scene, const char* name, int parent = -2)
{
    for (int i = 0; i < (int)scene.casts.size(); i++)
        if (scene.casts[i].name == name && (parent == -2 || scene.casts[i].parent == parent)) return i;
    return -1;
}

void Image(ImDrawList* dl, const GameUiDrawSprite& s, ImVec2 center, ImVec2 size, ImU32 tint)
{
    dl->AddImage(s.texture, ImVec2(center.x - size.x * 0.5f, center.y - size.y * 0.5f),
                 ImVec2(center.x + size.x * 0.5f, center.y + size.y * 0.5f), s.uv0, s.uv1, tint);
}

// One of the game's round icons (k = 0..3) or ours (k = game tab count), in its own colours.
void Turn(ImDrawList* dl, int start, ImVec2 c, float degrees);
void Fade(ImDrawList* dl, int start, float a);

// One of the round tab icons. face: its colour. glow: the alpha (0..1) of the game's
// selected-tab glow round it (option_icon_cursor icon_brilliance, 17 x 16 at 5x). spin: the
// glyph's turn in degrees (option_icon Intro_2_Anim_<n>, as a tab's page opens).
// alpha / glyphAlpha: the whole icon's and its glyph's fade.
void DrawIcon(ImDrawList* dl, const View& v, int k, ImU32 face, bool ours, float glow = 0.0f, float spin = 0.0f,
              float alpha = 1.0f, float glyphAlpha = 1.0f)
{
    const int iconStart = dl->VtxBuffer.Size;
    const ImVec2 c = v.Icon(kIconX0 + kIconStep * (float)k, kIconY);
    const ImVec2 size(48.0f * v.sx, 48.0f * v.sy);
    if (glow > 0.0f)
    {
        const GameUiScene* cur = Scene("option_icon_cursor");
        GameUiDrawSprite g;
        if (cur && CastSprite(*cur, FindCast(*cur, "icon_brilliance"), g))
            Image(dl, g, c, ImVec2(85.0f * v.sx, 80.0f * v.sy), IM_COL32(255, 255, 0, (int)(255 * std::min(glow, 1.0f))));
    }
    const GameUiScene* sc = Scene("option_icon");
    GameUiDrawSprite circle;
    if (sc && CastSprite(*sc, FindCast(*sc, "icon_1"), circle))
        Image(dl, circle, c, size, face);
    else
        dl->AddCircleFilled(c, size.x * 0.5f, face, 48);
    const int glyphStart = dl->VtxBuffer.Size;
    if (!ours)
    {
        // the game's own glyph: the icon_img under icon_<k+1>
        const std::string name = "icon_" + std::to_string(k + 1);
        const int icon = sc ? FindCast(*sc, name.c_str()) : -1;
        const int img = icon >= 0 ? FindCast(*sc, "icon_img", icon) : -1;
        GameUiDrawSprite g;
        if (img >= 0 && CastSprite(*sc, img, g))
        {
            const GameUiCast& gc = sc->casts[img];
            Image(dl, g, ImVec2(c.x + gc.x * 640.0f * v.sx, c.y + gc.y * 480.0f * v.sy),
                  ImVec2(g.size.x * v.sx, g.size.y * v.sy), kGlyph);
        }
        return;
    }
    // ours: a screen with a stand, in the glyphs' colour
    const float u = v.sy;
    const ImVec2 a(c.x - 13.0f * u, c.y - 11.0f * u), b(c.x + 13.0f * u, c.y + 7.0f * u);
    dl->AddRect(a, b, kGlyph, 2.5f * u, 3.2f * u);
    dl->AddRectFilled(ImVec2(a.x + 4.0f * u, a.y + 4.0f * u), ImVec2(b.x - 4.0f * u, b.y - 4.0f * u), kGlyph, 1.0f * u);
    dl->AddRectFilled(ImVec2(c.x - 2.0f * u, b.y), ImVec2(c.x + 2.0f * u, b.y + 5.0f * u), kGlyph);
    dl->AddRectFilled(ImVec2(c.x - 8.0f * u, b.y + 5.0f * u), ImVec2(c.x + 8.0f * u, b.y + 8.0f * u), kGlyph, 1.0f * u);
    Turn(dl, glyphStart, c, -spin);   // the game's degrees turn the other way from Turn's
    Fade(dl, glyphStart, glyphAlpha);
    Fade(dl, iconStart, alpha);
}

// ---- the game's window frame (option_frame) ----
// Three layers, each a centre quad and eight edge pieces (19-unit corners) outside it: a
// half-transparent dark blue fill, then two cyan glow outlines. Colours come from the layers'
// casts. (cx, cy) is the centre and (w, h) the inner size, in layout units; the game's options
// panel is 480 x 250 at (0, 3).
void DrawGameFrame(ImDrawList* dl, const View& v, float cx, float cy, float w, float h)
{
    const float L = cx - w * 0.5f, R = cx + w * 0.5f, T = cy - h * 0.5f, B = cy + h * 0.5f;
    const GameUiScene* sc = Scene("option_frame");
    if (!sc)
    {
        dl->AddRectFilled(v.Center(L, T), v.Center(R, B), IM_COL32(0, 32, 128, 128), 8.0f * v.sy);
        dl->AddRect(v.Center(L, T), v.Center(R, B), kCyan, 8.0f * v.sy, 3.0f * v.sy);
        return;
    }
    for (int layer = 0; layer < (int)sc->casts.size(); layer++)
    {
        if (sc->casts[layer].name.rfind("layer_", 0) != 0) continue;
        const uint32_t c = sc->casts[layer].color;
        const ImU32 col = IM_COL32(c >> 24, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
        const int cm = FindCast(*sc, "cm", layer);
        if (cm < 0) continue;
        GameUiDrawSprite s;
        if (CastSprite(*sc, cm, s))
            dl->AddImage(s.texture, v.Center(L, T), v.Center(R, B), s.uv0, s.uv1, col);
        else if (sc->casts[cm].subImage < 0)
            dl->AddRectFilled(v.Center(L, T), v.Center(R, B), col);
        for (int i = 0; i < (int)sc->casts.size(); i++)
        {
            if (sc->casts[i].parent != cm || !CastSprite(*sc, i, s)) continue;
            const std::string& n = sc->casts[i].name;
            if (n.size() != 2) continue;
            // the art is drawn for the top / left pieces: mirror it for the others
            const bool right = n[0] == 'r', bottom = n[1] == 'b', midX = n[0] == 'c', midY = n[1] == 'm';
            if (right && s.uv0.x < s.uv1.x) std::swap(s.uv0.x, s.uv1.x);
            if (bottom && s.uv0.y < s.uv1.y) std::swap(s.uv0.y, s.uv1.y);
            const float x0 = midX ? L : right ? R : L - 19.0f, x1 = midX ? R : right ? R + 19.0f : L;
            const float y0 = midY ? T : bottom ? B : T - 19.0f, y1 = midY ? B : bottom ? B + 19.0f : T;
            dl->AddImage(s.texture, v.Center(x0, y0), v.Center(x1, y1), s.uv0, s.uv1, col);
        }
    }
}

// The line between two rows (option_frame line_*): 2 units tall, 230 each side of the centre,
// fading out towards the ends.
void DrawRowLine(ImDrawList* dl, const View& v, float cx, float y)
{
    const ImU32 on = IM_COL32(0, 255, 255, 255), off = IM_COL32(0, 255, 255, 0);
    const ImVec2 a = v.Center(cx - 230.0f, y - 1.0f), m = v.Center(cx, y + 1.0f), b = v.Center(cx + 230.0f, y - 1.0f);
    dl->AddRectFilledMultiColor(a, m, off, on, on, off);
    dl->AddRectFilledMultiColor(ImVec2(m.x, a.y), ImVec2(b.x, m.y), on, off, off, on);
}

// ---- the game's bitmap font (ui_option texture 0: 13 x 6 cells of 24 x 32 pixels) ----
// The same typeface as the game's menu words. Glyph widths come from the art (its ink), so the
// spacing is proportional. Characters it does not have fall back to the UI font.
struct GameFont
{
    bool ready = false;
    ImTextureID tex{};
    struct Glyph
    {
        ImVec2 uv0, uv1;
        float w = 0;   // pixels
    } glyphs[128];
    bool has[128] = {};
};
GameFont s_gameFont;
constexpr float kFontCapTop = 7.0f, kFontCapBottom = 26.0f;   // caps, in cell pixels
constexpr float kFontGap = 3.5f, kFontSpace = 9.0f;            // pixels
constexpr float kFontScale = 13.0f / (kFontCapBottom - kFontCapTop);   // the game's 13-unit caps

const GameFont* Font()
{
    if (s_gameFont.ready) return &s_gameFont;
    const GameUiPack* pack = Pack();
    const GameUiPack::Project* pr = pack ? pack->Find("ui_option") : nullptr;
    if (!pr || pr->textures.empty()) return nullptr;
    const GameUiImage& img = pr->textures[0];
    if (img.width != 312 || img.height != 192 || img.rgba.size() < 312u * 192u) return nullptr;
    const ImTextureID tex = GameUiAssets_Texture(pack, "ui_option", 0);
    if (!tex) return nullptr;
    static const char* rows[6] = { "!&()-./:;<>?@", "0123456789", "ABCDEFGHIJKLM",
                                   "NOPQRSTUVWXYZ", "abcdefghijklm", "nopqrstuvwxyz" };
    for (int r = 0; r < 6; r++)
        for (int c = 0; rows[r][c]; c++)
        {
            int x0 = 24, x1 = -1;
            for (int y = 0; y < 32; y++)
                for (int x = 0; x < 24; x++)
                    if ((img.rgba[(size_t)(r * 32 + y) * img.width + c * 24 + x] >> 24) > 24)
                    {
                        x0 = std::min(x0, x);
                        x1 = std::max(x1, x);
                    }
            if (x1 < x0) continue;
            const unsigned char ch = (unsigned char)rows[r][c];
            GameFont::Glyph& g = s_gameFont.glyphs[ch];
            g.uv0 = ImVec2((float)(c * 24 + x0) / 312.0f, (float)(r * 32) / 192.0f);
            g.uv1 = ImVec2((float)(c * 24 + x1 + 1) / 312.0f, (float)(r * 32 + 32) / 192.0f);
            g.w = (float)(x1 + 1 - x0);
            s_gameFont.has[ch] = true;
        }
    s_gameFont.tex = tex;
    s_gameFont.ready = true;
    return &s_gameFont;
}

ImFont* UiFont() { return s_font ? s_font : ImGui::GetFont(); }

// Width in layout units at a scale (1 = the game's menu words)
float TextWidth(const std::string& s, float scale)
{
    const GameFont* f = Font();
    float w = 0;
    for (size_t i = 0; i < s.size(); i++)
    {
        const unsigned char ch = (unsigned char)s[i];
        if (i) w += kFontGap;
        if (ch == ' ') w += kFontSpace;
        else if (f && ch < 128 && f->has[ch]) w += f->glyphs[ch].w;
        else
        {
            const char buf[2] = { (char)ch, 0 };
            w += UiFont()->CalcTextSizeA((kFontCapBottom - kFontCapTop) * 1.45f, 1e9f, 0, buf).x;
        }
    }
    return w * kFontScale * scale;
}

// Draws s with its caps centred on layout y; alignX 0 = left edge at x, 0.5 = centred, 1 = right.
// Text wider than maxW (layout units) is squeezed, as the game does with long words.
void GameText(ImDrawList* dl, const View& v, float x, float y, float scale, ImU32 col, const std::string& s,
              float alignX = 0.0f, float maxW = 1e9f)
{
    const GameFont* f = Font();
    const float full = TextWidth(s, scale);
    const float squeeze = full > maxW ? maxW / full : 1.0f;
    const float k = kFontScale * scale;   // layout units per font pixel
    float pen = x - full * squeeze * alignX;
    const float capMid = (kFontCapTop + kFontCapBottom) * 0.5f;
    for (size_t i = 0; i < s.size(); i++)
    {
        const unsigned char ch = (unsigned char)s[i];
        if (i) pen += kFontGap * k * squeeze;
        if (ch == ' ')
        {
            pen += kFontSpace * k * squeeze;
            continue;
        }
        if (f && ch < 128 && f->has[ch])
        {
            const GameFont::Glyph& g = f->glyphs[ch];
            dl->AddImage(f->tex, v.Center(pen, y - capMid * k), v.Center(pen + g.w * k * squeeze, y + (32.0f - capMid) * k),
                         g.uv0, g.uv1, col);
            pen += g.w * k * squeeze;
            continue;
        }
        const char buf[2] = { (char)ch, 0 };
        const float size = (kFontCapBottom - kFontCapTop) * 1.45f;   // pixels of the UI font at k = 1
        const float w = UiFont()->CalcTextSizeA(size, 1e9f, 0, buf).x;
        const ImVec2 p = v.Center(pen, y - size * 0.55f * k);
        dl->AddText(UiFont(), size * k * v.sy, p, col, buf);
        pen += w * k * squeeze;
    }
}

std::string Upper(const char* s)
{
    std::string r = s ? s : "";
    for (char& ch : r) ch = (char)std::toupper((unsigned char)ch);
    return r;
}

// ---- the page ----
struct Row
{
    const SettingDesc* desc = nullptr;   // nullptr: a section heading
    SettingPage page = SettingPage::Video;
};

std::vector<Row> BuildRows()
{
    std::vector<Row> rows;
    for (int p = 0; p < (int)SettingPage::Count; p++)
    {
        auto items = SettingsModel_PageItems((SettingPage)p, true);
        if (items.empty()) continue;
        rows.push_back({ nullptr, (SettingPage)p });
        for (const SettingDesc* d : items) rows.push_back({ d, (SettingPage)p });
    }
    return rows;
}

int SelectableCount(const std::vector<Row>& rows)
{
    int n = 0;
    for (const Row& r : rows) n += r.desc != nullptr;
    return n;
}

int RowOfSelectable(const std::vector<Row>& rows, int sel)
{
    for (int i = 0; i < (int)rows.size(); i++)
        if (rows[i].desc && sel-- == 0) return i;
    return -1;
}

// Starts the closing animation; DrawPage reports the page closed once it has played.
void Close(uint32_t sound)
{
    s_sounds.fetch_or(sound);
    s_closing = true;
    s_closeAt = GameClock();
}

void HandleButtons(uint32_t b, std::vector<Row>& rows)
{
    if (s_closing) return;
    if (s_restartPrompt)
    {
        if (b & kGameMenuA)
        {
            LOG_INFO("game menu: restart for the changed settings");
            s_sounds.fetch_or(kGameMenuSeDecide);
            SettingsModel_ClearRestartNeeded();
            App_Restart();
        }
        else if (b & kGameMenuB)
        {
            SettingsModel_ClearRestartNeeded();
            Close(kGameMenuSeCancel);
        }
        return;
    }
    const int n = SelectableCount(rows);
    if (n == 0)
    {
        if (b & kGameMenuB) Close(kGameMenuSeCancel);
        return;
    }
    s_cursor = std::clamp(s_cursor, 0, n - 1);
    if (b & kGameMenuUp)
    {
        s_cursor = (s_cursor + n - 1) % n;
        s_sounds.fetch_or(kGameMenuSeCursor);
    }
    if (b & kGameMenuDown)
    {
        s_cursor = (s_cursor + 1) % n;
        s_sounds.fetch_or(kGameMenuSeCursor);
    }
    const int dir = (b & kGameMenuLeft) ? -1 : (b & (kGameMenuRight | kGameMenuA)) ? 1 : 0;
    if (dir)
    {
        const Row& r = rows[RowOfSelectable(rows, s_cursor)];
        if (SettingsModel_Step(*r.desc, dir, true))
        {
            s_sounds.fetch_or(kGameMenuSeCursor);
            const std::string key = r.desc->key ? r.desc->key : "";
            rows = BuildRows();   // a change can show or hide rows; keep the cursor on this one
            for (int i = 0, sel = 0; i < (int)rows.size(); i++)
                if (rows[i].desc)
                {
                    if (rows[i].desc->key && key == rows[i].desc->key) s_cursor = sel;
                    sel++;
                }
            s_cursor = std::clamp(s_cursor, 0, SelectableCount(rows) - 1);
        }
    }
    if (b & kGameMenuB)
    {
        if (SettingsModel_RestartNeeded())
        {
            s_restartPrompt = true;
            s_promptAt = GameClock();
            s_sounds.fetch_or(kGameMenuSeDecide);
        }
        else
            Close(kGameMenuSeCancel);
    }
}

// The value as the game writes it: "OFF" / "ON" in capitals, other values as they are
std::string ValueText(const std::string& s)
{
    if (s == "Off" || s == "On" || s == "off" || s == "on") return Upper(s.c_str());
    return s;
}

// A chevron of the game's (option_text_0 cursor_r1, drawn pointing right): dir -1 left, +1 right
void DrawChevron(ImDrawList* dl, const View& v, float x, float y, int dir, ImU32 col)
{
    const GameUiScene* sc = Scene("option_text_0");
    GameUiDrawSprite s;
    if (!sc || !CastSprite(*sc, FindCast(*sc, "cursor_r1"), s))
    {
        const float t = 7.0f;
        dl->AddTriangleFilled(v.Center(x + t * dir, y), v.Center(x - t * dir, y - t), v.Center(x - t * dir, y + t), col);
        return;
    }
    if (s.uv0.x > s.uv1.x) std::swap(s.uv0.x, s.uv1.x);
    if (dir < 0) std::swap(s.uv0.x, s.uv1.x);
    dl->AddImage(s.texture, v.Center(x - 7.0f, y - 10.0f), v.Center(x + 7.0f, y + 10.0f), s.uv0, s.uv1, col);
}

// … and turned to point up (dir -1) or down (+1), for "more above / below"
void DrawChevronV(ImDrawList* dl, const View& v, float x, float y, int dir, ImU32 col)
{
    const GameUiScene* sc = Scene("option_text_0");
    GameUiDrawSprite s;
    if (!sc || !CastSprite(*sc, FindCast(*sc, "cursor_r1"), s)) return;
    const float u0 = std::min(s.uv0.x, s.uv1.x), u1 = std::max(s.uv0.x, s.uv1.x);
    const float v0 = std::min(s.uv0.y, s.uv1.y), v1 = std::max(s.uv0.y, s.uv1.y);
    // the image's tip (u1) goes to the top (dir -1) or the bottom
    const ImVec2 p1 = v.Center(x - 10.0f, y - 7.0f), p2 = v.Center(x + 10.0f, y - 7.0f);
    const ImVec2 p3 = v.Center(x + 10.0f, y + 7.0f), p4 = v.Center(x - 10.0f, y + 7.0f);
    if (dir < 0)
        dl->AddImageQuad(s.texture, p1, p2, p3, p4, ImVec2(u1, v0), ImVec2(u1, v1), ImVec2(u0, v1), ImVec2(u0, v0), col);
    else
        dl->AddImageQuad(s.texture, p1, p2, p3, p4, ImVec2(u0, v0), ImVec2(u0, v1), ImVec2(u1, v1), ImVec2(u1, v0), col);
}

// The game's settings page (option_text_0 in option_frame): a 480 x 250 panel at (0, 3), rows
// 50 units apart, the bullet at x -196, the label 12 to its right, the value centred at x 102.
constexpr float kPanelX = 0.0f, kPanelY = 3.0f, kPanelW = 480.0f, kPanelH = 250.0f;
constexpr float kRowH = 50.0f, kHeadH = 30.0f;
constexpr float kBulletX = -196.0f, kLabelX = -184.0f, kValueX = 102.0f;
constexpr float kRowsTop = kPanelY - kPanelH * 0.5f - 7.0f;   // the first row is centred at -104
constexpr float kRowsBottom = kPanelY + kPanelH * 0.5f;

float RowHeight(const Row& r) { return r.desc ? kRowH : kHeadH; }

// ---- the game's animations (CSD tracks, 30 frames a second) ----
constexpr float kFps = 30.0f;

const GameUiAnimation* Anim(const char* scene, const char* name, const GameUiScene** sceneOut = nullptr)
{
    const GameUiScene* sc = Scene(scene);
    if (sceneOut) *sceneOut = sc;
    return sc ? sc->Animation(name) : nullptr;
}

// A cast's animated alpha (0..1) in an animation; `fallback` when it has no colour track
float TrackAlpha(const char* scene, const char* anim, const char* cast, float frame, float fallback = 1.0f)
{
    const GameUiScene* sc = nullptr;
    const GameUiAnimation* a = Anim(scene, anim, &sc);
    const int c = sc ? FindCast(*sc, cast) : -1;
    const GameUiTrack* t = a && c >= 0 ? a->Find(c, GameUiTrack::Color) : nullptr;
    return t ? (float)(t->Rgba(frame) & 0xFF) / 255.0f : fallback;
}

const GameUiTrack* Track(const char* scene, const char* anim, int cast, GameUiTrack::Prop prop)
{
    const GameUiAnimation* a = Anim(scene, anim);
    return a ? a->Find(cast, prop) : nullptr;
}

float Clamp01(double t) { return (float)std::clamp(t, 0.0, 1.0); }

// Multiplies the alpha of the vertices added since `start` by a
void Fade(ImDrawList* dl, int start, float a)
{
    if (a >= 1.0f) return;
    a = std::max(a, 0.0f);
    for (int i = start; i < dl->VtxBuffer.Size; i++)
    {
        ImDrawVert& vt = dl->VtxBuffer[i];
        const uint32_t al = (vt.col >> IM_COL32_A_SHIFT) & 0xFF;
        vt.col = (vt.col & ~IM_COL32_A_MASK) | ((uint32_t)(al * a + 0.5f) << IM_COL32_A_SHIFT);
    }
}

// Turns the vertices added since `start` round a window point (degrees, clockwise as the game's)
void Turn(ImDrawList* dl, int start, ImVec2 c, float degrees)
{
    if (degrees == 0.0f) return;
    const float r = degrees * 3.14159265f / 180.0f, cs = std::cos(r), sn = std::sin(r);
    for (int i = start; i < dl->VtxBuffer.Size; i++)
    {
        ImDrawVert& vt = dl->VtxBuffer[i];
        const float x = vt.pos.x - c.x, y = vt.pos.y - c.y;
        vt.pos = ImVec2(c.x + x * cs - y * sn, c.y + x * sn + y * cs);
    }
}

// The frame's scanline (option_frame Usual_Anim, 480 frames, looping): a faint band that grows,
// sweeps down the panel and shrinks every 16 seconds. Its parent ("box") stretches its y 25x.
void DrawScanline(ImDrawList* dl, const View& v, float frame, float alpha)
{
    const GameUiScene* sc = nullptr;
    const GameUiAnimation* a = Anim("option_frame", "Usual_Anim", &sc);
    const int cast = sc ? FindCast(*sc, "scanline") : -1;
    GameUiDrawSprite s;
    if (!a || cast < 0 || !CastSprite(*sc, cast, s)) return;
    const GameUiTrack* ty = a->Find(cast, GameUiTrack::Y);
    const GameUiTrack* tsy = a->Find(cast, GameUiTrack::ScaleY);
    const GameUiTrack* tc = a->Find(cast, GameUiTrack::Color);
    if (!ty || !tsy || !tc) return;
    const float sy = tsy->Float(frame);
    if (sy <= 0.0f) return;
    const float y = kPanelY + ty->Float(frame) * 480.0f * 25.0f;
    const uint32_t c = tc->Rgba(frame);
    const ImU32 col = IM_COL32(c >> 24, (c >> 16) & 0xFF, (c >> 8) & 0xFF, (int)((c & 0xFF) * alpha));
    const GameUiCast& k = sc->casts[cast];   // quad -5,-71 .. 5,13; 51x wide
    const float top = k.quad[1] * 480.0f * sy, bottom = k.quad[7] * 480.0f * sy;
    const float half = std::fabs(k.quad[6] - k.quad[0]) * 640.0f * 0.5f * k.scaleX;
    // the band is as wide as the frame with its 19-unit edges; keep it inside those
    constexpr float kEdge = 19.0f;
    dl->PushClipRect(v.Center(kPanelX - kPanelW * 0.5f - kEdge, kPanelY - kPanelH * 0.5f - kEdge),
                     v.Center(kPanelX + kPanelW * 0.5f + kEdge, kPanelY + kPanelH * 0.5f + kEdge), true);
    dl->AddImage(s.texture, v.Center(kPanelX - half, y + top), v.Center(kPanelX + half, y + bottom), s.uv0, s.uv1, col);
    dl->PopClipRect();
}

// How far the page's intro is (option_frame / option_text_0 Intro_Anim, 15 frames): forwards as
// the page opens, backwards as it closes (the game replays it in reverse on B).
float IntroFrame(double now, bool* done)
{
    *done = false;
    const GameUiAnimation* a = Anim("option_frame", "Intro_Anim");
    const float len = a ? a->frames : 15.0f;
    if (!s_closing) return std::min((float)((now - s_openAt) * kFps), len);
    const float f = len - (float)((now - s_closeAt) * kFps);
    if (f <= 0.0f) *done = true;
    return std::max(f, 0.0f);
}

void DrawPage(ImDrawList* dl, const View& v, bool fromPause)
{
    std::vector<Row> rows = BuildRows();
    if (!s_wasPage)
    {
        s_cursor = 0;
        s_scroll = 0;
        s_restartPrompt = false;
        s_closing = false;
        s_openAt = GameClock();
        // preload the textures before the first draw (Vulkan uploads on first use)
        for (const char* sc : { "option_frame", "option_icon", "option_text_0" })
            if (const GameUiScene* s = Scene(sc))
                for (int i = 0; i < (int)s->casts.size(); i++)
                {
                    GameUiDrawSprite tmp;
                    CastSprite(*s, i, tmp);
                }
        Font();
    }
    HandleButtons(s_buttons.exchange(0), rows);
    if (s_closed) return;

    const double now = GameClock();
    bool done = false;
    const float f = IntroFrame(now, &done);
    if (done)
    {
        s_closing = false;
        s_restartPrompt = false;
        s_closed = true;
        return;
    }
    // the game's tracks: the frame and the row labels fade in over frames 5-10, the values
    // (children of the rows) over 10-15
    const float frameA = TrackAlpha("option_frame", "Intro_Anim", "frame", f);
    const float rowsA = TrackAlpha("option_text_0", "Intro_Anim", "choise", f);
    const float valuesA = TrackAlpha("option_text_0", "Intro_Anim", "choice_level", f);

    if (fromPause)
    {
        const int dim = dl->VtxBuffer.Size;
        dl->AddRectFilled(ImVec2(v.x, v.y), ImVec2(v.x + v.w, v.y + v.h), IM_COL32(0, 0, 20, 170));
        Fade(dl, dim, frameA);
    }
    const int frameStart = dl->VtxBuffer.Size;
    DrawGameFrame(dl, v, kPanelX, kPanelY, kPanelW, kPanelH);
    // the frame's Usual_Anim (the scanline) runs once the intro is over
    const double usual = now - s_openAt - 15.0 / kFps;
    if (usual > 0.0) DrawScanline(dl, v, (float)std::fmod(usual * kFps, 480.0), 1.0f);
    Fade(dl, frameStart, frameA);
    const int contentStart = dl->VtxBuffer.Size;
    if (fromPause) GameText(dl, v, kPanelX - kPanelW * 0.5f, kPanelY - kPanelH * 0.5f - 40.0f, 1.25f, kCyan, "SETTINGS");

    // keep the selected row in view, with its section heading when that is just above it
    const int selRow = RowOfSelectable(rows, std::clamp(s_cursor, 0, std::max(0, SelectableCount(rows) - 1)));
    const float avail = kRowsBottom - kRowsTop;
    if (selRow >= 0)
    {
        const int want = (selRow > 0 && !rows[selRow - 1].desc) ? selRow - 1 : selRow;
        if (want < s_scroll) s_scroll = want;
        for (;;)
        {
            float h = 0;
            for (int i = s_scroll; i <= selRow; i++) h += RowHeight(rows[i]);
            if (h <= avail || s_scroll >= selRow) break;
            s_scroll++;
        }
    }
    s_scroll = std::clamp(s_scroll, 0, std::max(0, (int)rows.size() - 1));

    // The selected row's loop (option_text_0 Usual_Anim_<row>, 60 frames; the game restarts it
    // when the cursor moves, and it starts as the intro ends): the bullet's glow pulses, and the
    // double chevrons beside the value ripple outwards every 30 frames. Before it runs (the
    // intro) the intro's tracks have them hidden.
    if (s_cursor != s_rowLast)
    {
        s_rowLast = s_cursor;
        s_rowAt = now;
    }
    const double rowStart = std::max(s_rowAt, s_openAt + 15.0 / kFps);
    const float fu = now < rowStart || s_closing ? -1.0f : (float)std::fmod((now - rowStart) * kFps, 60.0);
    const float glowA = fu < 0 ? 0.0f : TrackAlpha("option_text_0", "Usual_Anim_0", "block_brilliance", fu);
    const float chev1A = fu < 0 ? 0.0f : TrackAlpha("option_text_0", "Usual_Anim_0", "cursor_l1", fu);
    const float chev2A = fu < 0 ? 0.0f : TrackAlpha("option_text_0", "Usual_Anim_0", "cursor_l2", fu);

    const GameUiScene* textScene = Scene("option_text_0");
    GameUiDrawSprite bullet, glow;
    const bool haveBullet = textScene && CastSprite(*textScene, FindCast(*textScene, "block_0"), bullet);
    const bool haveGlow = textScene && CastSprite(*textScene, FindCast(*textScene, "block_brilliance"), glow);
    float y = kRowsTop;
    int last = s_scroll;
    for (int i = s_scroll; i < (int)rows.size(); i++)
    {
        const Row& r = rows[i];
        const float h = RowHeight(r);
        if (y + h > kRowsBottom + 0.5f) break;
        last = i;
        const float mid = y + h * 0.5f;
        if (i > s_scroll) DrawRowLine(dl, v, kPanelX, y);
        if (!r.desc)
        {
            GameText(dl, v, kBulletX - 5.0f, mid + 2.0f, 0.62f, IM_COL32(0, 255, 255, 150),
                     Upper(SettingsModel_PageName(r.page)));
            y += h;
            continue;
        }
        const bool sel = i == selRow;
        const ImU32 col = sel ? kYellow : kCyan;
        if (sel && haveGlow && glowA > 0.0f)   // block_brilliance: 18 x 18 at 1.33x, yellow
            dl->AddImage(glow.texture, v.Center(kBulletX - 12.0f, mid - 12.0f), v.Center(kBulletX + 12.0f, mid + 12.0f), glow.uv0,
                         glow.uv1, IM_COL32(255, 255, 0, (int)(255 * glowA)));
        if (haveBullet)
            dl->AddImage(bullet.texture, v.Center(kBulletX - 5.0f, mid - 5.0f), v.Center(kBulletX + 5.0f, mid + 5.0f), bullet.uv0,
                         bullet.uv1, col);
        else
            dl->AddRectFilled(v.Center(kBulletX - 5.0f, mid - 5.0f), v.Center(kBulletX + 5.0f, mid + 5.0f), col, 2.0f * v.sy);
        GameText(dl, v, kLabelX, mid, 1.0f, col, Upper(r.desc->label), 0.0f, kValueX - 70.0f - kLabelX);
        const std::string value = ValueText([&] {
            const char* c = SettingsModel_ChoiceLabel(*r.desc, SettingsModel_GetIndex(*r.desc));
            return std::string(c ? c : "");
        }());
        const int valueStart = dl->VtxBuffer.Size;
        GameText(dl, v, kValueX, mid, 1.0f, col, value, 0.5f, 150.0f);
        if (sel)
        {
            const float half = std::max(40.0f, std::min(TextWidth(value, 1.0f), 150.0f) * 0.5f + 18.0f);
            // cursor_l1 / r1, and l2 / r2 10 units further out
            const ImU32 c1 = IM_COL32(255, 255, 0, (int)(255 * chev1A)), c2 = IM_COL32(255, 255, 0, (int)(255 * chev2A));
            if (chev1A > 0.0f)
            {
                DrawChevron(dl, v, kValueX - half, mid, -1, c1);
                DrawChevron(dl, v, kValueX + half, mid, 1, c1);
            }
            if (chev2A > 0.0f)
            {
                DrawChevron(dl, v, kValueX - half - 10.0f, mid, -1, c2);
                DrawChevron(dl, v, kValueX + half + 10.0f, mid, 1, c2);
            }
        }
        Fade(dl, valueStart, valuesA);   // times the rows' fade below, as a child of the row
        y += h;
    }
    // more above / below, just inside the frame (clear of its outline and of the row text)
    if (s_scroll > 0) DrawChevronV(dl, v, kPanelX, kPanelY - kPanelH * 0.5f + 8.0f, -1, kCyan);
    if (last + 1 < (int)rows.size()) DrawChevronV(dl, v, kPanelX, kPanelY + kPanelH * 0.5f - 8.0f, 1, kCyan);

    // help for the selected row, between the panel and the game's button bar
    if (selRow >= 0 && rows[selRow].desc)
    {
        std::string help = rows[selRow].desc->help ? rows[selRow].desc->help : "";
        if (rows[selRow].desc->needsRestart) help = help.empty() ? "Takes effect after a restart." : help + "  (Restart)";
        if (!help.empty()) GameText(dl, v, kPanelX, 157.0f, 0.62f, kWhite, help, 0.5f, 600.0f);
    }
    if (fromPause)
        GameText(dl, v, kPanelX, 188.0f, 0.8f, kCyan, "<>  CHANGE        B  BACK", 0.5f);

    Fade(dl, contentStart, rowsA);

    if (s_restartPrompt)
    {
        // the same intro as the page, from when the prompt came up (and the page's on closing)
        const float pf = std::min((float)((now - s_promptAt) * kFps), f >= 15.0f || !s_closing ? 15.0f : f);
        const float promptA = TrackAlpha("option_frame", "Intro_Anim", "frame", s_closing ? f : pf);
        const float promptTextA = TrackAlpha("option_text_0", "Intro_Anim", "choise", s_closing ? f : pf);
        const int dimStart = dl->VtxBuffer.Size;
        dl->AddRectFilled(ImVec2(v.x, v.y), ImVec2(v.x + v.w, v.y + v.h), IM_COL32(0, 0, 20, 140));
        DrawGameFrame(dl, v, 0.0f, 3.0f, 340.0f, 80.0f);
        Fade(dl, dimStart, promptA);
        const int textStart = dl->VtxBuffer.Size;
        GameText(dl, v, 0.0f, -15.0f, 1.0f, kYellow, "RESTART TO APPLY THE CHANGES?", 0.5f, 320.0f);
        GameText(dl, v, -80.0f, 24.0f, 0.9f, kCyan, "A  RESTART NOW", 0.5f);
        GameText(dl, v, 90.0f, 24.0f, 0.9f, kCyan, "B  LATER", 0.5f);
        Fade(dl, textStart, promptTextA);
    }
}

// The prompt comes and goes with the pause menu, as the menu's own button hints do (ui_pause
// hint Intro_Anim, 10 frames: its window fades in and slides 30 units down into place over
// frames 2-7; the game plays the intro backwards on the way out). Wall time, not GameClock():
// the menu stops calling our hook (and so the game clock) once its outro has removed it.
constexpr float kPromptIntro = 10.0f;
double s_promptInAt = -1e9, s_promptOutAt = -1e9;
float s_promptOutFrom = 0.0f;

bool IsPauseMenu(GameMenuWhere w)
{
    return w == GameMenuWhere::PauseOpening || w == GameMenuWhere::PausePrompt || w == GameMenuWhere::PauseClosing;
}

// Where the prompt is in the hint intro (0 .. kPromptIntro), given where we were last frame
float PromptFrame(GameMenuWhere where, GameMenuWhere last, double now)
{
    const auto inFrame = [&] { return std::min((float)((now - s_promptInAt) * kFps), kPromptIntro); };
    if (where == GameMenuWhere::PauseClosing)
    {
        if (last != GameMenuWhere::PauseClosing)
        {
            s_promptOutFrom = last == GameMenuWhere::PauseOpening || last == GameMenuWhere::PausePrompt ? inFrame() : 0.0f;
            s_promptOutAt = now;
        }
        return std::max(s_promptOutFrom - (float)((now - s_promptOutAt) * kFps), 0.0f);
    }
    // opening, or back from our page: in from the start
    if (last != GameMenuWhere::PauseOpening && last != GameMenuWhere::PausePrompt) s_promptInAt = now;
    return inFrame();
}

// Bottom right while the pause menu is up: View opens our page (while it takes input)
void DrawPausePrompt(ImDrawList* dl, const View& v, float frame)
{
    const float t = std::clamp((frame - 2.0f) / 5.0f, 0.0f, 1.0f);
    if (t <= 0.0f) return;
    const float halfW = v.w * 0.5f / v.sx, halfH = v.h * 0.5f / v.sy;
    const std::string text = "VIEW  SETTINGS";
    const float w = TextWidth(text, 0.8f) + 24.0f;
    const float cx = halfW - 30.0f - w * 0.5f, cy = halfH - 36.0f - 30.0f * (1.0f - t);
    const int start = dl->VtxBuffer.Size;
    DrawGameFrame(dl, v, cx, cy, w, 18.0f);
    GameText(dl, v, cx, cy, 0.8f, kCyan, text, 0.5f);
    Fade(dl, start, t);
}
}   // namespace

bool GameMenu_Enabled()
{
    static const bool on = [] {
        const char* e = std::getenv("SCR_GAME_MENU");
        return !(e && e[0] == '0');
    }();
    return on;
}

void GameMenu_SetWhere(GameMenuWhere where)
{
    s_where = (uint32_t)where;
    s_whereMs = Platform_TickMs();
    s_whereFrame = Perf_GuestFrameIndex();
}
GameMenuWhere GameMenu_Where()
{
    // The hooks set it every guest step; a menu the game has deleted stops calling them. Count
    // the steps the game took without a hook call, not wall time: a hitch, or the game paused
    // while the window is in the background, must not close the page. The time limit only
    // covers a game that stopped stepping on its own (a load that does not use the frame loop).
    extern std::atomic<bool> g_pauseRequested;
    const uint64_t steps = Perf_GuestFrameIndex() - s_whereFrame.load();
    if (steps >= 3) return GameMenuWhere::None;
    if (!g_pauseRequested.load() && Platform_TickMs() - s_whereMs.load() > 2000) return GameMenuWhere::None;
    return (GameMenuWhere)s_where.load();
}
void GameMenu_SetGameTabs(int tabs) { s_gameTabs = tabs; }
void GameMenu_PushButtons(uint32_t pressed)
{
    if (pressed) s_buttons.fetch_or(pressed);
}
uint32_t GameMenu_TakeSounds() { return s_sounds.exchange(0); }
bool GameMenu_TakeClosed() { return s_closed.exchange(false); }

bool GameMenu_RequestPausePage()
{
    if (!GameMenu_Enabled() || GameMenu_Where() != GameMenuWhere::PausePrompt) return false;
    s_pauseRequest = true;
    return true;
}
bool GameMenu_TakePausePageRequest() { return s_pauseRequest.exchange(false); }

bool GameMenu_WantsDraw() { return GameMenu_Enabled() && GameMenu_Where() != GameMenuWhere::None; }

void GameMenu_SetFont(ImFont* font) { s_font = font; }

void GameMenu_OptionsIntroStarted() { s_introStarted = true; }
void GameMenu_AdvanceClock(float dt)
{
    if (!(dt > 0.0f)) return;
    s_gameClock.store(s_gameClock.load(std::memory_order_relaxed) + std::min(dt, 0.25f), std::memory_order_relaxed);
}
void GameMenu_SetScreenFade(float black) { s_screenBlack = std::clamp(black, 0.0f, 1.0f); }

void GameMenu_Draw(float w, float h)
{
    const GameMenuWhere where = GameMenu_Where();
    const bool page = where == GameMenuWhere::OptionsPage || where == GameMenuWhere::PausePage;
    static GameMenuWhere s_last = GameMenuWhere::None;
    const GameMenuWhere last = s_last;
    if (where == GameMenuWhere::None)
    {
        s_wasPage = false;
        s_last = where;
        return;
    }
    const View v = MakeView(w, h);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const bool options = where == GameMenuWhere::OptionsIcons || where == GameMenuWhere::OptionsTab ||
                         where == GameMenuWhere::OptionsPage;
    const double now = GameClock();
    if (where == GameMenuWhere::OptionsTab && s_last != GameMenuWhere::OptionsTab) s_tabAt = now;
    if (page && !s_wasPage) s_openAt = now;   // DrawPage resets the rest
    if (s_introStarted.exchange(false)) s_introAt = now;
    s_last = where;
    if (options)
    {
        const int tabs = std::clamp(s_gameTabs.load(), 1, 4);
        // Our icon moves with the tracks of the game's last icon (icon_4): its glow pulses
        // (option_icon_cursor Usual_Anim_3, 60 frames, looping) while it is selected; as the
        // page opens its glyph spins and the face turns yellow at the end (Intro_2_Anim_3).
        // The hook turns the game's own glow off while ours is selected.
        const GameUiScene* ic = Scene("option_icon");
        const int icon4 = ic ? FindCast(*ic, "icon_4") : -1;
        const int img4 = icon4 >= 0 ? FindCast(*ic, "icon_img", icon4) : -1;
        // As the menu opens the game's unselected icons fade in on its intro (option_icon
        // Intro_Anim_<n>, 15 frames: the face over frames 5-10, the glyph over 10-15); ours
        // takes icon_1's tracks of Intro_Anim_3 (unselected there). On top, the game's screen
        // fade (in on opening, out on leaving) dims ours as it does the picture under it.
        const int icon1 = ic ? FindCast(*ic, "icon_1") : -1;
        const int img1 = icon1 >= 0 ? FindCast(*ic, "icon_img", icon1) : -1;
        const float fi = (float)((now - s_introAt) * kFps);
        float alpha = 1.0f - s_screenBlack.load(), glyphAlpha = 1.0f;
        if (fi < 15.0f)
        {
            const GameUiTrack* faceT = Track("option_icon", "Intro_Anim_3", icon1, GameUiTrack::Color);
            const GameUiTrack* glyphT = Track("option_icon", "Intro_Anim_3", img1, GameUiTrack::Color);
            if (faceT) alpha *= (float)(faceT->Rgba(fi) & 0xFF) / 255.0f;
            if (glyphT) glyphAlpha = (float)(glyphT->Rgba(fi) & 0xFF) / 255.0f;
        }
        if (where == GameMenuWhere::OptionsTab)
        {
            const float f = (float)std::fmod((now - s_tabAt) * kFps, 60.0);
            DrawIcon(dl, v, tabs, kCyan, true, TrackAlpha("option_icon_cursor", "Usual_Anim_3", "icon_brilliance", f, 0.8f), 0.0f,
                     alpha, glyphAlpha);
        }
        else if (where == GameMenuWhere::OptionsPage)
        {
            const float f = (float)((now - s_openAt) * kFps);
            const GameUiTrack* face = Track("option_icon", "Intro_2_Anim_3", icon4, GameUiTrack::Color);
            const GameUiTrack* spin = Track("option_icon", "Intro_2_Anim_3", img4, GameUiTrack::Rotation);
            ImU32 col = kYellow;
            if (face && !s_closing)
            {
                const uint32_t c = face->Rgba(f);
                col = IM_COL32(c >> 24, (c >> 16) & 0xFF, (c >> 8) & 0xFF, 255);
            }
            DrawIcon(dl, v, tabs, col, true, 0.0f, spin && !s_closing ? spin->Float(f) : 0.0f);
        }
        else
            DrawIcon(dl, v, tabs, kCyan, true, 0.0f, 0.0f, alpha, glyphAlpha);
    }
    if (IsPauseMenu(where)) DrawPausePrompt(dl, v, PromptFrame(where, last, ImGui::GetTime()));
    if (page) DrawPage(dl, v, where == GameMenuWhere::PausePage);
    else s_buttons = 0;
    s_wasPage = page && !s_closed;
}
