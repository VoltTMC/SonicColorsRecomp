// Launcher window, overlay input and installer dialogs on Windows (Win32, COM dialogs and
// ImGui's Win32 backend).
#include "../ui.h"
#include "../../config.h"
#include "../../env.h"
#include "../../install/install.h"
#include "../../ui/overlay.h"

#include <algorithm>
#include <cstdio>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_win32.h>

#include <SDL3/SDL.h>

#include <mutex>
#include <vector>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static std::wstring Widen(const std::string& s)
{
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
    return w;
}

// ---------------------------------------------------------------- ImGui platform backend
void UiBackend_Init(void* window) { ImGui_ImplWin32_Init((HWND)window); }
void UiBackend_NewFrame() { ImGui_ImplWin32_NewFrame(); }
void UiBackend_Shutdown() { ImGui_ImplWin32_Shutdown(); }

// The overlay's input: window messages, replayed on the render thread
namespace
{
std::mutex s_msgMutex;
std::vector<MSG> s_msgs;

bool IsInput(UINT msg)
{
    return (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) ||
           msg == WM_INPUTLANGCHANGE || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_MOUSELEAVE;
}
}   // namespace

// Window thread (platform/win32/window.cpp): forwards input to the overlay. True if the
// message was consumed.
bool Overlay_WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (!Overlay_Ready() || !IsInput(msg)) return false;
    if (msg == WM_KEYDOWN)
    {
        const int vkSet = Config_HotkeyVk(g_config.hotkeySettings, VK_F1);
        if ((int)wp == vkSet || (wp == VK_ESCAPE && Overlay_IsOpen()))
        {
            Overlay_Toggle();
            return true;
        }
    }
    if (!Overlay_IsOpen()) return false;
    std::lock_guard lk(s_msgMutex);
    MSG m{};
    m.hwnd = hwnd;
    m.message = msg;
    m.wParam = wp;
    m.lParam = lp;
    s_msgs.push_back(m);
    return msg != WM_SETFOCUS && msg != WM_KILLFOCUS;   // the game sees no keys or clicks while open
}

void UiBackend_ReplayInput()
{
    std::vector<MSG> msgs;
    {
        std::lock_guard lk(s_msgMutex);
        msgs.swap(s_msgs);
    }
    for (auto& m : msgs) ImGui_ImplWin32_WndProcHandler(m.hwnd, m.message, m.wParam, m.lParam);
}

// ---------------------------------------------------------------- launcher window (SDL3; A7v SDL_Renderer ImGui)
namespace
{
SDL_Window* s_launcher = nullptr;
HRESULT s_co = E_FAIL;
bool s_quit = false;

HWND LauncherHwnd()
{
    if (!s_launcher) return nullptr;
    return (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(s_launcher),
                                        SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
}
} // namespace

void* UiWindow_Create(const char* title, int w, int h)
{
    s_co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // the file dialog
    if (!SDL_WasInit(SDL_INIT_VIDEO) && !SDL_InitSubSystem(SDL_INIT_VIDEO))
        return nullptr;
    if (const char* size = EnvGet("SCR_UI_SIZE", "BKR_UI_SIZE"))
    {
        int tw = 0, th = 0;
        if (sscanf(size, "%dx%d", &tw, &th) == 2 && tw >= 320 && th >= 240)
        {
            w = tw;
            h = th;
        }
    }
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    w = std::min(w, (int)(wa.right - wa.left) * 9 / 10);
    h = std::min(h, (int)(wa.bottom - wa.top) * 9 / 10);
    s_launcher = SDL_CreateWindow(title, w, h, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (s_launcher)
    {
        SDL_SetWindowMinimumSize(s_launcher, 800, 560);
        SDL_SetWindowPosition(s_launcher, wa.left + (wa.right - wa.left - w) / 2,
                              wa.top + (wa.bottom - wa.top - h) / 2);
    }
    s_quit = false;
    return s_launcher;
}

void UiWindow_Show() { SDL_ShowWindow(s_launcher); }

bool UiWindow_Pump(uint32_t& resizeW, uint32_t& resizeH)
{
    resizeW = resizeH = 0;
    bool open = true;
    SDL_Event e;
    while (SDL_PollEvent(&e))
    {
        if (ImGui::GetCurrentContext()) ImGui_ImplSDL3_ProcessEvent(&e);
        if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) open = false;
        if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
        {
            resizeW = (uint32_t)std::max(1, e.window.data1);
            resizeH = (uint32_t)std::max(1, e.window.data2);
        }
    }
    if (s_launcher)
    {
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(s_launcher, &pw, &ph);
        if (pw > 0 && ph > 0)
        {
            resizeW = (uint32_t)pw;
            resizeH = (uint32_t)ph;
        }
    }
    if (!open) s_quit = true;
    return !s_quit;
}

bool UiWindow_GetPixelSize(uint32_t& outW, uint32_t& outH)
{
    outW = outH = 0;
    if (!s_launcher) return false;
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(s_launcher, &pw, &ph);
    if (pw <= 0 || ph <= 0) return false;
    outW = (uint32_t)pw;
    outH = (uint32_t)ph;
    return true;
}

void UiWindow_Destroy()
{
    if (s_launcher)
    {
        SDL_HideWindow(s_launcher);
        SDL_DestroyWindow(s_launcher);
    }
    s_launcher = nullptr;
    SDL_Event e;
    while (SDL_PollEvent(&e))
    {
    }
    if (SUCCEEDED(s_co)) CoUninitialize();
    s_co = E_FAIL;
}

// ---------------------------------------------------------------- the desktop
void Shell_OpenUrl(const std::string& url) { ShellExecuteW(nullptr, L"open", Widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

void Shell_OpenFolder(const std::filesystem::path& dir)
{
    ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------- installer dialogs
// COM for the shell dialogs, also when no launcher window has initialised it
struct ComScope
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComScope() { if (SUCCEEDED(hr)) CoUninitialize(); }
};

static bool Dialog_PickFiltered(std::filesystem::path& out, COMDLG_FILTERSPEC* filters, UINT n, const wchar_t* title)
{
    ComScope com;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
        return false;
    dlg->SetFileTypes(n, filters);
    dlg->SetTitle(title);
    bool ok = false;
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->Show(nullptr)) && SUCCEEDED(dlg->GetResult(&item)))
    {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        {
            out = path;
            ok = true;
            CoTaskMemFree(path);
        }
        item->Release();
    }
    dlg->Release();
    return ok;
}

bool Dialog_PickDiscImage(std::filesystem::path& out)
{
    COMDLG_FILTERSPEC filters[] = { { L"Wii disc images", kInstallImageFilter }, { L"All files", L"*.*" } };
    return Dialog_PickFiltered(out, filters, 2, L"Select your Sonic Colors disc image (USA, Europe or Japan)");
}

bool Dialog_PickWavFile(std::filesystem::path& out)
{
    COMDLG_FILTERSPEC filters[] = { { L"WAV audio", L"*.wav" }, { L"All files", L"*.*" } };
    return Dialog_PickFiltered(out, filters, 2, L"Select a WAV music file");
}

bool Dialog_SaveWavFile(std::filesystem::path& out, const std::string& suggestedName)
{
    ComScope com;
    IFileSaveDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
        return false;
    COMDLG_FILTERSPEC filters[] = { { L"WAV audio", L"*.wav" }, { L"All files", L"*.*" } };
    dlg->SetFileTypes(2, filters);
    dlg->SetTitle(L"Export original music as WAV");
    dlg->SetDefaultExtension(L"wav");
    if (!suggestedName.empty())
        dlg->SetFileName(Widen(suggestedName).c_str());
    bool ok = false;
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->Show(LauncherHwnd())) && SUCCEEDED(dlg->GetResult(&item)))
    {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        {
            out = path;
            ok = true;
            CoTaskMemFree(path);
        }
        item->Release();
    }
    dlg->Release();
    return ok;
}

struct ProgressImpl
{
    ComScope com;
    IProgressDialog* dlg = nullptr;
};

ProgressDialog::ProgressDialog(const std::string& title, const std::string& line1, const std::string& line2) : impl(new ProgressImpl())
{
    IProgressDialog*& dlg = ((ProgressImpl*)impl)->dlg;
    // IID_PPV_ARGS needs a MinGW __uuidof specialization for IProgressDialog; use the IID.
    CoCreateInstance(CLSID_ProgressDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IProgressDialog, (void**)&dlg);
    if (dlg)
    {
        dlg->SetTitle(Widen(title).c_str());
        dlg->SetLine(1, Widen(line1).c_str(), FALSE, nullptr);
        dlg->SetLine(2, Widen(line2).c_str(), TRUE, nullptr);
        dlg->StartProgressDialog(nullptr, nullptr, PROGDLG_NORMAL | PROGDLG_AUTOTIME, nullptr);
    }
}

ProgressDialog::~ProgressDialog()
{
    ProgressImpl* p = (ProgressImpl*)impl;
    if (p->dlg)
    {
        p->dlg->StopProgressDialog();
        p->dlg->Release();
    }
    delete p;
}

bool ProgressDialog::Update(uint64_t done, uint64_t total)
{
    IProgressDialog* dlg = ((ProgressImpl*)impl)->dlg;
    if (!dlg) return false;
    dlg->SetProgress64(done, total);
    return dlg->HasUserCancelled();
}
