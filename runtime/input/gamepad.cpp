// Controllers (platform/input.h) with a keyboard fallback for player 1.
#include "gamepad.h"
#include "input_edges.h"
#include "input_latency.h"
#include "../config.h"
#include "../perf.h"
#include "../tas/tas.h"
#include "../ui/game_menu.h"
#include "../ui/overlay.h"
#include "../platform/input.h"
#include "../platform/platform.h"
#include "../platform/sdl_gamepad.h"
#include "../platform/window.h"
#include "../log.h"
#include "../audio/music_mod.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static float Stick(int16_t v, int16_t dead)
{
    float f = (float)v;
    float d = (float)dead;
    if (std::fabs(f) < d) return 0.0f;
    float s = f > 0 ? 1.0f : -1.0f;
    return s * std::fmin(1.0f, (std::fabs(f) - d) / (32767.0f - d));
}

// Rescale a 0..1 trigger after applying a dead zone (matches stick remapping).
static float Trigger(float v, float dead)
{
    dead = std::clamp(dead, 0.0f, 0.5f);
    if (v <= dead) return 0.0f;
    return std::fmin(1.0f, (v - dead) / (1.0f - dead));
}

static bool Key(int vk)
{
    // I1: include sticky OS key-down edges so short taps between guest polls register.
    return InputEdges_KeyEffectiveDown(vk);
}

// Players 2-4 exist only while their pad is plugged in. Querying an empty XInput slot
// is slow, so absent pads are re-checked at most once a second.
bool Gamepad_IsConnected(int index)
{
    if (Tas_Active()) return index < Tas_Players();   // scripted runs ignore real controllers
    if (index == 0) return true;   // keyboard fallback
    static uint64_t lastCheck[4];
    static bool connected[4];
    uint64_t now = Platform_TickMs();
    if (!connected[index] && lastCheck[index] && now - lastCheck[index] < 1000) return false;
    PadState st;
    connected[index] = Pad_Read(index, st);
    lastCheck[index] = now;
    return connected[index];
}

// Button bindings from config.ini: physical controller buttons -> the logical layout
// the rest of the input code uses (A jump, X slash, B Wii B, ...).
static uint32_t PhysicalBit(const std::string& name)
{
    static const struct { const char* n; uint32_t b; } names[] = {
        { "A", PAD_A }, { "B", PAD_B }, { "X", PAD_X }, { "Y", PAD_Y }, { "LB", PAD_LB }, { "RB", PAD_RB },
        { "START", PAD_START }, { "BACK", PAD_BACK }, { "LS", PAD_LTHUMB }, { "RS", PAD_RTHUMB },
        { "UP", PAD_DPAD_UP }, { "DOWN", PAD_DPAD_DOWN }, { "LEFT", PAD_DPAD_LEFT }, { "RIGHT", PAD_DPAD_RIGHT },
        { "LT", 1u << 16 }, { "RT", 1u << 17 },
    };
    std::string u;
    for (char c : name) u += (char)toupper((unsigned char)c);
    for (auto& n : names)
        if (u == n.n) return n.b;
    return 0;
}

static std::atomic<bool> s_bindingsChanged{ true };
static std::atomic<bool> s_keysChanged{ true };
void Gamepad_ReloadBindings() { s_bindingsChanged = true; s_keysChanged = true; }

// Keyboard and mouse names used in config.ini [Keyboard]. F1 (settings), F11 (fullscreen),
// F12 (screenshot) and Escape (closes the settings) are reserved.
static const struct { const char* name; int vk; } kKeys[] = {
    { "SPACE", VK_SPACE }, { "ENTER", VK_RETURN }, { "BACKSPACE", VK_BACK }, { "TAB", VK_TAB },
    { "LSHIFT", VK_LSHIFT }, { "RSHIFT", VK_RSHIFT }, { "LCTRL", VK_LCONTROL }, { "RCTRL", VK_RCONTROL },
    { "LALT", VK_LMENU }, { "RALT", VK_RMENU }, { "UP", VK_UP }, { "DOWN", VK_DOWN }, { "LEFT", VK_LEFT },
    { "RIGHT", VK_RIGHT }, { "INSERT", VK_INSERT }, { "DELETE", VK_DELETE }, { "HOME_KEY", VK_HOME }, { "END", VK_END },
    { "PAGEUP", VK_PRIOR }, { "PAGEDOWN", VK_NEXT }, { "MOUSE1", VK_LBUTTON }, { "MOUSE2", VK_RBUTTON },
    { "MOUSE3", VK_MBUTTON }, { "MOUSE4", VK_XBUTTON1 }, { "MOUSE5", VK_XBUTTON2 },
    { "F2", VK_F2 }, { "F3", VK_F3 }, { "F4", VK_F4 }, { "F5", VK_F5 }, { "F6", VK_F6 }, { "F7", VK_F7 },
    { "F8", VK_F8 }, { "F9", VK_F9 }, { "F10", VK_F10 },
    // F1 settings, F11 fullscreen, F12 screenshot — not bindable
    { "NUMPAD0", VK_NUMPAD0 }, { "NUMPAD1", VK_NUMPAD1 }, { "NUMPAD2", VK_NUMPAD2 }, { "NUMPAD3", VK_NUMPAD3 },
    { "NUMPAD4", VK_NUMPAD4 }, { "NUMPAD5", VK_NUMPAD5 }, { "NUMPAD6", VK_NUMPAD6 }, { "NUMPAD7", VK_NUMPAD7 },
    { "NUMPAD8", VK_NUMPAD8 }, { "NUMPAD9", VK_NUMPAD9 },
};

int Gamepad_KeyCode(const std::string& name)
{
    std::string u;
    for (char c : name)
        if (c != ' ') u += (char)toupper((unsigned char)c);
    if (u.size() == 1 && isalnum((unsigned char)u[0])) return u[0];   // A-Z, 0-9 (same as their VK codes)
    for (auto& k : kKeys)
        if (u == k.name) return k.vk;
    return 0;
}

std::string Gamepad_KeyName(int vk)
{
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, (char)vk);
    for (auto& k : kKeys)
        if (k.vk == vk) return k.name;
    return "NONE";
}

std::vector<int> Gamepad_ParseKeys(const std::string& list)
{
    std::vector<int> out;
    size_t a = 0;
    while (a <= list.size())
    {
        size_t b = list.find(',', a);
        if (b == std::string::npos) b = list.size();
        if (int vk = Gamepad_KeyCode(list.substr(a, b - a))) out.push_back(vk);
        a = b + 1;
    }
    return out;
}

// First bindable key or mouse button held right now (settings: "press a key"), or 0.
int Gamepad_HeldKey()
{
    for (int c = 'A'; c <= 'Z'; c++) if (Key(c)) return c;
    for (int c = '0'; c <= '9'; c++) if (Key(c)) return c;
    for (auto& k : kKeys) if (Key(k.vk)) return k.vk;
    return 0;
}

static void ApplyBindings(GamepadState& out, uint32_t phys, float lt, float rt)
{
    static uint32_t mask[12];
    if (s_bindingsChanged.exchange(false))
        for (int i = 0; i < 12; i++) mask[i] = PhysicalBit(g_config.bind[i]);
    static const uint16_t logical[10] = { PAD_A, PAD_X, PAD_B, PAD_Y, PAD_RB, PAD_LB, PAD_START, PAD_BACK, PAD_LTHUMB, PAD_RTHUMB };
    uint16_t b = (uint16_t)(phys & (PAD_DPAD_UP | PAD_DPAD_DOWN | PAD_DPAD_LEFT | PAD_DPAD_RIGHT));
    for (int i = 0; i < 10; i++)
        if (phys & mask[i]) b |= logical[i];
    out.buttons |= b;
    // analog triggers keep their value when bound to themselves
    out.rt = mask[10] == (1u << 17) ? rt : ((phys & mask[10]) ? 1.0f : 0.0f);
    out.lt = mask[11] == (1u << 16) ? lt : ((phys & mask[11]) ? 1.0f : 0.0f);
}

bool g_autoPress = false;   // test aid: tap A every few seconds

// Rumble goes to the real controller, so it is only allowed when a person is playing:
// not during scripted/automated input, and only while the game window has focus.
bool Gamepad_RumbleAllowed();

// Test aid: timed input script. Each line: <start seconds> <duration> <BUTTONS|LX=v|LY=v ...>
// e.g. "12.0 0.2 A+B" or "30 2.0 LY=1.0"
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
struct ScriptEvent { double t0, t1; uint16_t buttons; float lx, ly, rx, ry, rt; bool hasStick; float px = -1, py = -1; };
static std::vector<ScriptEvent> s_script;
static uint64_t s_scriptStart = 0;
static int s_scriptByXfb = -1;

static bool ScriptByXfb()
{
    if (s_scriptByXfb < 0)
    {
        const char* e = std::getenv("SCR_A5Q_SCRIPT_BY_XFB");
        const char* e2 = std::getenv("SCR_INPUT_SCRIPT_BY_XFB");
        s_scriptByXfb = ((e && e[0] && e[0] != '0') || (e2 && e2[0] && e2[0] != '0')) ? 1 : 0;
        if (s_scriptByXfb)
            LOG_INFO("A5q: input script paced by XFB (g_framesPresented/60) for D3D/VK scene parity");
    }
    return s_scriptByXfb != 0;
}

static double ScriptElapsedSec()
{
    if (s_script.empty()) return 0.0;
    if (ScriptByXfb())
    {
        // Prefer g_framesPresented (shot sidecar counter). Perf_XfbFrameIndex can lag
        // behind presented XFBs on some paths, freezing menu navigation mid-load.
        extern uint32_t g_framesPresented;
        const uint64_t xfb = g_framesPresented ? (uint64_t)g_framesPresented : Perf_XfbFrameIndex();
        // If unique XFB stalls during outdoor gameplay (pause/UI), pure XFB pacing freezes
        // the script forever. Advance by wall-clock only while stalled so later inputs can
        // dismiss UI. Do NOT unstick during title/menus — brief load hitches would burn
        // world-map inputs and desync planet selection (stg510 vs stg110).
        static uint64_t s_lastXfb = 0;
        static uint64_t s_lastXfbWallMs = 0;
        static double s_stallCreditSec = 0.0;
        static int s_stallLog = 0;
        const uint64_t nowMs = Platform_TickMs();
        if (xfb != s_lastXfb)
        {
            s_lastXfb = xfb;
            s_lastXfbWallMs = nowMs;
        }
        else if (s_lastXfbWallMs != 0)
        {
            const char* st = MusicMod_CurrentStage();
            const bool outdoor = st && st[0] && std::strncmp(st, "stg", 3) == 0;
            const uint64_t stalledMs = nowMs - s_lastXfbWallMs;
            if (outdoor && stalledMs > 5000)
            {
                const double add = (double)(stalledMs - 5000) / 1000.0 - s_stallCreditSec;
                if (add > 0.0)
                {
                    s_stallCreditSec += add;
                    if (!s_stallLog)
                    {
                        s_stallLog = 1;
                        LOG_WARN("A5q: outdoor XFB pace stall >5s at xfb={} stage={} — wall script credit",
                                 (unsigned long long)xfb, st);
                    }
                }
            }
        }
        else
        {
            s_lastXfbWallMs = nowMs;
        }
        return (double)xfb / 60.0 + s_stallCreditSec;
    }
    return (Platform_TickMs() - s_scriptStart) / 1000.0;
}

double Gamepad_ScriptElapsedSec() { return ScriptElapsedSec(); }
bool Gamepad_ScriptUsesXfbPace() { return !s_script.empty() && ScriptByXfb(); }

void Gamepad_LoadScript(const char* path)
{
    s_script.clear();
    s_scriptByXfb = -1;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();   // CRLF files outside Windows
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        ScriptEvent e{};
        double dur;
        std::string what;
        ss >> e.t0 >> dur;
        e.t1 = e.t0 + dur;
        while (ss >> what)
        {
            std::istringstream parts(what);
            std::string tok;
            while (std::getline(parts, tok, '+'))
            {
                auto eq = tok.find('=');
                if (eq != std::string::npos)
                {
                    float v = std::stof(tok.substr(eq + 1));
                    std::string k = tok.substr(0, eq);
                    if (k == "PX") { e.px = v; continue; }
                    if (k == "PY") { e.py = v; continue; }
                    e.hasStick = true;
                    if (k == "LX") e.lx = v; else if (k == "LY") e.ly = v; else if (k == "RX") e.rx = v; else if (k == "RY") e.ry = v; else if (k == "RT") e.rt = v;
                    continue;
                }
                static const struct { const char* n; uint16_t b; } names[] = {
                    { "A", PAD_A }, { "B", PAD_B }, { "X", PAD_X }, { "Y", PAD_Y }, { "LB", PAD_LB }, { "RB", PAD_RB },
                    { "START", PAD_START }, { "BACK", PAD_BACK }, { "UP", PAD_DPAD_UP }, { "DOWN", PAD_DPAD_DOWN },
                    { "LEFT", PAD_DPAD_LEFT }, { "RIGHT", PAD_DPAD_RIGHT }, { "HOME", PAD_HOME },
                };
                for (auto& n : names) if (tok == n.n) e.buttons |= n.b;
            }
        }
        s_script.push_back(e);
    }
    s_scriptStart = Platform_TickMs();
}

void Gamepad_Poll(int index, GamepadState& out)
{
    out = GamepadState();
    if (index == 0)
        Input_PollHotplug();   // Win32 XInput connect/disconnect toasts; Linux no-op
    if (Tas_Poll(index, out))
        return;
    if (!s_script.empty() && index == 0)
    {
        // A5q: optional XFB pacing so slow Vulkan menus do not burn world-map
        // navigation inputs before the guest reaches the same scene as D3D11.
        const double t = ScriptElapsedSec();
        for (auto& e : s_script)
            if (t >= e.t0 && t < e.t1)
            {
                out.buttons |= e.buttons;
                if (e.hasStick) { out.lx = e.lx; out.ly = e.ly; out.rx = e.rx; out.ry = e.ry; out.rt = e.rt; }
                if (e.px >= 0) out.px = e.px;
                if (e.py >= 0) out.py = e.py;
            }
        out.connected = true;
        // Script is authoritative; skip real devices so a script run is reproducible
        return;
    }
    if (g_autoPress && index == 0)
    {
        uint64_t t = Platform_TickMs() % 3000;
        if (t < 150) out.buttons |= PAD_A;
        out.connected = true;
    }
    PadState st;
    if ((index == 0 || Gamepad_IsConnected(index)) && Pad_Read(index, st))
    {
        InputLatency_OnPublish(index, SdlGamepad_LastAcquireSeq(index));
        InputLatency_Tick();
        out.connected = true;
        float lt = st.lt / 255.0f, rt = st.rt / 255.0f;
        // Latch rising edges before publish so short taps between guest frames survive.
        InputEdges_NotePadButtons(index, st.buttons);
        const uint64_t gframe = Perf_GuestFrameIndex();
        uint32_t phys = InputEdges_PublishPad(index, st.buttons & ~PAD_HOME, gframe);
        if (index == 0)
        {
            // View (Back) toggles the settings overlay when released, unless Start was
            // pressed with it (View + Start is the Wii HOME button)
            static bool viewHeld = false, viewCombo = false;
            if (phys & PAD_BACK)
            {
                viewHeld = true;
                if (phys & PAD_START) viewCombo = true;
            }
            else if (viewHeld)
            {
                // in the pause menu, View opens the settings page there (game_menu.h) instead
                if (!viewCombo && (Overlay_IsOpen() || !GameMenu_RequestPausePage())) Overlay_Toggle();
                viewHeld = viewCombo = false;
            }
            if (Overlay_IsOpen())
            {
                // the overlay has the controller; the game keeps running with no input
                out = GamepadState();
                out.connected = true;
                return;
            }
        }
        lt = Trigger(lt, g_config.triggerDeadzone);
        rt = Trigger(rt, g_config.triggerDeadzone);
        if (lt > 0.6f) phys |= 1u << 16;
        if (rt > 0.6f) phys |= 1u << 17;
        // Back+Start together act as the Wii Remote HOME button
        if ((phys & (PAD_BACK | PAD_START)) == (PAD_BACK | PAD_START))
        {
            phys &= ~(PAD_BACK | PAD_START);
            out.buttons |= PAD_HOME;
        }
        ApplyBindings(out, phys, lt, rt);
        const int16_t lDead = (int16_t)std::lround(
            std::clamp(g_config.stickDeadzone, 0.0f, 0.5f) * 32767.0f);
        const int16_t rDead = (int16_t)std::lround(
            std::clamp(g_config.stickDeadzoneRight, 0.0f, 0.5f) * 32767.0f);
        out.lx = Stick(st.lx, lDead);
        out.ly = Stick(st.ly, lDead);
        out.rx = Stick(st.rx, rDead);
        out.ry = Stick(st.ry, rDead);
    }
    if (index != 0)
        return;
    // "Wii HOME Menu" button in the overlay: hold HOME for a moment
    static uint64_t homeUntil = 0;
    if (Overlay_TakeHomePress()) homeUntil = Platform_TickMs() + 250;
    if (homeUntil && Platform_TickMs() < homeUntil)
    {
        out.buttons |= PAD_HOME;
        out.connected = true;
    }
    if (Overlay_IsOpen())
    {
        out = GamepadState();
        out.connected = true;
        return;
    }
    // keyboard and mouse (only when our window has focus), bindings from [Keyboard]
    if (!Window_Focused())
        return;
    static std::vector<int> keys[21];
    if (s_keysChanged.exchange(false))
        for (int i = 0; i < 21; i++) keys[i] = Gamepad_ParseKeys(g_config.keys[i]);
    auto down = [&](int i) {
        for (int vk : keys[i])
            if (Key(vk)) return true;
        return false;
    };
    // the 12 Wii actions in Config::bind order, then HOME and the D-pad
    static const uint16_t logical[17] = { PAD_A, PAD_X, PAD_B, PAD_Y, PAD_RB, PAD_LB, PAD_START, PAD_BACK, PAD_LTHUMB,
                                          PAD_RTHUMB, 0, 0, PAD_HOME, PAD_DPAD_UP, PAD_DPAD_DOWN, PAD_DPAD_LEFT, PAD_DPAD_RIGHT };
    bool any = false;
    for (int i = 0; i < 17; i++)
        if (logical[i] && down(i)) { out.buttons |= logical[i]; any = true; }
    if (down(10)) { out.rt = 1.0f; any = true; }   // thrust Remote forward
    if (down(11)) { out.lt = 1.0f; any = true; }   // pull Remote back
    float kx = (down(20) ? 1.0f : 0.0f) - (down(19) ? 1.0f : 0.0f);
    float ky = (down(17) ? 1.0f : 0.0f) - (down(18) ? 1.0f : 0.0f);
    if (kx || ky)
    {
        out.lx = kx;
        out.ly = ky;
        any = true;
    }
    if (any) out.connected = true;
    InputEdges_PublishKeys(Perf_GuestFrameIndex());
}

bool Gamepad_RumbleAllowed()
{
    if (!s_script.empty() || g_autoPress || Tas_Active()) return false;
    return Window_Handle() && Window_Focused();
}

// Stops all controller motors (called on focus loss and before exiting).
void Gamepad_StopRumble()
{
    for (int i = 0; i < 4; i++) Pad_SetRumble(i, 0, 0);
}
