// Process, paths, time, threads and dialogs on Windows.
#include "../platform.h"
#include "../../log.h"

#include <algorithm>
#include <cstring>
#include <windows.h>
#include <psapi.h>
#include <timeapi.h>

namespace fs = std::filesystem;

void Gamepad_StopRumble();

// ---------------------------------------------------------------- process
// The game is a window program without a console. The options that print something use the
// terminal they were started from; a redirected or piped stdout already works. Playing never
// attaches: closing that terminal would end the game.
static void AttachTerminalForPrintingOptions(int argc, char** argv)
{
    static const char* kPrints[] = { "-h", "--help", "-V", "--version", "--check-updates", "--download-update",
                                     "--list-audio-devices", "--list-gamepads", "--verify-data", "--verify-data-quick",
                                     "--save-diagnostics", "--prepare", "--precompile-shaders", "--check-shader-cache" };
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_UNKNOWN) return;
    for (int i = 1; i < argc; i++)
        for (const char* p : kPrints)
            if (!std::strcmp(argv[i], p))
            {
                if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
                (void)freopen("CONOUT$", "w", stdout);
                (void)freopen("CONOUT$", "w", stderr);
                return;
            }
}

void Platform_Init(int argc, char** argv)
{
    AttachTerminalForPrintingOptions(argc, argv);
    // Per-monitor DPI so the window and ImGui framebuffer scale correctly on high-DPI displays.
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    using DPI_AWARENESS_CONTEXT = HANDLE;
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((DPI_AWARENESS_CONTEXT)(LONG_PTR)-4)
#endif
    using SetDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll"))
    {
        if (auto fn = (SetDpiAwarenessContextFn)(void*)GetProcAddress(user32, "SetProcessDpiAwarenessContext"))
            fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
    // Keep full timer resolution and CPU speed even when the window is minimized or in
    // the background (Windows 11 power throttling would coarsen all waits to ~15.6 ms).
    PROCESS_POWER_THROTTLING_STATE pt{};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    pt.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof(pt));
}

void Platform_RunGame(void (*game)())
{
    // the window has its own thread (gx/video.cpp); the game runs on the main thread,
    // whose stack is large (/STACK in CMakeLists.txt)
    game();
    Platform_ExitProcess(0);
}

// What a bug report needs to tell graphics problems apart: Wine/Proton (its D3D11 is DXVK
// or wined3d, its HLSL compiler vkd3d-shader) and which d3dcompiler DLL is loaded.
void Platform_LogHost()
{
    using WineVersionFn = const char*(__cdecl*)();
    if (auto wineVersion = (WineVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version"))
        LOG_INFO("running under Wine {}", wineVersion());
    if (HMODULE dc = GetModuleHandleW(L"d3dcompiler_47.dll"))
    {
        wchar_t path[MAX_PATH];
        char utf8[MAX_PATH * 3];
        GetModuleFileNameW(dc, path, MAX_PATH);
        WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof(utf8), nullptr, nullptr);
        LOG_INFO("HLSL compiler: {}", utf8);
    }
}

void Platform_Terminate(int code)
{
    TerminateProcess(GetCurrentProcess(), (UINT)code);
    for (;;) {}
}

void Platform_ExitProcess(int code) { ExitProcess((UINT)code); }

void Platform_Restart(bool skipLauncher, bool terminate)
{
    std::wstring cmd = GetCommandLineW();
    if (skipLauncher && cmd.find(L"--skip-launcher") == std::wstring::npos) cmd += L" --skip-launcher";
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    else
        LOG_WARN("restart failed ({})", GetLastError());
    Gamepad_StopRumble();
    if (terminate) Platform_Terminate(0);
    Platform_ExitProcess(0);
}

std::string Platform_AppImagePath() { return {}; }

void Platform_RelaunchExecutable(const std::string& path)
{
    // Windows packages are zips — no AppImage path; still support a generic relaunch helper.
    std::wstring wpath(MultiByteToWideChar(CP_UTF8, 0, path.data(), (int)path.size(), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.data(), (int)path.size(), wpath.data(), (int)wpath.size());
    std::wstring cmd = L"\"" + wpath + L"\"";
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    Gamepad_StopRumble();
    if (CreateProcessW(wpath.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Platform_ExitProcess(0);
    }
    LOG_WARN("relaunch {} failed ({})", path, GetLastError());
    Platform_ExitProcess(1);
}

uint32_t Platform_ProcessId() { return (uint32_t)GetCurrentProcessId(); }

bool Platform_SpawnDetached(const std::vector<std::string>& argv)
{
    if (argv.empty()) return false;
    auto widen = [](const std::string& s) {
        std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
        return w;
    };
    auto quote = [](const std::wstring& a) {
        if (a.find_first_of(L" \t\"") == std::wstring::npos) return a;
        std::wstring o = L"\"";
        for (wchar_t c : a)
        {
            if (c == L'"') o += L"\\\"";
            else o += c;
        }
        o += L'"';
        return o;
    };
    std::wstring cmd;
    for (size_t i = 0; i < argv.size(); i++)
    {
        if (i) cmd += L' ';
        cmd += quote(widen(argv[i]));
    }
    std::wstring mutableCmd = cmd;
    std::wstring exe = widen(argv[0]);
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &si, &pi))
    {
        // Fall back to PATH lookup (cmd.exe, powershell).
        if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                            &pi))
        {
            LOG_WARN("spawn failed ({})", GetLastError());
            return false;
        }
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// ---------------------------------------------------------------- paths and files
fs::path Platform_ExeDir()
{
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(buf).parent_path();
}

static bool s_portable = false;
void Platform_RequestPortable() { s_portable = true; }

bool Platform_ExplicitPortable()
{
    if (s_portable) return true;
    if (const char* env = getenv("SCR_PORTABLE"))
        if (env[0] && env[0] != '0') return true;
    return false;
}

bool Platform_IsInstalledLayout()
{
    std::error_code ec;
    return fs::exists(Platform_ExeDir() / "installed.txt", ec);
}

const char* Platform_LauncherDataDir()
{
    // MinGW's _wgetenv is empty unless the wide environment was initialized, while
    // the launcher sets the narrow variable. Prefer the wide value when it exists.
    static const std::string utf8 = []() -> std::string {
        if (const wchar_t* wide = _wgetenv(L"RECOMPLAUNCHER_DATA"))
            if (wide[0]) return Platform_Utf8(wide);
        if (const char* narrow = std::getenv("RECOMPLAUNCHER_DATA"))
            if (narrow[0]) return narrow;
        return {};
    }();
    return utf8.empty() ? nullptr : utf8.c_str();
}

bool Platform_IsPortable()
{
    if (Platform_LauncherDataDir()) return false;
    if (s_portable) return true;
    if (const char* env = getenv("SCR_PORTABLE"))
        if (env[0] && env[0] != '0') return true;
    if (Platform_IsInstalledLayout()) return false;
    if (const char* env = getenv("SCR_USER_DIR"))
        if (env[0]) return false;
    const fs::path exe = Platform_ExeDir();
    std::error_code ec;
    return fs::exists(exe / "portable.txt", ec) || fs::exists(exe / "config.ini", ec)
           || fs::exists(exe / "userdata", ec) || fs::exists(exe / "nand", ec);
}

// Path from an environment variable, read wide. The narrow getenv value is in the ANSI code
// page, which turns user names outside it into '?' (an unusable path). Empty if unset.
static fs::path EnvPath(const wchar_t* name)
{
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetEnvironmentVariableW(name, buf, (DWORD)std::size(buf));
    return n > 0 && n < std::size(buf) ? fs::path(std::wstring(buf, n)) : fs::path();
}

fs::path Platform_UserDir()
{
    if (const char* data = Platform_LauncherDataDir())
    {
        static const fs::path launcherData = [] {
            const char* data = Platform_LauncherDataDir();
            fs::path d(std::u8string((const char8_t*)data, (const char8_t*)data + std::strlen(data)));
            std::error_code ec;
            fs::create_directories(d, ec);
            return d;
        }();
        return launcherData;
    }
    if (s_portable) return Platform_ExeDir();
    if (const char* env = getenv("SCR_PORTABLE"))
        if (env[0] && env[0] != '0') return Platform_ExeDir();
    if (fs::path env = EnvPath(L"SCR_USER_DIR"); !env.empty()) return env;
    const fs::path exe = Platform_ExeDir();
    const fs::path appdata = EnvPath(L"APPDATA");
    std::error_code ec;
    // Installer layout: always use roaming AppData (install dir may be read-only later).
    if (fs::exists(exe / "installed.txt", ec))
    {
        if (!appdata.empty()) return appdata / "SonicColorsRecomp";
        return exe;
    }
    // Portable ZIP / legacy layout: keep data next to the exe when already present or marked.
    if (fs::exists(exe / "portable.txt", ec) || fs::exists(exe / "config.ini", ec)
        || fs::exists(exe / "userdata", ec) || fs::exists(exe / "nand", ec))
        return exe;
    if (!appdata.empty()) return appdata / "SonicColorsRecomp";
    return exe;
}

fs::path Platform_MusicToolsBinDir()
{
    std::error_code ec;
    fs::path dir = Platform_UserDir() / "tools" / "bin";
    fs::create_directories(dir, ec);
    return dir;
}

fs::path Platform_DolphinTextureDir()
{
    const fs::path up = EnvPath(L"USERPROFILE");
    return !up.empty() ? up / "Documents" / "Dolphin Emulator" / "Load" / "Textures" : fs::path();
}

bool Platform_PrimaryDisplaySize(int& width, int& height)
{
    width = GetSystemMetrics(SM_CXSCREEN);
    height = GetSystemMetrics(SM_CYSCREEN);
    return width > 0 && height > 0;
}

bool Platform_ReplaceFile(const std::string& from, const std::string& to)
{
    auto widen = [](const std::string& s) {
        std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
        return w;
    };
    return MoveFileExW(widen(from).c_str(), widen(to).c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

// Platform_RunProcess lives in runtime/platform/run_process.cpp

std::string Platform_UiFont()
{
    char dir[MAX_PATH];
    UINT n = GetWindowsDirectoryA(dir, MAX_PATH);
    std::string font = n ? std::string(dir, n) + "\\Fonts\\segoeui.ttf" : std::string();
    return !font.empty() && GetFileAttributesA(font.c_str()) != INVALID_FILE_ATTRIBUTES ? font : std::string();
}

std::vector<std::string> Platform_UiFallbackFonts()
{
    std::vector<std::string> fonts;
    char dir[MAX_PATH];
    UINT n = GetWindowsDirectoryA(dir, MAX_PATH);
    if (!n) return fonts;
    for (const char* file : { "msyh.ttc", "msjh.ttc", "YuGothM.ttc", "malgun.ttf", "seguisym.ttf" })
    {
        std::string path = std::string(dir, n) + "\\Fonts\\" + file;
        if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) fonts.push_back(path);
    }
    return fonts;
}

std::string Platform_Utf8(const wchar_t* s)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
    return out;
}

// ---------------------------------------------------------------- time
uint64_t Platform_TickMs() { return GetTickCount64(); }

uint64_t Platform_PerfCounter()
{
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return (uint64_t)q.QuadPart;
}

uint64_t Platform_PerfFrequency()
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return (uint64_t)f.QuadPart;
}

uint64_t Platform_ProcessRssMb()
{
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) return 0;
    return (uint64_t)(pmc.WorkingSetSize / (1024ull * 1024ull));
}

void Platform_SleepMs(uint32_t ms) { Sleep(ms); }

void Platform_SleepUs(uint32_t us)
{
    if (!us)
    {
        Sleep(0);
        return;
    }
    // One timer per thread that sleeps this way (the guest thread's pacer).
    thread_local HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                       TIMER_ALL_ACCESS);
    if (!timer)
    {
        Sleep(us >= 1000 ? us / 1000 : 0);
        return;
    }
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)us * 10;   // relative, 100 ns units
    if (!SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0))
    {
        Sleep(us >= 1000 ? us / 1000 : 0);
        return;
    }
    WaitForSingleObject(timer, INFINITE);
}

// ---------------------------------------------------------------- threads
void Thread_SetName(const char* name)
{
    wchar_t w[64];
    MultiByteToWideChar(CP_UTF8, 0, name, -1, w, 64);
    SetThreadDescription(GetCurrentThread(), w);
}

void Thread_SetPriority(ThreadPriority p)
{
    SetThreadPriority(GetCurrentThread(), p == ThreadPriority::TimeCritical ? THREAD_PRIORITY_TIME_CRITICAL : THREAD_PRIORITY_BELOW_NORMAL);
}

PlatformEvent::PlatformEvent() : impl(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}
PlatformEvent::~PlatformEvent() { CloseHandle(impl); }
void PlatformEvent::Set() { SetEvent(impl); }
void PlatformEvent::Wait(uint32_t ms) { WaitForSingleObject(impl, ms); }

// Waits use a high-resolution waitable timer: plain Sleep/WaitForSingleObject follow
// the system tick, which Windows 11 keeps at ~15.6 ms for minimized or throttled
// processes regardless of timeBeginPeriod. Late events made the game's audio replay
// stale buffers (stutter) and could delay VI interrupts.
static HANDLE s_hrTimer = nullptr;

void Platform_TimerThreadSetup()
{
    Thread_SetPriority(ThreadPriority::TimeCritical);
    timeBeginPeriod(1);
    s_hrTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!s_hrTimer) LOG_WARN("scheduler: no high-resolution timer, timing may be coarse");
}

void Platform_TimerWait(PlatformEvent& wake, uint64_t hns)
{
    if (s_hrTimer)
    {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)hns;   // relative
        if (due.QuadPart > -1) due.QuadPart = -1;
        SetWaitableTimerEx(s_hrTimer, &due, 0, nullptr, nullptr, nullptr, 0);
        HANDLE hs[2] = { wake.impl, s_hrTimer };
        WaitForMultipleObjects(2, hs, FALSE, INFINITE);
        CancelWaitableTimer(s_hrTimer);
    }
    else
        WaitForSingleObject(wake.impl, (DWORD)std::max<uint64_t>(1, hns / 10000));
}

bool Platform_ProcessMemoryBarrier()
{
    // Vista+; Wine implements it too (membarrier or an equivalent IPI).
    FlushProcessWriteBuffers();
    return true;
}

// ---------------------------------------------------------------- memory
void* Platform_AllocPages(size_t bytes) { return VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }

// ---------------------------------------------------------------- dialogs
static std::wstring Widen(const std::string& s)
{
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
    return w;
}

MsgResult Platform_MessageBox(const std::string& title, const std::string& text, MsgButtons buttons, MsgIcon icon)
{
    UINT type = buttons == MsgButtons::YesNoCancel ? MB_YESNOCANCEL : buttons == MsgButtons::OkCancel ? MB_OKCANCEL : MB_OK;
    type |= icon == MsgIcon::Error ? MB_ICONERROR : icon == MsgIcon::Question ? MB_ICONQUESTION : MB_ICONINFORMATION;
    switch (MessageBoxW(nullptr, Widen(text).c_str(), Widen(title).c_str(), type))
    {
    case IDOK: return MsgResult::Ok;
    case IDYES: return MsgResult::Yes;
    case IDNO: return MsgResult::No;
    default: return MsgResult::Cancel;
    }
}

void Platform_ErrorBox(const std::string& title, const std::string& text)
{
    MessageBoxA(nullptr, text.c_str(), title.c_str(), MB_ICONERROR);
}
