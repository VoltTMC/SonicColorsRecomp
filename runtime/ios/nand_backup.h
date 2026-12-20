#pragma once
// Save-tree backup/restore without linking IOS / platform (for unit tests and tooling).
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <vector>

namespace nand_backup
{
namespace fs = std::filesystem;

// Backup, prune and restore of a tree run one at a time. The automatic backup runs on
// its own thread: its prune could delete the backup a restore from the settings menu was
// copying from, after the restore had already cleared the current save folders.
inline std::mutex& TreeMutex()
{
    static std::mutex m;
    return m;
}

// A backup is copied into "<timestamp>.partial" and renamed once complete. The game exits
// without shutdown (closing the window ends the process), so a backup running on its own
// thread can be cut off mid-copy; under its final name it would look complete, and be the
// newest one, the one a restore would pick.
constexpr const char* kPartialSuffix = ".partial";

inline bool IsPartial(const fs::path& dir) { return dir.extension() == kPartialSuffix; }

// Removes partial backups left by an earlier run. Caller holds TreeMutex.
inline void RemovePartials(const fs::path& backupsDir)
{
    std::error_code ec;
    std::vector<fs::path> stale;
    for (const auto& e : fs::directory_iterator(backupsDir, ec))
    {
        if (ec) break;
        if (IsPartial(e.path())) stale.push_back(e.path());
    }
    for (const fs::path& p : stale) fs::remove_all(p, ec);
}

inline std::string TimestampName()
{
    using clock = std::chrono::system_clock;
    auto t = clock::to_time_t(clock::now());
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return std::format("{:04d}{:02d}{:02d}_{:02d}{:02d}{:02d}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                       tm.tm_hour, tm.tm_min, tm.tm_sec);
}

// The top-level folders of the Wii NAND that hold saves and system data. Backup and
// restore touch only these. The save root can also hold other things: in a portable or
// dev layout it is userdata/, where the music mods (GBs) and previews live too. Copying
// the whole root made every backup a multi-GB copy, and a restore deleted the music.
// tmp is left out: it holds no saves.
inline bool IsSaveFolder(const fs::path& name)
{
    static const char* const kDirs[] = { "title", "shared1", "shared2", "sys", "meta", "ticket", "import", "wfs" };
    const std::string n = name.string();
    for (const char* d : kDirs)
        if (n == d) return true;
    return false;
}

// Recursive copy that skips "*.tmp": a save being written goes to <file>.tmp then is
// renamed, and copying one in flight could fail or capture half a file.
inline bool CopySaveTree(const fs::path& from, const fs::path& to, std::error_code& ec)
{
    fs::create_directories(to, ec);
    if (ec) return false;
    for (auto it = fs::directory_iterator(from, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
    {
        const fs::path& src = it->path();
        std::error_code tec;
        const fs::file_status st = it->symlink_status(tec);
        if (tec) continue;   // vanished while listing
        if (fs::is_directory(st))
        {
            if (!CopySaveTree(src, to / src.filename(), ec)) return false;
        }
        else if (fs::is_regular_file(st) && src.extension() != ".tmp")
        {
            fs::copy_file(src, to / src.filename(), fs::copy_options::overwrite_existing, ec);
            if (ec)
            {
                // A file the game removed or renamed between listing and copying is not
                // a failure of the backup.
                std::error_code xec;
                if (!fs::exists(src, xec))
                {
                    ec.clear();
                    continue;
                }
                return false;
            }
        }
    }
    return !ec;
}

inline bool BackupTree(const fs::path& root, fs::path& outDir, std::string& error)
{
    std::lock_guard lk(TreeMutex());
    std::error_code ec;
    if (!fs::exists(root, ec))
    {
        error = "No save data folder yet (" + root.string() + ")";
        return false;
    }
    std::vector<fs::path> dirs;
    for (const auto& e : fs::directory_iterator(root, ec))
    {
        if (ec) break;
        std::error_code dec;
        if (IsSaveFolder(e.path().filename()) && e.is_directory(dec)) dirs.push_back(e.path());
    }
    if (dirs.empty())
    {
        error = "Save folder is empty — nothing to back up";
        return false;
    }
    const fs::path backups = root / "save_backups";
    fs::create_directories(backups, ec);
    if (ec)
    {
        error = "Cannot create " + backups.string() + ": " + ec.message();
        return false;
    }
    RemovePartials(backups);
    // Two backups in the same second would otherwise share (and merge into) one folder.
    const std::string stamp = TimestampName();
    std::string name = stamp;
    for (int i = 2; fs::exists(backups / name, ec) && i < 100; i++) name = stamp + "_" + std::to_string(i);
    outDir = backups / name;
    fs::path work = outDir;
    work += kPartialSuffix;
    fs::create_directories(work, ec);
    if (ec)
    {
        error = "Cannot create " + work.string() + ": " + ec.message();
        return false;
    }
    for (const fs::path& d : dirs)
    {
        if (!CopySaveTree(d, work / d.filename(), ec))
        {
            error = "Copy failed: " + ec.message();
            std::error_code rec;
            fs::remove_all(work, rec);
            return false;
        }
    }
    fs::rename(work, outDir, ec);
    if (ec)
    {
        error = "Cannot finish backup " + outDir.string() + ": " + ec.message();
        std::error_code rec;
        fs::remove_all(work, rec);
        return false;
    }
    return true;
}

// Replaces the save folders with the backup's. Folders that are not save folders (music
// mods, previews, save_backups itself) are left alone, in the root and in the backup
// (backups taken before the save-folder list also hold the music folders).
inline bool RestoreTree(const fs::path& root, const fs::path& backup, std::string& error)
{
    std::lock_guard lk(TreeMutex());
    if (backup.empty() || !fs::is_directory(backup) || IsPartial(backup))
    {
        error = "Backup folder missing";
        return false;
    }
    std::error_code ec;
    std::vector<fs::path> from;
    for (const auto& e : fs::directory_iterator(backup, ec))
    {
        if (ec) break;
        std::error_code dec;
        if (IsSaveFolder(e.path().filename()) && e.is_directory(dec)) from.push_back(e.path());
    }
    if (from.empty())
    {
        error = "Backup has no save folders";
        return false;
    }
    fs::create_directories(root, ec);
    std::vector<fs::path> clear;
    for (const auto& e : fs::directory_iterator(root, ec))
    {
        if (ec) break;
        if (IsSaveFolder(e.path().filename())) clear.push_back(e.path());
    }
    for (const fs::path& p : clear)
    {
        fs::remove_all(p, ec);
        if (ec)
        {
            error = "Could not clear existing save: " + ec.message();
            return false;
        }
    }
    for (const fs::path& d : from)
    {
        if (!CopySaveTree(d, root / d.filename(), ec))
        {
            error = "Restore copy failed: " + ec.message();
            return false;
        }
    }
    return true;
}

inline bool LatestBackupIn(const fs::path& root, fs::path& out)
{
    fs::path dir = root / "save_backups";
    std::error_code ec;
    if (!fs::exists(dir, ec)) return false;
    fs::path best;
    for (const auto& e : fs::directory_iterator(dir, ec))
    {
        if (ec || !e.is_directory() || IsPartial(e.path())) continue;
        if (best.empty() || e.path().filename() > best.filename()) best = e.path();
    }
    if (best.empty()) return false;
    out = best;
    return true;
}

// Newest-first list of save_backups/* directories (timestamp names sort lexicographically).
inline std::vector<fs::path> ListBackupsIn(const fs::path& root)
{
    std::vector<fs::path> out;
    fs::path dir = root / "save_backups";
    std::error_code ec;
    if (!fs::exists(dir, ec)) return out;
    for (const auto& e : fs::directory_iterator(dir, ec))
    {
        if (ec || !e.is_directory() || IsPartial(e.path())) continue;
        out.push_back(e.path());
    }
    std::sort(out.begin(), out.end(), [](const fs::path& a, const fs::path& b) {
        return a.filename() > b.filename();
    });
    return out;
}

// Keep the newest `keep` timestamp folders under save_backups/. 0 = unlimited.
// Returns how many directories were removed.
inline size_t PruneBackupsIn(const fs::path& root, int keep)
{
    if (keep <= 0) return 0;
    std::lock_guard lk(TreeMutex());
    auto listed = ListBackupsIn(root);   // newest-first
    if ((int)listed.size() <= keep) return 0;
    size_t removed = 0;
    std::error_code ec;
    for (size_t i = (size_t)keep; i < listed.size(); i++)
    {
        fs::remove_all(listed[i], ec);
        if (!ec) removed++;
        ec.clear();
    }
    return removed;
}

}   // namespace nand_backup
