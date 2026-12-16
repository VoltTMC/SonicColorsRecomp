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

inline fs::path DefaultRoot()
{
    // RecompLauncher: with the rest of the user data, not beside the executable
    if (Platform_LauncherDataDir()) return Platform_UserDir() / "userdata";
    // AppImage: /proc/self/exe is on the read-only squashfs mount. ../userdata
    // cannot be created there, and create_directories throws — the game thread
    // aborts with no further log line (Steam Deck #19).
    if (std::getenv("APPIMAGE"))
    {
        fs::path nand = Platform_UserDir() / "userdata";
        if (PathInside(nand, Platform_ExeDir()))
            nand = XdgProductDir() / "userdata";
        return nand;
    }
    // Config lives in Platform_UserDir. Saves do too, except a dev build whose
    // exe is in out/ or build/ and whose saves are already in ../userdata.
    fs::path user = Platform_UserDir() / "userdata";
    if (Platform_ExplicitPortable() || Platform_IsInstalledLayout()) return user;
    std::error_code ec;
    if (fs::exists(user, ec)) return user;
    if (Platform_UserDir() == Platform_ExeDir())
    {
        fs::path root = Platform_ExeDir();
        fs::path sibling = (root / ".." / "userdata").lexically_normal();
        fs::path legacy = root / "nand";
        if (sibling != user && fs::exists(sibling, ec)) return sibling;
        if (fs::exists(legacy, ec)) return legacy;
    }
    return user;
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
