#include "settings_model.h"

#include "../audio/audio_out.h"
#include "../config.h"
#include "../gx/video.h"
#include "../gx/vk/vk_device.h"
#include "../gx/vk/vk_gx.h"
#include "../input/gamepad.h"
#include "../log.h"
#include "../perf.h"

#include <cstdio>
#include <cstring>
#include <string>

extern bool g_asyncShaders;
void Renderer_ResetSamplers();

namespace
{
bool s_restartNeeded = false;

const SettingChoice kOffOn[] = { { "Off", 0 }, { "On", 1 } };

// ---- Video ----
struct Preset
{
    int internalScale, anisotropy;
    bool vsync;
};
// Each preset also sets asyncShaders and gpuThread on and integerScale off.
// Frame rate and window size are not part of a preset.
const Preset kPresets[] = { { 1, 1, false }, { 2, 1, false }, { 3, 4, false }, { 4, 16, true } };
const SettingChoice kPresetChoices[] = {
    { "Low-end", 0 }, { "Performance", 1 }, { "Balanced", 2 }, { "Quality", 3 }, { "Custom", 4 },
};

int PresetGet()
{
    const Config& c = g_config;
    for (int i = 0; i < 4; i++)
    {
        const Preset& p = kPresets[i];
        if (c.internalScale == p.internalScale && c.anisotropy == p.anisotropy && c.asyncShaders && c.gpuThread &&
            c.vsync == p.vsync && !c.integerScale)
            return i;
    }
    return 4;
}

void PresetSet(int i)
{
    if (i < 0 || i >= 4) return;
    Config& c = g_config;
    c.internalScale = kPresets[i].internalScale;
    c.anisotropy = kPresets[i].anisotropy;
    c.asyncShaders = true;
    c.gpuThread = true;
    c.vsync = kPresets[i].vsync;
    c.integerScale = false;
}

const int kSizes[][2] = { { 1280, 720 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 } };
const SettingChoice kSizeChoices[] = {
    { "1280 x 720", 0 }, { "1600 x 900", 1 }, { "1920 x 1080", 2 }, { "2560 x 1440", 3 }, { "3840 x 2160", 4 },
};

int WindowSizeGet()
{
    int idx = 0;
    for (int i = 0; i < 5; i++)
        if (kSizes[i][0] == g_config.windowWidth && kSizes[i][1] == g_config.windowHeight) idx = i;
    return idx;
}

void WindowSizeSet(int i)
{
    g_config.windowWidth = kSizes[i][0];
    g_config.windowHeight = kSizes[i][1];
}

// A202: D3D11 is the product renderer (DX11 heavy TR perf). Vulkan is not offered.
const SettingChoice kRendererChoices[] = { { "D3D11 (DXVK on Linux)", 0 } };
int RendererGet() { return 0; }
void RendererSet(int) { g_config.renderer = "d3d11"; }

const SettingChoice kFpsChoices[] = { { "30 (original)", 30 }, { "60", 60 }, { "Unlocked (experimental)", 0 } };

const SettingChoice kFpsCapChoices[] = {
    { "Display refresh rate", 0 }, { "60", 60 }, { "120", 120 }, { "144", 144 }, { "165", 165 }, { "240", 240 },
};

const SettingChoice kScaleChoices[] = {
    { "Auto", 0 },
    { "1x (640 x 528)", 1 },
    { "2x (1280 x 1056)", 2 },
    { "3x (1920 x 1584)", 3 },
    { "4x (2560 x 2112)", 4 },
    { "5x (3200 x 2640)", 5 },
    { "6x (3840 x 3168)", 6 },
};

const char* ScaleLabel(int index)
{
    if (index != 0) return nullptr;
    static char autoName[64];
    const int autoScale = Config_ResolveInternalScale(0);
    std::snprintf(autoName, sizeof(autoName), "Auto (%dx · %d x %d)", autoScale, 640 * autoScale, 528 * autoScale);
    return autoName;
}

const SettingChoice kAnisoChoices[] = {
    { "Off (as the game sets it)", 1 }, { "2x", 2 }, { "4x", 4 }, { "8x", 8 }, { "16x", 16 },
};

template <size_t N>
constexpr int Count(const SettingChoice (&)[N])
{
    return (int)N;
}

std::vector<SettingDesc> Build()
{
    std::vector<SettingDesc> v;
    const SettingPage V = SettingPage::Video, A = SettingPage::Audio, C = SettingPage::Controls;
    const SettingKind T = SettingKind::Toggle, Ch = SettingKind::Choice;

    v.push_back({ .key = "graphics_preset", .page = V, .kind = Ch, .label = "Graphics preset",
                  .help = "Applies internal resolution, anisotropic filtering, VSync and related options. "
                          "Frame rate and window size are unchanged. Further tweaks switch to Custom.",
                  .choices = kPresetChoices, .choiceCount = Count(kPresetChoices), .pickableCount = 4,
                  .getIndex = PresetGet, .setIndex = PresetSet,
                  .needsRestart = true,   // resolution / vsync need a restart prompt path
                  .restartTag = false });

    // Display
    v.push_back({ .key = "fullscreen", .page = V, .kind = T, .label = "Fullscreen",
                  .help = "Enter fullscreen. Host fullscreen hotkey (default F11) or Alt+Enter also toggle it.",
                  .boolField = &Config::fullscreen });
    v.push_back({ .key = "exclusive_fullscreen", .page = V, .kind = T, .label = "Exclusive fullscreen",
                  .help = "Linux: change the monitor mode (lower latency on some setups). Off = borderless desktop "
                          "fullscreen. Windows stays borderless.",
                  .boolField = &Config::exclusiveFullscreen });
    v.push_back({ .key = "vsync", .page = V, .kind = T, .label = "VSync",
                  .help = "Synchronise Present with the host display refresh (60/120/165/…), not emulated VI. "
                          "Off allows faster presentation (tearing possible). Restart may be needed after changing.",
                  .boolField = &Config::vsync });
    v.push_back({ .key = "widescreen", .page = V, .kind = T, .label = "Widescreen (16:9)",
                  .help = "16:9 like the Wii's widescreen setting. Off: 4:3.", .boolField = &Config::widescreen,
                  .needsRestart = true });
    v.push_back({ .key = "integer_scale", .page = V, .kind = T, .label = "Integer scaling",
                  .help = "Present at the largest whole-number multiple of 640×360 (16:9) or 640×480 (4:3) that fits; "
                          "letterbox the rest. Off = fill the window while keeping aspect.",
                  .boolField = &Config::integerScale });
    v.push_back({ .key = "window_size", .page = V, .kind = Ch, .label = "Window size",
                  .help = "Size of the window when not fullscreen.", .choices = kSizeChoices,
                  .choiceCount = Count(kSizeChoices), .getIndex = WindowSizeGet, .setIndex = WindowSizeSet });

    // Rendering
    v.push_back({ .key = "renderer", .page = V, .kind = Ch, .label = "Renderer",
                  .help = "D3D11 is the only product GPU path (Linux: DXVK). Applied on next game start.",
                  .choices = kRendererChoices, .choiceCount = Count(kRendererChoices), .getIndex = RendererGet,
                  .setIndex = RendererSet, .needsRestart = true });
    v.push_back({ .key = "frame_rate", .page = V, .kind = Ch, .label = "Frame rate",
                  .help = "30 = native wait=2. 60 = true 60 Hz guest (wait=1) with spring cooldown gate. "
                          "Unlocked = one game step per frame with the real frame time as the step, up to "
                          "the limit below. Experimental: some gimmicks may behave differently.",
                  .choices = kFpsChoices, .choiceCount = Count(kFpsChoices), .intField = &Config::frameRate,
                  .needsRestart = true });
    v.push_back({ .key = "unlocked_fps_limit", .page = V, .kind = Ch, .label = "Unlocked FPS limit",
                  .help = "Only when Frame rate is Unlocked: the most frames per second the game runs at. "
                          "Display refresh rate = match the monitor. 30/60 modes ignore this.",
                  .choices = kFpsCapChoices, .choiceCount = Count(kFpsCapChoices), .intField = &Config::hostFpsCap,
                  .visible = [] { return g_config.frameRate == 0; },
                  .apply = [] { Perf_SetHostFpsCap(g_config.hostFpsCap); } });
    v.push_back({ .key = "fps_overlay", .page = V, .kind = T, .label = "Show FPS overlay",
                  .help = "Draw FPS, frame time and other performance figures in the corner while playing.",
                  .boolField = &Config::showFpsOverlay });
    v.push_back({ .key = "internal_resolution", .page = V, .kind = Ch, .label = "Internal resolution",
                  .help = "Auto matches the primary display (capped at 2x for playability). "
                          "Use Balanced/Quality or a fixed multiple for sharper EFB.",
                  .choices = kScaleChoices, .choiceCount = Count(kScaleChoices), .intField = &Config::internalScale,
                  .choiceLabel = ScaleLabel, .needsRestart = true });
    v.push_back({ .key = "anisotropy", .page = V, .kind = Ch, .label = "Anisotropic filtering",
                  .help = "Sharper textures at grazing angles.", .choices = kAnisoChoices,
                  .choiceCount = Count(kAnisoChoices), .intField = &Config::anisotropy });
    v.push_back({ .key = "async_shaders", .page = V, .kind = T, .label = "Compile shaders in the background",
                  .help = "Avoids hitches when new effects appear; an object may then show up a frame late.",
                  .boolField = &Config::asyncShaders });
    v.push_back({ .key = "gpu_thread", .page = V, .kind = T, .label = "Graphics on a second CPU core",
                  .help = "Like Dolphin's dual core mode. Leave on unless debugging.", .boolField = &Config::gpuThread,
                  .needsRestart = true });
    v.push_back({ .key = "texture_packs", .page = V, .kind = T, .label = "HD texture packs",
                  .help = "Dolphin-format packs in textures/<game ID> (e.g. SNCP8P, SNCE8P or SNC) next to the game, "
                          "game/textures or Dolphin's Load/Textures.",
                  .boolField = &Config::texturePack, .needsRestart = true });

    // Audio
    v.push_back({ .key = "remote_speaker", .page = A, .kind = T, .label = "Wii Remote speaker sounds",
                  .help = "Play the sounds the game sends to the Wii Remote speaker through the PC.",
                  .boolField = &Config::remoteSpeaker });

    // Controls
    v.push_back({ .key = "rumble", .page = C, .kind = T, .label = "Rumble",
                  .help = "Vibrate the controller where the Wii Remote would rumble.", .boolField = &Config::rumble });
    return v;
}
}   // namespace

const char* SettingsModel_PageName(SettingPage page)
{
    switch (page)
    {
    case SettingPage::Video: return "Video";
    case SettingPage::Audio: return "Audio";
    case SettingPage::Controls: return "Controls";
    default: return "";
    }
}

const std::vector<SettingDesc>& SettingsModel_All()
{
    static const std::vector<SettingDesc> all = Build();
    return all;
}

const SettingDesc* SettingsModel_Find(const char* key)
{
    for (const SettingDesc& d : SettingsModel_All())
        if (!std::strcmp(d.key, key)) return &d;
    return nullptr;
}

bool SettingsModel_IsVisible(const SettingDesc& d) { return !d.visible || d.visible(); }

std::vector<const SettingDesc*> SettingsModel_PageItems(SettingPage page, bool visibleOnly)
{
    std::vector<const SettingDesc*> out;
    for (const SettingDesc& d : SettingsModel_All())
        if (d.page == page && (!visibleOnly || SettingsModel_IsVisible(d))) out.push_back(&d);
    return out;
}

int SettingsModel_ChoiceCount(const SettingDesc& d) { return d.kind == SettingKind::Toggle ? 2 : d.choiceCount; }

int SettingsModel_PickableCount(const SettingDesc& d)
{
    const int n = SettingsModel_ChoiceCount(d);
    return d.kind == SettingKind::Choice && d.pickableCount > 0 && d.pickableCount < n ? d.pickableCount : n;
}

const char* SettingsModel_ChoiceLabel(const SettingDesc& d, int index)
{
    if (index < 0 || index >= SettingsModel_ChoiceCount(d)) return "";
    if (d.choiceLabel)
        if (const char* l = d.choiceLabel(index)) return l;
    return d.kind == SettingKind::Toggle ? kOffOn[index].label : d.choices[index].label;
}

int SettingsModel_GetIndex(const SettingDesc& d)
{
    if (d.getIndex) return d.getIndex();
    if (d.kind == SettingKind::Toggle) return d.boolField && g_config.*d.boolField ? 1 : 0;
    int cur = 0;
    if (d.intField)
        for (int i = 0; i < d.choiceCount; i++)
            if (d.choices[i].value == g_config.*d.intField) cur = i;
    return cur;
}

bool SettingsModel_SetIndex(const SettingDesc& d, int index)
{
    if (index < 0 || index >= SettingsModel_PickableCount(d) || index == SettingsModel_GetIndex(d)) return false;
    if (d.setIndex)
        d.setIndex(index);
    else if (d.kind == SettingKind::Toggle && d.boolField)
        g_config.*d.boolField = index != 0;
    else if (d.intField)
        g_config.*d.intField = d.choices[index].value;
    else
        return false;
    if (d.apply) d.apply();
    return true;
}

bool SettingsModel_Step(const SettingDesc& d, int dir, bool inGame)
{
    const int n = SettingsModel_PickableCount(d);
    if (n < 2 || dir == 0) return false;
    int cur = SettingsModel_GetIndex(d);
    // From a display-only choice (Custom), right goes to the first choice and left to the last.
    if (cur >= n) cur = dir > 0 ? -1 : n;
    const int next = ((cur + (dir > 0 ? 1 : -1)) % n + n) % n;
    if (!SettingsModel_SetIndex(d, next)) return false;
    SettingsModel_Commit(inGame, d.needsRestart);
    return true;
}

void SettingsModel_ApplyLive()
{
    g_videoConfig.vsync = g_config.vsync;
    g_videoConfig.widescreen = g_config.widescreen;
    g_videoConfig.integerScale = g_config.integerScale;
    g_asyncShaders = g_config.asyncShaders;
    // Re-apply fullscreen so exclusive↔borderless mode changes take effect live.
    Video_SetFullscreen(g_config.fullscreen);
    Video_SetWindowSize(g_config.windowWidth, g_config.windowHeight);
    Renderer_ResetSamplers();      // anisotropy (D3D11 + Vulkan)
    if (VkGx_IsActive())
    {
        std::string err;
        if (!Vk_SetPresentVsync(g_config.vsync, err))
            LOG_WARN("vulkan: live vsync apply failed: {}", err);
    }
    Gamepad_ReloadBindings();
    AudioOut_ApplyVolumes(g_config.masterVolume, g_config.speakerVolume);
    AudioOut_SetDevice(g_config.audioDevice);
    // rumble, remote speaker and pause-on-focus-loss read g_config directly
}

void SettingsModel_Commit(bool inGame, bool needsRestart)
{
    Config_Save();
    if (!inGame) return;
    if (needsRestart) s_restartNeeded = true;
    else SettingsModel_ApplyLive();
}

bool SettingsModel_RestartNeeded() { return s_restartNeeded; }
void SettingsModel_ClearRestartNeeded() { s_restartNeeded = false; }
