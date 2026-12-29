#include "update_check.h"
#include "release_notes.h"
#include "update_apply.h"
#include "../log.h"
#include "../net/http.h"
#include "../net/sha256.h"
#include "../platform/platform.h"
#include "../platform/ui.h"
#include "../version.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace
{
std::mutex s_mu;
std::string s_msg;
std::string s_notes;
std::string s_url = "https://github.com/VoltTMC/SonicColorsRecomp/releases";
std::string s_assetUrl;
std::string s_assetName;
uint64_t s_assetSize = 0;
std::string s_assetSha256;   // lowercase hex from the asset's "digest", empty if none
std::atomic<bool> s_busy{ false };
std::atomic<bool> s_done{ false };
std::atomic<bool> s_newer{ false };
std::atomic<bool> s_started{ false };

std::mutex s_dlMu;
std::string s_dlMsg;
std::string s_dlPath;
HttpProgress s_dlProgress;
std::atomic<bool> s_dlBusy{ false };
std::atomic<bool> s_dlDone{ false };
std::atomic<bool> s_dlOk{ false };

std::string NormTag(std::string s)
{
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
    const auto dash = s.find('-');
    if (dash != std::string::npos) s.resize(dash);
    return s;
}

// The numbers of a release tag: "v0.5.5" or `git describe` output such as
// "v0.5.5-12-gabc1234-dirty" give {0, 5, 5}. Empty when it does not start with
// numbers (a bare commit hash from `git describe --always`).
std::vector<uint32_t> TagNumbers(const std::string& tag)
{
    std::vector<uint32_t> v;
    std::string s = NormTag(tag);
    size_t i = 0;
    while (i < s.size() && v.size() < 4)
    {
        if (!std::isdigit((unsigned char)s[i])) return v.size() >= 2 ? v : std::vector<uint32_t>{};
        uint64_t n = 0;
        while (i < s.size() && std::isdigit((unsigned char)s[i]) && n < 0xFFFFFFFFull) n = n * 10 + (uint32_t)(s[i++] - '0');
        v.push_back((uint32_t)std::min<uint64_t>(n, 0xFFFFFFFFull));
        if (i < s.size() && s[i] != '.') break;
        if (i < s.size()) i++;
    }
    return v.size() >= 2 ? v : std::vector<uint32_t>{};
}

// <0 when a is older than b, 0 same, >0 newer. Missing parts count as 0 (0.6 == 0.6.0).
int CompareVersions(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b)
{
    for (size_t i = 0; i < std::max(a.size(), b.size()); i++)
    {
        const uint32_t x = i < a.size() ? a[i] : 0, y = i < b.size() ? b[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

const char* WantedAssetNeedle()
{
#ifdef _WIN32
    return "windows-x86_64.zip";
#else
    return "linux-x86_64.AppImage";
#endif
}

void PickAsset(const nlohmann::json& j, std::string& url, std::string& name, uint64_t& size, std::string& sha256)
{
    url.clear();
    name.clear();
    size = 0;
    sha256.clear();
    if (!j.contains("assets") || !j["assets"].is_array()) return;
    const char* needle = WantedAssetNeedle();
    for (const auto& a : j["assets"])
    {
        const std::string n = a.value("name", "");
        if (n.find(needle) == std::string::npos) continue;
        name = n;
        url = a.value("browser_download_url", "");
        size = a.value("size", (uint64_t)0);
        // GitHub lists "digest": "sha256:<hex>" for assets uploaded since mid-2025.
        if (a.contains("digest") && a["digest"].is_string())
        {
            std::string d = a["digest"].get<std::string>();
            if (d.rfind("sha256:", 0) == 0 && d.size() == 7 + 64)
            {
                d.erase(0, 7);
                std::transform(d.begin(), d.end(), d.begin(), [](unsigned char c) { return (char)std::tolower(c); });
                if (d.find_first_not_of("0123456789abcdef") == std::string::npos) sha256 = d;
            }
        }
        break;
    }
}

constexpr int kDownloadKeep = 3;

void PruneDownloads(const fs::path& dir)
{
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    struct Entry
    {
        fs::path path;
        fs::file_time_type mtime;
    };
    std::vector<Entry> files;
    for (const auto& e : fs::directory_iterator(dir, ec))
    {
        if (ec || !e.is_regular_file(ec)) continue;
        const auto ext = e.path().extension().string();
        if (ext != ".AppImage" && ext != ".zip" && ext != ".part") continue;
        files.push_back({ e.path(), e.last_write_time(ec) });
    }
    if ((int)files.size() <= kDownloadKeep) return;
    std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) { return a.mtime > b.mtime; });
    for (size_t i = (size_t)kDownloadKeep; i < files.size(); i++)
    {
        fs::remove(files[i].path, ec);
        ec.clear();
    }
}

// fsync a file or a folder (its entries). Linux only: the AppImage path is Linux only.
bool SyncToDisk([[maybe_unused]] const fs::path& path, [[maybe_unused]] bool dir)
{
#ifdef _WIN32
    return true;
#else
    const int fd = ::open(path.c_str(), (dir ? O_RDONLY | O_DIRECTORY : O_RDONLY) | O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
#endif
}

void MakeExecutableIfAppImage(const fs::path& path)
{
#ifndef _WIN32
    const auto name = path.filename().string();
    if (name.find(".AppImage") == std::string::npos) return;
    std::error_code ec;
    fs::permissions(path,
                    fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add, ec);
#endif
}

}   // namespace

void UpdateCheck_Start(bool force)
{
    if (!force)
    {
        bool expected = false;
        if (!s_started.compare_exchange_strong(expected, true)) return;
    }
    else
        s_started.store(true, std::memory_order_relaxed);
    if (s_busy.exchange(true)) return;
    s_done.store(false, std::memory_order_relaxed);
    s_newer.store(false, std::memory_order_relaxed);
    {
        std::lock_guard lk(s_mu);
        s_msg = "Checking GitHub Releases…";
        s_notes.clear();
        s_assetUrl.clear();
        s_assetName.clear();
        s_assetSize = 0;
        s_assetSha256.clear();
    }
    std::thread([] {
        std::string body, err, msg, notes;
        std::string url = "https://github.com/VoltTMC/SonicColorsRecomp/releases";
        std::string assetUrl, assetName, assetSha256;
        uint64_t assetSize = 0;
        bool newer = false;
        const bool ok = Http_Get(
            "https://api.github.com/repos/VoltTMC/SonicColorsRecomp/releases/latest", body, err);
        if (!ok)
            msg = "Update check failed: " + (err.empty() ? "network error" : err);
        else
        {
            try
            {
                auto j = nlohmann::json::parse(body);
                const std::string tag = j.value("tag_name", "");
                url = j.value("html_url", url);
                PickAsset(j, assetUrl, assetName, assetSize, assetSha256);
                const std::string local(g_version);
                // Compare version numbers, not strings: a build ahead of the latest
                // release (or a bare commit hash) was offered that release as an update.
                const std::vector<uint32_t> remoteV = TagNumbers(tag), localV = TagNumbers(local);
                const int cmp = (!remoteV.empty() && !localV.empty()) ? CompareVersions(remoteV, localV) : 0;
                if (tag.empty())
                    msg = "No release tag in the API response.";
                else if (NormTag(tag) == NormTag(local) || (!remoteV.empty() && !localV.empty() && cmp == 0))
                    msg = std::format("Up to date (latest {}).", tag);
                else if (!remoteV.empty() && !localV.empty() && cmp < 0)
                    msg = std::format("This build ({}) is newer than the latest release ({}).", local, tag);
                else if (!remoteV.empty() && localV.empty())
                    msg = std::format("Latest release is {} (this build: {}, a development build).", tag, local);
                else
                {
                    newer = true;
                    msg = std::format("Latest release is {} (this build: {}).", tag, local);
                    if (!assetName.empty())
                        msg += std::format(" Package: {}.", assetName);
                    notes = SoftenReleaseBody(j.value("body", ""));
                }
            }
            catch (...)
            {
                msg = "Could not parse GitHub release info.";
            }
        }
        {
            std::lock_guard lk(s_mu);
            s_msg = std::move(msg);
            s_notes = std::move(notes);
            s_url = std::move(url);
            s_assetUrl = std::move(assetUrl);
            s_assetName = std::move(assetName);
            s_assetSize = assetSize;
            s_assetSha256 = std::move(assetSha256);
        }
        s_newer.store(newer, std::memory_order_relaxed);
        s_done.store(true, std::memory_order_release);
        s_busy.store(false, std::memory_order_relaxed);
    }).detach();
}

bool UpdateCheck_Busy() { return s_busy.load(std::memory_order_relaxed); }
bool UpdateCheck_HasResult() { return s_done.load(std::memory_order_acquire); }
bool UpdateCheck_NewerAvailable() { return s_newer.load(std::memory_order_relaxed); }

std::string UpdateCheck_Message()
{
    std::lock_guard lk(s_mu);
    return s_msg;
}

std::string UpdateCheck_Notes()
{
    std::lock_guard lk(s_mu);
    return s_notes;
}

std::string UpdateCheck_ReleasesUrl()
{
    std::lock_guard lk(s_mu);
    return s_url;
}

void UpdateCheck_OpenReleases()
{
    Shell_OpenUrl(UpdateCheck_ReleasesUrl());
}

bool UpdateCheck_CanDownload()
{
    std::lock_guard lk(s_mu);
    return s_newer.load(std::memory_order_relaxed) && !s_assetUrl.empty() && !s_assetName.empty();
}

void UpdateCheck_StartDownload()
{
    if (!UpdateCheck_CanDownload()) return;
    if (s_dlBusy.exchange(true)) return;
    s_dlDone.store(false, std::memory_order_relaxed);
    s_dlOk.store(false, std::memory_order_relaxed);
    s_dlProgress.done.store(0);
    s_dlProgress.total.store(0);
    s_dlProgress.cancel.store(false);
    std::string url, name, sha256;
    uint64_t size = 0;
    {
        std::lock_guard lk(s_mu);
        url = s_assetUrl;
        name = s_assetName;
        size = s_assetSize;
        sha256 = s_assetSha256;
    }
    {
        std::lock_guard lk(s_dlMu);
        s_dlPath.clear();
        s_dlMsg = std::format("Downloading {}…", name);
    }
    std::thread([url, name, size, sha256] {
        std::error_code ec;
        fs::path dir = Platform_UserDir() / "downloads";
        fs::create_directories(dir, ec);
        std::string safe;
        for (char c : name)
            safe += std::isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-' ? c : '_';
        if (safe.empty()) safe = "update.bin";
        fs::path dest = dir / safe;
        std::string err;
        uint64_t maxBytes =
            size ? std::min<uint64_t>(kHttpMaxDownload, size * 2 + (uint64_t(1) << 20)) : kHttpMaxDownload;
        bool ok = Http_Download(url, dest, err, &s_dlProgress, maxBytes);
        if (ok)
        {
            std::string vErr;
            if (!UpdateApply_FileSizeOk(dest, size, vErr))
            {
                ok = false;
                err = vErr;
            }
            else if (!sha256.empty() && Sha256_FileHex(dest) != sha256)
            {
                // TLS covers the transfer; this also catches a truncated or corrupted
                // file and a CDN serving the wrong bytes.
                ok = false;
                err = "downloaded file does not match the release's SHA-256 checksum";
            }
            else
            {
                const bool wantAppImage = name.find(".AppImage") != std::string::npos;
                const bool wantZip = name.find(".zip") != std::string::npos;
                if (wantZip && !UpdateApply_LooksLikeZip(dest))
                {
                    ok = false;
                    err = "downloaded file is not a valid zip package";
                }
                else if (wantAppImage && !UpdateApply_LooksLikeAppImage(dest))
                {
                    ok = false;
                    err = "downloaded file is not a valid AppImage";
                }
                else if (wantZip && !UpdateApply_ZipContainsExe(dest, "SonicColorsRecomp.exe", vErr))
                {
                    ok = false;
                    err = vErr;
                }
            }
            if (!ok)
            {
                std::error_code rmEc;
                fs::remove(dest, rmEc);
            }
            else
            {
                MakeExecutableIfAppImage(dest);
                PruneDownloads(dir);
            }
        }
        {
            std::lock_guard lk(s_dlMu);
            if (ok)
            {
                s_dlPath = dest.string();
                s_dlMsg = std::format("Downloaded {} — verify complete; install when ready.", safe);
            }
            else
            {
                s_dlPath.clear();
                s_dlMsg = "Download failed: " + (err.empty() ? "network error" : err);
            }
        }
        s_dlOk.store(ok, std::memory_order_relaxed);
        s_dlDone.store(true, std::memory_order_release);
        s_dlBusy.store(false, std::memory_order_relaxed);
    }).detach();
}

void UpdateCheck_WaitDownload()
{
    while (s_dlBusy.load(std::memory_order_relaxed))
        Platform_SleepMs(50);
}

bool UpdateCheck_DownloadBusy() { return s_dlBusy.load(std::memory_order_relaxed); }
bool UpdateCheck_DownloadDone() { return s_dlDone.load(std::memory_order_acquire); }
bool UpdateCheck_DownloadOk() { return s_dlOk.load(std::memory_order_relaxed); }

std::string UpdateCheck_DownloadMessage()
{
    std::lock_guard lk(s_dlMu);
    return s_dlMsg;
}

float UpdateCheck_DownloadProgress()
{
    if (!s_dlBusy.load(std::memory_order_relaxed) && !s_dlDone.load(std::memory_order_relaxed))
        return -1.f;
    const uint64_t total = s_dlProgress.total.load(std::memory_order_relaxed);
    if (!total) return -1.f;
    const uint64_t done = s_dlProgress.done.load(std::memory_order_relaxed);
    return (float)((double)done / (double)total);
}

std::string UpdateCheck_DownloadPath()
{
    std::lock_guard lk(s_dlMu);
    return s_dlPath;
}

void UpdateCheck_OpenDownloadFolder()
{
    fs::path dir = Platform_UserDir() / "downloads";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string path = UpdateCheck_DownloadPath();
    if (!path.empty())
    {
        fs::path p(path);
        Shell_OpenFolder(p.has_parent_path() ? p.parent_path() : dir);
    }
    else
        Shell_OpenFolder(dir);
}

bool UpdateCheck_DownloadedPackageIsAppImage()
{
    const std::string path = UpdateCheck_DownloadPath();
    if (path.size() < 9) return false;
    std::string lower = path;
    for (char& c : lower) c = (char)std::tolower((unsigned char)c);
    return lower.ends_with(".appimage");
}

void UpdateCheck_OpenDownloadedPackage()
{
    const std::string path = UpdateCheck_DownloadPath();
    if (path.empty())
    {
        UpdateCheck_OpenDownloadFolder();
        return;
    }
    if (UpdateCheck_DownloadedPackageIsAppImage())
        Shell_OpenUrl(path);
    else
        UpdateCheck_OpenDownloadFolder();
}

bool UpdateCheck_CanApplyAppImage()
{
    if (!UpdateCheck_DownloadOk() || !UpdateCheck_DownloadedPackageIsAppImage()) return false;
    const std::string app = Platform_AppImagePath();
    if (app.empty()) return false;
    const std::string dl = UpdateCheck_DownloadPath();
    if (dl.empty() || !fs::is_regular_file(dl)) return false;
    if (!UpdateApply_LooksLikeAppImage(dl)) return false;
#ifndef _WIN32
    // The update renames a new file over the AppImage, which needs a writable folder. The
    // AppImage itself cannot be opened for writing while it runs (ETXTBSY).
    const fs::path dir = fs::path(app).parent_path();
    return ::access(dir.empty() ? "." : dir.c_str(), W_OK) == 0;
#else
    return false;
#endif
}

bool UpdateCheck_ApplyAppImageAndRelaunch(std::string& err)
{
    err.clear();
    if (!UpdateCheck_CanApplyAppImage())
    {
        err = "AppImage update apply is only available when running from a writable AppImage.";
        return false;
    }
    const fs::path dest(Platform_AppImagePath());
    const fs::path src(UpdateCheck_DownloadPath());
    if (!UpdateApply_LooksLikeAppImage(src))
    {
        err = "Downloaded package failed AppImage validation.";
        return false;
    }
    if (fs::equivalent(src, dest))
    {
        err = "Download path is the running AppImage; nothing to install.";
        return false;
    }
    const fs::path tmp = dest.string() + ".new";
    std::error_code ec;
    fs::remove(tmp, ec);
    ec.clear();
    fs::copy_file(src, tmp, fs::copy_options::overwrite_existing, ec);
    if (ec)
    {
        err = "Preparing installation failed: " + ec.message();
        return false;
    }
    MakeExecutableIfAppImage(tmp);
    // The new AppImage must be on disk before the rename replaces the old one: otherwise
    // a power cut (a Steam Deck battery running out) right after could leave an empty or
    // half-written AppImage that does not start. No ".preupdate" copy: a failed rename
    // leaves the old AppImage untouched, so it protected nothing and cost a full copy.
    if (!SyncToDisk(tmp, false))
    {
        fs::remove(tmp, ec);
        err = "Preparing installation failed: could not write the update to disk. "
              "Your previous AppImage is unchanged.";
        return false;
    }
    if (!Platform_ReplaceFile(tmp.string(), dest.string()))
    {
        fs::remove(tmp, ec);
        err = "Could not replace the running AppImage (permission denied or file locked). "
              "Your previous AppImage is unchanged.";
        return false;
    }
    MakeExecutableIfAppImage(dest);
    SyncToDisk(dest.parent_path(), true);   // the rename itself; best effort
    fs::remove(fs::path(dest.string() + ".preupdate"), ec);   // left by older versions
    LOG_INFO("applied AppImage update → {}", dest.string());
    Platform_RelaunchExecutable(dest.string());
    err = "Restart failed after install; relaunch the AppImage manually.";
    return false;
}

bool UpdateCheck_DownloadedPackageIsZip()
{
    const std::string path = UpdateCheck_DownloadPath();
    if (path.size() < 4) return false;
    std::string lower = path;
    for (char& c : lower) c = (char)std::tolower((unsigned char)c);
    return lower.ends_with(".zip");
}

bool UpdateCheck_CanApplyWindowsZip()
{
#ifdef _WIN32
    if (!UpdateCheck_DownloadOk() || !UpdateCheck_DownloadedPackageIsZip()) return false;
    const std::string dl = UpdateCheck_DownloadPath();
    if (dl.empty() || !fs::is_regular_file(dl)) return false;
    // Full zip scan runs at download + apply time; keep this UI gate cheap.
    if (!UpdateApply_LooksLikeZip(dl)) return false;
    const fs::path exeDir = Platform_ExeDir();
    const fs::path probe = exeDir / ".scr_write_probe";
    FILE* f = _wfopen(probe.c_str(), L"wb");   // the wide path: a non-ASCII folder works too
    if (!f) return false;
    std::fclose(f);
    std::error_code ec;
    fs::remove(probe, ec);
    return true;
#else
    return false;
#endif
}

bool UpdateCheck_ApplyWindowsZipAndRelaunch(std::string& err)
{
    err.clear();
    if (!UpdateCheck_CanApplyWindowsZip())
    {
        err = "Zip update apply needs a writable install folder "
              "(per-user install under LocalAppData\\Programs, or portable ZIP).";
        return false;
    }
#ifdef _WIN32
    const fs::path zip(UpdateCheck_DownloadPath());
    const fs::path dest = Platform_ExeDir();
    std::string vErr;
    if (!UpdateApply_LooksLikeZip(zip) || !UpdateApply_ZipContainsExe(zip, "SonicColorsRecomp.exe", vErr))
    {
        err = vErr.empty() ? "Downloaded zip failed validation." : vErr;
        return false;
    }
    // Helper + staging live under user downloads so they are not replaced mid-update.
    const fs::path dlDir = Platform_UserDir() / "downloads";
    const fs::path script = dlDir / "apply_update.ps1";
    const fs::path stage = dlDir / "_scr_update_stage";
    const fs::path log = dlDir / "apply_update.log";
    std::error_code ec;
    fs::create_directories(dlDir, ec);
    const uint32_t pid = Platform_ProcessId();
    const std::string body =
        UpdateApply_WindowsPs1(zip.string(), dest.string(), "SonicColorsRecomp.exe", pid, stage.string(), log.string());
    {
        // UTF-8 BOM so Windows PowerShell 5.1 accepts Unicode paths in the script.
        FILE* f = _wfopen(script.c_str(), L"wb");
        if (!f)
        {
            err = "Could not write apply_update.ps1";
            return false;
        }
        static const unsigned char bom[] = { 0xEF, 0xBB, 0xBF };
        std::fwrite(bom, 1, sizeof(bom), f);
        std::fwrite(body.data(), 1, body.size(), f);
        std::fclose(f);
    }
    if (!Platform_SpawnDetached(
            { "powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script.string() }))
    {
        err = "Could not start the update helper (powershell.exe).";
        return false;
    }
    LOG_INFO("Windows zip apply scheduled → {} (pid {}, log {})", dest.string(), pid, log.string());
    Platform_ExitProcess(0);
    err = "Exit failed.";
    return false;
#else
    (void)err;
    err = "Windows zip apply is only available on Windows builds.";
    return false;
#endif
}

bool UpdateCheck_CanApplyUpdate()
{
    return UpdateCheck_CanApplyAppImage() || UpdateCheck_CanApplyWindowsZip();
}

bool UpdateCheck_ApplyUpdateAndRelaunch(std::string& err)
{
    if (UpdateCheck_CanApplyAppImage())
        return UpdateCheck_ApplyAppImageAndRelaunch(err);
    if (UpdateCheck_CanApplyWindowsZip())
        return UpdateCheck_ApplyWindowsZipAndRelaunch(err);
    err = "No in-place update apply available for this package.";
    return false;
}
