// The game window on Windows: its own thread runs the message loop.
#include "../window.h"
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
#include <thread>
#include <windows.h>

bool Overlay_WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);   // platform/win32/ui.cpp

static HWND s_hwnd = nullptr;
static std::atomic<bool> s_resized{ false };
static bool s_fullscreen = false;   // window thread only
static int s_lastWindowedW = 0, s_lastWindowedH = 0;
static bool s_maximized = false;
// Display refresh (Hz, 0 = unknown), re-read only after the window moves, resizes or the
// display mode changes: the unlocked frame rate asks every frame, and EnumDisplaySettings
// is too slow for that.
static std::atomic<float> s_refreshHz{ 0.0f };
static std::atomic<bool> s_refreshStale{ true };
static HMONITOR s_refreshMon = nullptr;   // window thread only: monitor s_refreshHz is for

// WM_MOVE / WM_SIZE arrive for every step of a drag. Re-reading the rate on each of them
// ran EnumDisplaySettings on the guest thread every frame while the window moved; only a
// move onto another monitor can change it. MonitorFromWindow is cheap.
static void NoteMonitor(HWND hwnd)
{
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (mon == s_refreshMon) return;
    s_refreshMon = mon;
    s_refreshStale = true;
}
constexpr UINT WM_APP_FULLSCREEN = WM_APP + 1;   // wParam: 1 fullscreen, 0 windowed
constexpr UINT WM_APP_WINDOWSIZE = WM_APP + 2;   // wParam: width, lParam: height

static void RememberWindowedSize(HWND hwnd)
{
    if (s_fullscreen || IsIconic(hwnd)) return;
    s_maximized = IsZoomed(hwnd) != FALSE;
    if (s_maximized) return;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w >= 320 && h >= 240)
    {
        s_lastWindowedW = w;
        s_lastWindowedH = h;
    }
}

static void ApplyPauseFromFocusOrMinimize(bool appActive)
{
    // Always clear sticky/held host edges on focus loss so keys/pads cannot stick.
    if (!appActive || (s_hwnd && IsIconic(s_hwnd)))
        InputEdges_OnFocusChange(false);
    if (!g_config.pauseOnFocusLoss || !s_hwnd) return;
    extern std::atomic<bool> g_pauseRequested;
    const bool pause = !appActive || IsIconic(s_hwnd);
    g_pauseRequested = pause;
    if (pause)
    {
        void Gamepad_StopRumble();
        Gamepad_StopRumble();
    }
}

// borderless fullscreen on the window's monitor, or back to the saved window rect
static void SetFullscreen(HWND hwnd, bool on)
{
    static RECT saved;
    if (on == s_fullscreen) return;
    if (!on)
        RememberWindowedSize(hwnd);
    s_fullscreen = on;
    if (on)
    {
        GetWindowRect(hwnd, &saved);
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(mon, &mi);
        SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
    }
    else
    {
        SetWindowLongW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPos(hwnd, nullptr, saved.left, saved.top, saved.right - saved.left, saved.bottom - saved.top, SWP_FRAMECHANGED);
        RememberWindowedSize(hwnd);
    }
}

// Key messages report Shift/Ctrl/Alt as VK_SHIFT/VK_CONTROL/VK_MENU, but the bindable keys
// are the left/right codes (LSHIFT, RCTRL, ...). Translate so their edges latch too.
static int SidedVk(WPARAM wp, LPARAM lp)
{
    const UINT scan = (UINT)((lp >> 16) & 0xFF);
    const bool extended = (lp & (1 << 24)) != 0;
    switch (wp)
    {
    case VK_SHIFT: return (int)MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX);   // left/right by scan code
    case VK_CONTROL: return extended ? VK_RCONTROL : VK_LCONTROL;
    case VK_MENU: return extended ? VK_RMENU : VK_LMENU;
    default: return (int)wp;
    }
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (Overlay_WndProc(hwnd, msg, wp, lp)) return 0;   // the settings overlay has the input
    switch (msg)
    {
    case WM_CLOSE:
        // Closing the window quits. Saves are written to the host NAND as the game
        // issues them, so there is nothing to flush; terminate directly rather than
        // running DLL teardown while guest/GX/audio threads are mid-operation.
        LOG_INFO("window closed, exiting");
        RememberWindowedSize(hwnd);
        Window_PersistSize();
        { void Gamepad_StopRumble(); Gamepad_StopRumble(); }
        TerminateProcess(GetCurrentProcess(), 0);
        return 0;
    case WM_MOVE:
        NoteMonitor(hwnd);
        break;
    case WM_DISPLAYCHANGE:   // mode change: same monitor, maybe another rate
        s_refreshStale = true;
        break;
    case WM_SIZE:
        NoteMonitor(hwnd);   // maximizing / fullscreen can land on another monitor
        s_resized = true;
        if (wp == SIZE_MINIMIZED || wp == SIZE_RESTORED || wp == SIZE_MAXIMIZED)
        {
            if (wp != SIZE_MINIMIZED)
                RememberWindowedSize(hwnd);
            ApplyPauseFromFocusOrMinimize(GetForegroundWindow() == hwnd);
        }
        else
            RememberWindowedSize(hwnd);
        return 0;
    case WM_ACTIVATEAPP:
        ApplyPauseFromFocusOrMinimize(wp != FALSE);
        break;
    case WM_SETCURSOR:
        // the game draws its own Wii Remote pointer; the overlay needs the mouse cursor
        if (LOWORD(lp) == HTCLIENT)
        {
            SetCursor(Overlay_IsOpen() ? LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)) : nullptr);
            return TRUE;
        }
        break;
    case WM_APP_FULLSCREEN:
        SetFullscreen(hwnd, wp != 0);
        return 0;
    case WM_APP_WINDOWSIZE:
        if (!s_fullscreen)
        {
            RECT r{ 0, 0, (LONG)wp, (LONG)lp };
            AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
            SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
        }
        return 0;
    case WM_SYSKEYDOWN:
        // Alt+Enter toggles fullscreen. Handled here, without latching Enter, so it does not
        // also press the game's Enter binding (Start).
        if (wp == VK_RETURN)
        {
            if (!(lp & (1u << 30)))
            {
                SetFullscreen(hwnd, !s_fullscreen);
                g_config.fullscreen = s_fullscreen;
            }
            return 0;
        }
        // with the overlay open these only pass through for Alt+F4 (platform/win32/ui.cpp)
        if (!(lp & (1u << 30)) && !Overlay_IsOpen()) InputEdges_KeyDown(SidedVk(wp, lp));
        break;
    case WM_KEYDOWN:
        // Bit 30 set ⇒ was already down (auto-repeat). Only latch true edges.
        if (!(lp & (1u << 30)))
        {
            if (GfxDiag::OnKeyDown((int)wp)) return 0;   // SCR_GFX_DIAG_KEYS=1 only
            InputEdges_KeyDown(SidedVk(wp, lp));
        }
        {
            const int vkFs = Config_HotkeyVk(g_config.hotkeyFullscreen, VK_F11);
            const int vkSet = Config_HotkeyVk(g_config.hotkeySettings, VK_F1);
            const int vkShot = Config_HotkeyVk(g_config.hotkeyScreenshot, VK_F12);
            const int vkTex = Config_HotkeyVk(g_config.hotkeyTextures, VK_F2);
            if ((int)wp == vkFs)
            {
                SetFullscreen(hwnd, !s_fullscreen);
                g_config.fullscreen = s_fullscreen;
            }
            else if ((int)wp == vkSet)
                Overlay_Toggle();
            else if ((int)wp == vkShot)
            {
                extern void Renderer_RequestScreenshot();
                Renderer_RequestScreenshot();
            }
            else if ((int)wp == vkTex && !(lp & (1u << 30)))
                g_config.texturePack = !g_config.texturePack;   // the renderer picks it up next frame
        }
        break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        InputEdges_KeyUp(SidedVk(wp, lp));
        break;
    case WM_SYSCOMMAND:
        // Releasing Alt or F10 alone enters the window-menu mode, which then eats keys
        // (Space, Enter, arrows) the player has bound. Both are bindable, so ignore that
        // keyboard menu activation; Alt+Space (lp = ' ') still opens the window menu.
        if ((wp & 0xFFF0) == SC_KEYMENU && lp == 0) return 0;
        break;
    case WM_LBUTTONDOWN: InputEdges_KeyDown(VK_LBUTTON); break;
    case WM_LBUTTONUP:   InputEdges_KeyUp(VK_LBUTTON); break;
    case WM_RBUTTONDOWN: InputEdges_KeyDown(VK_RBUTTON); break;
    case WM_RBUTTONUP:   InputEdges_KeyUp(VK_RBUTTON); break;
    case WM_MBUTTONDOWN: InputEdges_KeyDown(VK_MBUTTON); break;
    case WM_MBUTTONUP:   InputEdges_KeyUp(VK_MBUTTON); break;
    case WM_XBUTTONDOWN:
        InputEdges_KeyDown(GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2);
        break;
    case WM_XBUTTONUP:
        InputEdges_KeyUp(GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2);
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

struct WindowParams { int width, height; bool fullscreen; std::atomic<int> ready{ 0 }; };

static void WindowThread(WindowParams* p)
{
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"SonicColorsRecomp";
    RegisterClassW(&wc);
    RECT r{ 0, 0, p->width, p->height };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    // Window class keeps the legacy name for ABI; the title is user-visible branding + build.
    const std::string titleUtf8 = std::format("Sonic Colors - Recompiled ({})", std::string_view{g_version});
    std::wstring title(MultiByteToWideChar(CP_UTF8, 0, titleUtf8.data(), (int)titleUtf8.size(), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, titleUtf8.data(), (int)titleUtf8.size(), title.data(), (int)title.size());
    s_hwnd = CreateWindowW(L"SonicColorsRecomp", title.c_str(), WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (s_hwnd)
    {
        s_lastWindowedW = p->width;
        s_lastWindowedH = p->height;
        RememberWindowedSize(s_hwnd);
        if (p->fullscreen) SetFullscreen(s_hwnd, true);
    }
    p->ready = s_hwnd ? 1 : -1;
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

bool Window_Create(int width, int height, bool fullscreen)
{
    static WindowParams p;
    p.width = width;
    p.height = height;
    p.fullscreen = fullscreen;
    std::thread(WindowThread, &p).detach();
    while (p.ready == 0) Sleep(1);
    if (p.ready < 0)
    {
        LOG_ERROR("CreateWindow failed ({})", GetLastError());
        return false;
    }
    return true;
}

void* Window_Handle() { return s_hwnd; }

void Window_ClientSize(int& width, int& height)
{
    RECT rc;
    GetClientRect(s_hwnd, &rc);
    width = rc.right - rc.left;
    height = rc.bottom - rc.top;
}

void Window_AuditLog(const char* tag)
{
    RECT rc{};
    if (s_hwnd) GetClientRect(s_hwnd, &rc);
    LOG_INFO("window-audit[{}]: hwnd={} client={}x{}", tag ? tag : "?", (void*)s_hwnd, rc.right - rc.left,
             rc.bottom - rc.top);
}

bool Window_TakeResized() { return s_resized.exchange(false); }

void Window_SetFullscreen(bool on) { if (s_hwnd) PostMessageW(s_hwnd, WM_APP_FULLSCREEN, on ? 1 : 0, 0); }
void Window_SetSize(int w, int h) { if (s_hwnd) PostMessageW(s_hwnd, WM_APP_WINDOWSIZE, (WPARAM)w, (LPARAM)h); }

// Window size saving. The window thread must not run Config_Save itself while the overlay
// exists: the settings UI edits g_config (strings included) on the render thread, and
// Config_Save copies all of it. The window thread snapshots the size and the render thread
// writes it (Window_ServicePersist); the window thread waits, since it exits right after.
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
    s_persistSnap = { s_lastWindowedW, s_lastWindowedH, s_maximized, s_fullscreen };
    if (!Overlay_Ready())
    {
        PersistSizeNow(s_persistSnap);   // no settings UI, nobody else edits g_config
        return;
    }
    s_persistState = 1;
    // Wait for the render thread; if it does not pick the request up (stalled, or blocked
    // on this thread), give up rather than race the settings UI. Only the size is lost.
    for (int i = 0; i < 50 && s_persistState.load() == 1; i++) Sleep(10);
    int expected = 1;
    if (s_persistState.compare_exchange_strong(expected, 0))
    {
        LOG_WARN("window size not saved (render thread did not respond)");
        return;
    }
    for (int i = 0; i < 300 && s_persistState.load() != 3; i++) Sleep(10);
}

void Window_ServicePersist()
{
    int expected = 1;
    if (!s_persistState.compare_exchange_strong(expected, 2)) return;
    PersistSizeNow(s_persistSnap);
    s_persistState = 3;
}

void Window_SetMaximized(bool on)
{
    if (!s_hwnd || s_fullscreen) return;
    ShowWindow(s_hwnd, on ? SW_MAXIMIZE : SW_RESTORE);
}

bool Window_Focused() { return GetForegroundWindow() == s_hwnd; }

bool Window_Cursor(int& x, int& y)
{
    POINT pt;
    if (!GetCursorPos(&pt)) return false;
    x = pt.x;
    y = pt.y;
    return true;
}

float Window_DisplayRefreshHz()
{
    if (!s_hwnd) return 0.0f;
    if (!s_refreshStale.exchange(false, std::memory_order_relaxed))
        return s_refreshHz.load(std::memory_order_relaxed);
    float hz = 0.0f;
    HMONITOR mon = MonitorFromWindow(s_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(mon, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) &&
        dm.dmDisplayFrequency > 1)   // 0 and 1 mean "hardware default"
        hz = (float)dm.dmDisplayFrequency;
    s_refreshHz.store(hz, std::memory_order_relaxed);
    return hz;
}

bool Window_CursorInClient(int x, int y, float& u, float& v)
{
    POINT pt{ x, y };
    RECT rc;
    if (ScreenToClient(s_hwnd, &pt) && GetClientRect(s_hwnd, &rc) && rc.right > 0 && rc.bottom > 0 && pt.x >= 0 && pt.y >= 0 &&
        pt.x < rc.right && pt.y < rc.bottom)
    {
        u = (float)pt.x / rc.right;
        v = (float)pt.y / rc.bottom;
        return true;
    }
    return false;
}
