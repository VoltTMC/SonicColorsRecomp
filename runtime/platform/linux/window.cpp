// The game window on Linux: an SDL3 window, created and serviced on the main thread
// (Platform_RunGame runs the game elsewhere). dxvk-native presents into it.
#include "../window.h"
#include "../platform.h"
#include "../keys.h"
#include "../sdl_gamepad.h"
#include "sdl.h"
#include "../../audio/audio_out.h"
#include "../../config.h"
#include "../../gx/gfx_diag.h"
#include "../../input/input_edges.h"
#include "../../log.h"
#include "../../ui/overlay.h"
#include "../../version.h"

#include <atomic>
#include <format>
#include <string>
#include <string_view>

static SDL_Window* s_window = nullptr;
static std::atomic<bool> s_resized{ false };
static std::atomic<bool> s_focused{ false };
static std::atomic<int> s_pixelW{ 0 }, s_pixelH{ 0 };
static std::atomic<int> s_mouseX{ -1 }, s_mouseY{ -1 };
static std::atomic<bool> s_mouseInside{ false };
// Display refresh (Hz, 0 = unknown). SDL3 display queries are main-thread only, and the
// guest thread asks every frame in unlocked mode, so the main thread keeps this current.
static std::atomic<float> s_refreshHz{ 0.0f };
static int s_windowW = 1, s_windowH = 1;   // in window coordinates (mouse), main thread
static int s_lastWindowedW = 0, s_lastWindowedH = 0;
static bool s_maximized = false;

// Map SDL scancodes (physical keys) to the Windows VK codes used by Gamepad_ParseKeys /
// Key_Down. Key_Down reads SDL_GetKeyboardState, which is indexed by scancode; latching
// edges by layout keycode instead made one key press two bindings on AZERTY and similar.
static int SdlKeyToVk(SDL_Scancode k)
{
    if (k >= SDL_SCANCODE_A && k <= SDL_SCANCODE_Z) return (int)('A' + (k - SDL_SCANCODE_A));
    if (k >= SDL_SCANCODE_1 && k <= SDL_SCANCODE_9) return (int)('1' + (k - SDL_SCANCODE_1));
    if (k >= SDL_SCANCODE_F1 && k <= SDL_SCANCODE_F12) return VK_F1 + (int)(k - SDL_SCANCODE_F1);
    if (k >= SDL_SCANCODE_KP_1 && k <= SDL_SCANCODE_KP_9) return VK_NUMPAD1 + (int)(k - SDL_SCANCODE_KP_1);
    switch (k)
    {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_KP_0: return VK_NUMPAD0;
    case SDL_SCANCODE_SPACE: return VK_SPACE;
    case SDL_SCANCODE_RETURN: return VK_RETURN;   // Key_Down has no keypad Enter either
    case SDL_SCANCODE_BACKSPACE: return VK_BACK;
    case SDL_SCANCODE_TAB: return VK_TAB;
    case SDL_SCANCODE_ESCAPE: return VK_ESCAPE;
    case SDL_SCANCODE_LSHIFT: return VK_LSHIFT;
    case SDL_SCANCODE_RSHIFT: return VK_RSHIFT;
    case SDL_SCANCODE_LCTRL: return VK_LCONTROL;
    case SDL_SCANCODE_RCTRL: return VK_RCONTROL;
    case SDL_SCANCODE_LALT: return VK_LMENU;
    case SDL_SCANCODE_RALT: return VK_RMENU;
    case SDL_SCANCODE_UP: return VK_UP;
    case SDL_SCANCODE_DOWN: return VK_DOWN;
    case SDL_SCANCODE_LEFT: return VK_LEFT;
    case SDL_SCANCODE_RIGHT: return VK_RIGHT;
    case SDL_SCANCODE_INSERT: return VK_INSERT;
    case SDL_SCANCODE_DELETE: return VK_DELETE;
    case SDL_SCANCODE_HOME: return VK_HOME;
    case SDL_SCANCODE_END: return VK_END;
    case SDL_SCANCODE_PAGEUP: return VK_PRIOR;
    case SDL_SCANCODE_PAGEDOWN: return VK_NEXT;
    default: return 0;
    }
}

static void UpdateRefreshHz()
{
    if (!s_window) return;
    SDL_DisplayID disp = SDL_GetDisplayForWindow(s_window);
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(disp);
    if (!mode || mode->refresh_rate <= 0.0f)
        mode = SDL_GetDesktopDisplayMode(disp);
    s_refreshHz.store((mode && mode->refresh_rate > 0.0f) ? (float)mode->refresh_rate : 0.0f,
                      std::memory_order_relaxed);
}

static void UpdateSize()
{
    UpdateRefreshHz();   // a resize also follows a move to another display or a mode change
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(s_window, &w, &h);
    s_pixelW = w;
    s_pixelH = h;
    SDL_GetWindowSize(s_window, &s_windowW, &s_windowH);
    const Uint32 flags = SDL_GetWindowFlags(s_window);
    s_maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
    if (!(flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED)) && !s_maximized &&
        s_windowW >= 320 && s_windowH >= 240)
    {
        s_lastWindowedW = s_windowW;
        s_lastWindowedH = s_windowH;
    }
}

static void ApplyPauseFromFocusOrMinimize()
{
    if (!g_config.pauseOnFocusLoss || !s_window) return;
    extern std::atomic<bool> g_pauseRequested;
    const Uint32 flags = SDL_GetWindowFlags(s_window);
    const bool minimized = (flags & SDL_WINDOW_MINIMIZED) != 0;
    const bool pause = minimized || !s_focused;
    g_pauseRequested = pause;
    if (pause)
    {
        void Gamepad_StopRumble();
        Gamepad_StopRumble();
    }
}

struct CreateParams { int width, height; bool fullscreen; bool ok = false; };

// Borderless desktop (NULL mode) vs exclusive display mode from config.
static void ApplyFullscreenMode()
{
    if (!s_window) return;
    if (!g_config.exclusiveFullscreen)
    {
        SDL_SetWindowFullscreenMode(s_window, nullptr);
        return;
    }
    SDL_DisplayID disp = SDL_GetDisplayForWindow(s_window);
    const SDL_DisplayMode* desk = SDL_GetDesktopDisplayMode(disp);
    if (!desk)
    {
        LOG_WARN("exclusive fullscreen: no desktop mode ({})", SDL_GetError());
        SDL_SetWindowFullscreenMode(s_window, nullptr);
        return;
    }
    SDL_DisplayMode closest{};
    const SDL_DisplayMode* mode = desk;
    if (SDL_GetClosestFullscreenDisplayMode(disp, desk->w, desk->h, desk->refresh_rate, true, &closest))
        mode = &closest;
    if (!SDL_SetWindowFullscreenMode(s_window, mode))
    {
        LOG_WARN("exclusive fullscreen mode failed ({}); using borderless", SDL_GetError());
        SDL_SetWindowFullscreenMode(s_window, nullptr);
    }
}

static void CreateOnMain(void* userdata)
{
    CreateParams* p = (CreateParams*)userdata;
    if (!SDL_WasInit(SDL_INIT_VIDEO) && !SDL_InitSubSystem(SDL_INIT_VIDEO))
    {
        LOG_ERROR("SDL video init failed ({})", SDL_GetError());
        return;
    }
    // Create windowed first, then apply mode + fullscreen — exclusive needs a window/display.
    const std::string title = std::format("Sonic Colors - Recompiled ({})", std::string_view{g_version});
    s_window = SDL_CreateWindow(title.c_str(), p->width, p->height,
                                SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!s_window)
    {
        LOG_ERROR("SDL_CreateWindow failed ({})", SDL_GetError());
        return;
    }
    ApplyFullscreenMode();
    if (p->fullscreen)
        SDL_SetWindowFullscreen(s_window, true);
    SDL_HideCursor();   // the game draws its own Wii Remote pointer
    // A7w/A7y: Wayland applies fullscreen asynchronously. Pump until the drawable
    // reaches the output size so the first Vulkan swapchain is not stuck at the
    // pre-fullscreen (often ~640×480 / windowed) size on a black fullscreen shell.
    UpdateSize();
    const int preFsW = s_pixelW, preFsH = s_pixelH;
    int targetW = preFsW, targetH = preFsH;
    if (p->fullscreen)
    {
        SDL_DisplayID disp = SDL_GetDisplayForWindow(s_window);
        if (const SDL_DisplayMode* desk = SDL_GetDesktopDisplayMode(disp))
        {
            targetW = desk->w;
            targetH = desk->h;
        }
    }
    for (int i = 0; i < 180; i++)
    {
        SDL_Event e;
        while (SDL_PollEvent(&e))
        {
            if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || e.type == SDL_EVENT_WINDOW_RESIZED)
                UpdateSize();
        }
        UpdateSize();
        if (p->fullscreen)
        {
            const Uint32 flags = SDL_GetWindowFlags(s_window);
            const bool fs = (flags & SDL_WINDOW_FULLSCREEN) != 0;
            // Prefer matching the desktop mode; also accept any growth off the pre-FS size.
            if (fs && s_pixelW >= 320 && s_pixelH >= 240 &&
                ((s_pixelW == targetW && s_pixelH == targetH) ||
                 ((s_pixelW != preFsW || s_pixelH != preFsH) && i >= 4)))
                break;
            if (fs && i >= 24 && s_pixelW >= 320 && s_pixelH >= 240)
                break;
        }
        else if (s_pixelW >= 320 && s_pixelH >= 240)
            break;
        SDL_Delay(8);
    }
    UpdateSize();
    if (p->fullscreen || s_pixelW != preFsW || s_pixelH != preFsH)
        s_resized = true; // first present re-syncs swapchain if Vk_Init raced the settle
    // A7y: keep the game surface fully opaque at the SDL/Wayland layer (alpha=0 pixels
    // must not punch through even if a compositor ignores VkCompositeAlphaOpaque).
    SDL_SetWindowOpacity(s_window, 1.0f);
    LOG_INFO("window: created id={} title='{}' logical={}x{} pixel={}x{} flags=0x{:x} fullscreen={} "
             "driver={}",
             (unsigned)SDL_GetWindowID(s_window), title, s_windowW, s_windowH, (int)s_pixelW, (int)s_pixelH,
             (unsigned)SDL_GetWindowFlags(s_window), p->fullscreen ? 1 : 0,
             SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?");
    s_lastWindowedW = p->width;
    s_lastWindowedH = p->height;
    s_focused = (SDL_GetWindowFlags(s_window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    p->ok = true;
}

bool Window_Create(int width, int height, bool fullscreen)
{
    CreateParams p{ width, height, fullscreen };
    if (!SDL_RunOnMainThread(CreateOnMain, &p, true))
    {
        LOG_ERROR("cannot create the window on the main thread ({})", SDL_GetError());
        return false;
    }
    return p.ok;
}

void* Window_Handle() { return s_window; }

void Window_ClientSize(int& width, int& height)
{
    width = s_pixelW;
    height = s_pixelH;
}

// A7x: dump every live SDL window in this process (title/size/flags/pos).
void Window_AuditLog(const char* tag)
{
    int n = 0;
    SDL_Window** wins = SDL_GetWindows(&n);
    LOG_INFO("window-audit[{}]: live_sdl_windows={} video_driver={}", tag ? tag : "?", n,
             SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?");
    for (int i = 0; i < n; i++)
    {
        int lw = 0, lh = 0, pw = 0, ph = 0, x = 0, y = 0;
        SDL_GetWindowSize(wins[i], &lw, &lh);
        SDL_GetWindowSizeInPixels(wins[i], &pw, &ph);
        SDL_GetWindowPosition(wins[i], &x, &y);
        const bool isGame = (wins[i] == s_window);
        LOG_INFO("window-audit[{}]: [{}] id={} title='{}' pos={},{} logical={}x{} pixel={}x{} flags=0x{:x}{}",
                 tag ? tag : "?", i, (unsigned)SDL_GetWindowID(wins[i]), SDL_GetWindowTitle(wins[i]), x, y, lw, lh, pw,
                 ph, (unsigned)SDL_GetWindowFlags(wins[i]), isGame ? " [game]" : "");
    }
}

bool Window_TakeResized() { return s_resized.exchange(false); }

static void SetFullscreenOnMain(void* on)
{
    if (!s_window) return;
    ApplyFullscreenMode();
    SDL_SetWindowFullscreen(s_window, on != nullptr);
    UpdateRefreshHz();   // an exclusive mode can change the rate
}

void Window_SetFullscreen(bool on) { SDL_RunOnMainThread(SetFullscreenOnMain, on ? (void*)1 : nullptr, false); }

static int s_requestW, s_requestH;
static void SetSizeOnMain(void*)
{
    if (s_window && !(SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN)) SDL_SetWindowSize(s_window, s_requestW, s_requestH);
}

void Window_SetSize(int w, int h)
{
    s_requestW = w;
    s_requestH = h;
    SDL_RunOnMainThread(SetSizeOnMain, nullptr, false);
}

// Window size saving. The main thread must not run Config_Save itself while the overlay
// exists: the settings UI edits g_config (strings included) on the render thread, and
// Config_Save copies all of it. The main thread snapshots the size and the render thread
// writes it (Window_ServicePersist); the main thread waits, since it exits right after.
struct PersistSnapshot { int w, h; bool maximized, fullscreen; };
static PersistSnapshot s_persistSnap{};
static std::atomic<int> s_persistState{ 0 };   // 0 idle, 1 requested, 2 saving, 3 done

static void PersistSizeNow(const PersistSnapshot& snap)
{
    bool dirty = false;
    if (snap.w >= 320 && snap.h >= 240 && (g_config.windowWidth != snap.w || g_config.windowHeight != snap.h))
    {
        g_config.windowWidth = snap.w;
        g_config.windowHeight = snap.h;
        dirty = true;
    }
    if (!snap.fullscreen && g_config.windowMaximized != snap.maximized)
    {
        g_config.windowMaximized = snap.maximized;
        dirty = true;
    }
    if (dirty) Config_Save();
}

void Window_PersistSize()
{
    const bool fullscreen = s_window && (SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN);
    s_persistSnap = { s_lastWindowedW, s_lastWindowedH, s_maximized, fullscreen };
    if (!Overlay_Ready())
    {
        PersistSizeNow(s_persistSnap);   // no settings UI, nobody else edits g_config
        return;
    }
    s_persistState = 1;
    // Wait for the render thread; if it does not pick the request up (stalled, or waiting
    // on this thread), give up rather than race the settings UI. Only the size is lost.
    for (int i = 0; i < 50 && s_persistState.load() == 1; i++) Platform_SleepMs(10);
    int expected = 1;
    if (s_persistState.compare_exchange_strong(expected, 0))
    {
        LOG_WARN("window size not saved (render thread did not respond)");
        return;
    }
    for (int i = 0; i < 300 && s_persistState.load() != 3; i++) Platform_SleepMs(10);
}

void Window_ServicePersist()
{
    int expected = 1;
    if (!s_persistState.compare_exchange_strong(expected, 2)) return;
    PersistSizeNow(s_persistSnap);
    s_persistState = 3;
}

static void SetMaximizedOnMain(void* on)
{
    if (!s_window || (SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN)) return;
    if (on)
        SDL_MaximizeWindow(s_window);
    else
        SDL_RestoreWindow(s_window);
}

void Window_SetMaximized(bool on) { SDL_RunOnMainThread(SetMaximizedOnMain, on ? (void*)1 : nullptr, false); }

bool Window_Focused() { return s_window && s_focused; }

bool Window_Cursor(int& x, int& y)
{
    if (!s_window) return false;
    x = s_mouseX;
    y = s_mouseY;
    return true;
}

float Window_DisplayRefreshHz() { return s_refreshHz.load(std::memory_order_relaxed); }

bool Window_CursorInClient(int x, int y, float& u, float& v)
{
    if (!s_mouseInside || x < 0 || y < 0 || x >= s_windowW || y >= s_windowH) return false;
    u = (float)x / s_windowW;
    v = (float)y / s_windowH;
    return true;
}

// ---------------------------------------------------------------- main thread
static void HandleEvent(const SDL_Event& e)
{
    Input_HandleEvent(e);   // controllers coming and going
    AudioOut_HandleEvent(&e);   // output device unplug / replug
    if (Overlay_HandleEvent(e)) return;   // the settings overlay has the input
    switch (e.type)
    {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        // Closing the window quits. Saves are written to the host NAND as the game issues
        // them, so there is nothing to flush (as on Windows).
        LOG_INFO("window closed, exiting");
        Window_PersistSize();
        { void Gamepad_StopRumble(); Gamepad_StopRumble(); }
        Platform_Terminate(0);
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
    case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
        UpdateRefreshHz();
        break;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        UpdateSize();
        s_resized = true;
        break;
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
        ApplyPauseFromFocusOrMinimize();
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        s_focused = e.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
        if (!s_focused) InputEdges_OnFocusChange(false);
        ApplyPauseFromFocusOrMinimize();
        break;
    case SDL_EVENT_MOUSE_MOTION:
        s_mouseX = (int)e.motion.x;
        s_mouseY = (int)e.motion.y;
        s_mouseInside = true;
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        s_mouseInside = false;
        break;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
        s_mouseInside = true;
        break;
    case SDL_EVENT_KEY_DOWN:
        if (e.key.repeat) break;
        if (int vk = SdlKeyToVk(e.key.scancode))
        {
            if (GfxDiag::OnKeyDown(vk)) break;   // SCR_GFX_DIAG_KEYS=1 only
            // Alt+Enter toggles fullscreen; it must not also press the Enter binding (Start)
            if (!(vk == VK_RETURN && (e.key.mod & SDL_KMOD_ALT))) InputEdges_KeyDown(vk);
        }
        {
            const int vkFs = Config_HotkeyVk(g_config.hotkeyFullscreen, 0x7A);   // VK_F11
            const int vkSet = Config_HotkeyVk(g_config.hotkeySettings, 0x70);    // VK_F1
            const int vkShot = Config_HotkeyVk(g_config.hotkeyScreenshot, 0x7B); // VK_F12
            const int vkTex = Config_HotkeyVk(g_config.hotkeyTextures, 0x71);    // VK_F2
            const SDL_Keycode kFs = (SDL_Keycode)(SDLK_F1 + (vkFs - 0x70));
            const SDL_Keycode kSet = (SDL_Keycode)(SDLK_F1 + (vkSet - 0x70));
            const SDL_Keycode kShot = (SDL_Keycode)(SDLK_F1 + (vkShot - 0x70));
            const SDL_Keycode kTex = (SDL_Keycode)(SDLK_F1 + (vkTex - 0x70));
            if (e.key.key == kFs || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT)))
            {
                bool on = !(SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN);
                ApplyFullscreenMode();
                SDL_SetWindowFullscreen(s_window, on);
                g_config.fullscreen = on;
            }
            else if (e.key.key == kSet)
                Overlay_Toggle();
            else if (e.key.key == kShot)
            {
                extern void Renderer_RequestScreenshot();
                Renderer_RequestScreenshot();
            }
            else if (e.key.key == kTex)
                g_config.texturePack = !g_config.texturePack;   // the renderer picks it up next frame
        }
        break;
    case SDL_EVENT_KEY_UP:
        if (int vk = SdlKeyToVk(e.key.scancode)) InputEdges_KeyUp(vk);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e.button.button == SDL_BUTTON_LEFT) InputEdges_KeyDown(VK_LBUTTON);
        else if (e.button.button == SDL_BUTTON_RIGHT) InputEdges_KeyDown(VK_RBUTTON);
        else if (e.button.button == SDL_BUTTON_MIDDLE) InputEdges_KeyDown(VK_MBUTTON);
        else if (e.button.button == SDL_BUTTON_X1) InputEdges_KeyDown(VK_XBUTTON1);
        else if (e.button.button == SDL_BUTTON_X2) InputEdges_KeyDown(VK_XBUTTON2);
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.button == SDL_BUTTON_LEFT) InputEdges_KeyUp(VK_LBUTTON);
        else if (e.button.button == SDL_BUTTON_RIGHT) InputEdges_KeyUp(VK_RBUTTON);
        else if (e.button.button == SDL_BUTTON_MIDDLE) InputEdges_KeyUp(VK_MBUTTON);
        else if (e.button.button == SDL_BUTTON_X1) InputEdges_KeyUp(VK_XBUTTON1);
        else if (e.button.button == SDL_BUTTON_X2) InputEdges_KeyUp(VK_XBUTTON2);
        break;
    }
}

void Window_RunEventLoop()
{
    Input_ProbeConnectedPads();
    bool cursorShown = false;
    Uint64 lastPadScan = 0;
    for (;;)
    {
        // The kernel can re-enumerate a DualShock without SDL posting GAMEPAD_ADDED.
        const Uint64 now = SDL_GetTicks();
        if (now - lastPadScan >= 500)
        {
            lastPadScan = now;
            SdlGamepad_Rescan();
        }
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 50))
        {
            HandleEvent(e);
            while (SDL_PollEvent(&e)) HandleEvent(e);
        }
        // the overlay needs the mouse cursor; the game draws its own pointer
        bool show = Overlay_IsOpen();
        if (s_window && show != cursorShown)
        {
            cursorShown = show;
            if (show) SDL_ShowCursor();
            else SDL_HideCursor();
        }
    }
}
