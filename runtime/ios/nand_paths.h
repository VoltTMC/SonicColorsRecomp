#pragma once
// Host NAND location + save backup wrappers (game / settings).
#include "ios.h"
#include "nand_backup.h"
#include "../platform/platform.h"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace nand_paths
{
namespace fs = std::filesystem;

// ~/.local/share/SonicColorsRecomp, even if --portable pointed UserDir at the mount.
inline fs::path XdgProductDir()
{
    if (const char* data = Platform_LauncherDataDir()) return fs::path(data);
    const char* xdg = std::getenv("XDG_DATA_HOME");
    fs::path base = (xdg && xdg[0] == '/') ? fs::path(xdg) : fs::path{};
    if (base.empty())
    {
        const char* home = std::getenv("HOME");
        base = fs::path(home && home[0] ? home : "/tmp") / ".local/share";
    }
    return base / "SonicColorsRecomp";
}

inline bool PathInside(const fs::path& path, const fs::path& root)
{
    const std::string p = path.lexically_normal().generic_string();
    std::string r = root.lexically_normal().generic_string();
    if (r.empty()) return false;
    if (r.back() != '/') r.push_back('/');
    return p == r.substr(0, r.size() - 1) || p.rfind(r, 0) == 0;
}

inline bool SaveTreeHasFiles(const fs::path& root)
{
    std::error_code ec;
    const fs::path title = root / "title" / "00010000";
    if (!fs::is_directory(title, ec)) return false;
    for (const auto& id : fs::directory_iterator(title, ec))
    {
        if (ec) break;
        std::error_code dec;
        const fs::path data = id.path() / "data";
        if (!fs::is_directory(data, dec)) continue;
        for (const auto& file : fs::directory_iterator(data, dec))
        {
            if (dec) break;
            std::error_code fec;
            if (file.is_regular_file(fec)) return true;
        }
    }
    return false;
}

inline fs::path DefaultRoot()
{
    const fs::path exe = Platform_ExeDir();
    const fs::path sibling = (exe / ".." / "userdata").lexically_normal();
    const fs::path legacy = exe / "nand";
    const fs::path beside = exe / "userdata";
    fs::path user = Platform_UserDir() / "userdata";
    // RecompLauncher keeps saves in {data}/userdata. That is the same folder as
    // exe/../userdata when the game is installed one directory under recompdata.
    if (Platform_LauncherDataDir())
        user = Platform_UserDir() / "userdata";
    // AppImage: /proc/self/exe is on the read-only squashfs mount. ../userdata
    // cannot be created there, and create_directories throws — the game thread
    // aborts with no further log line (Steam Deck #19).
    if (std::getenv("APPIMAGE"))
    {
        if (PathInside(user, exe))
            user = XdgProductDir() / "userdata";
    }
    // An empty folder created by a newer build must not hide the tree that
    // already has the save files. RecompLauncher's folder is that tree.
    const fs::path existing[] = { user, sibling, legacy, beside };
    for (const fs::path& candidate : existing)
        if (SaveTreeHasFiles(candidate)) return candidate;
    if (Platform_LauncherDataDir() || std::getenv("APPIMAGE")) return user;
    if (Platform_ExplicitPortable() || Platform_IsInstalledLayout()) return user;
    std::error_code ec;
    if (fs::exists(sibling, ec) || !fs::exists(legacy, ec)) return sibling;
    return legacy;
}

inline fs::path ActiveRoot()
{
    const std::string& live = IOS_NandRoot();
    if (!live.empty()) return fs::path(live);
    return DefaultRoot();
}

inline bool BackupNow(fs::path& outDir, std::string& error)
{
    return nand_backup::BackupTree(ActiveRoot(), outDir, error);
}

inline bool LatestBackup(fs::path& out)
{
    return nand_backup::LatestBackupIn(ActiveRoot(), out);
}

inline std::vector<fs::path> ListBackups()
{
    return nand_backup::ListBackupsIn(ActiveRoot());
}

inline bool RestoreFrom(const fs::path& backup, std::string& error)
{
    return nand_backup::RestoreTree(ActiveRoot(), backup, error);
}
}   // namespace nand_paths
