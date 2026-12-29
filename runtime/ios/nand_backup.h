#pragma once
// Save-tree backup/restore without linking IOS / platform (for unit tests and tooling).
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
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

// Backup folders are named by UTC time ("YYYYMMDD_HHMMSSZ"). Local time went backwards at a
// DST change or a time zone change, and the newest backups then sorted as the oldest: the
// prune deleted them and a restore offered an older one first.
inline std::string TimestampName()
{
    using clock = std::chrono::system_clock;
    auto t = clock::to_time_t(clock::now());
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    return std::format("{:04d}{:02d}{:02d}_{:02d}{:02d}{:02d}Z", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                       tm.tm_hour, tm.tm_min, tm.tm_sec);
}

// Days since 1970-01-01 of a proleptic Gregorian date (no time_t range limits).
inline int64_t DaysFromCivil(int64_t y, int64_t m, int64_t d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

// The local clock's current offset from UTC, in seconds. Used to place backups named in
// local time (older builds) among the UTC ones; off by the DST hour at most.
inline int64_t LocalUtcOffsetSeconds()
{
    auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm lt{}, gt{};
#ifdef _WIN32
    localtime_s(&lt, &t);
    gmtime_s(&gt, &t);
#else
    localtime_r(&t, &lt);
    gmtime_r(&t, &gt);
#endif
    auto secs = [](const std::tm& x) {
        return DaysFromCivil(x.tm_year + 1900, x.tm_mon + 1, x.tm_mday) * 86400 + x.tm_hour * 3600 +
               x.tm_min * 60 + x.tm_sec;
    };
    return secs(lt) - secs(gt);
}

// When a backup was made, from its folder name: "YYYYMMDD_HHMMSS" (local time, older
// builds) or "YYYYMMDD_HHMMSSZ" (UTC), either with an optional "_N" for a second backup in
// the same second. False for any other folder name.
inline bool BackupNameTime(const std::string& n, int64_t& utcSecs, int& seq)
{
    auto digits = [&](size_t at, size_t count, int& v) {
        if (at + count > n.size()) return false;
        v = 0;
        for (size_t i = at; i < at + count; i++)
        {
            if (n[i] < '0' || n[i] > '9') return false;
            v = v * 10 + (n[i] - '0');
        }
        return true;
    };
    int y, mo, d, h, mi, se;
    if (!digits(0, 4, y) || !digits(4, 2, mo) || !digits(6, 2, d) || n.size() < 15 || n[8] != '_' ||
        !digits(9, 2, h) || !digits(11, 2, mi) || !digits(13, 2, se))
        return false;
    if (mo < 1 || mo > 12 || d < 1 || d > 31) return false;
    size_t pos = 15;
    const bool utc = pos < n.size() && n[pos] == 'Z';
    if (utc) pos++;
    seq = 1;
    if (pos < n.size())
    {
        if (n[pos] != '_' || pos + 1 >= n.size() || n.size() - pos - 1 > 4 || !digits(pos + 1, n.size() - pos - 1, seq))
            return false;
    }
    utcSecs = DaysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se;
    if (!utc) utcSecs -= LocalUtcOffsetSeconds();
    return true;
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

// A restore copies into "<folder>.restoring" and moves the current folder to "<folder>.old"
// before swapping, so a failed copy never costs the current save.
constexpr const char* kRestoringSuffix = ".restoring";
constexpr const char* kOldSuffix = ".old";

// Cleans up after a restore cut off by a crash or power loss: half-copied folders go, and
// a save folder that had been moved aside comes back if nothing replaced it. Caller holds
// TreeMutex.
inline void RecoverInterruptedRestoreLocked(const fs::path& root)
{
    std::error_code ec;
    std::vector<fs::path> leftovers;
    for (const auto& e : fs::directory_iterator(root, ec))
    {
        if (ec) break;
        const fs::path name = e.path().filename();
        const fs::path ext = name.extension();
        if ((ext == kRestoringSuffix || ext == kOldSuffix) && IsSaveFolder(name.stem()))
            leftovers.push_back(e.path());
    }
    for (const fs::path& p : leftovers)
    {
        std::error_code rec;
        const fs::path folder = p.parent_path() / p.filename().stem();
        if (p.extension() == kOldSuffix && !fs::exists(folder, rec))
            fs::rename(p, folder, rec);
        else
            fs::remove_all(p, rec);
    }
}

inline void RecoverInterruptedRestore(const fs::path& root)
{
    std::lock_guard lk(TreeMutex());
    RecoverInterruptedRestoreLocked(root);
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
    RecoverInterruptedRestoreLocked(root);   // back up the real save, not a leftover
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
    RecoverInterruptedRestoreLocked(root);
    std::vector<fs::path> staged;   // root/<name>.restoring, one per folder in `from`
    auto dropStaged = [&] {
        std::error_code rec;
        for (const fs::path& p : staged) fs::remove_all(p, rec);
    };
    // 1. Copy the backup next to the save first. A failure here leaves the save untouched.
    for (const fs::path& d : from)
    {
        fs::path stage = root / d.filename();
        stage += kRestoringSuffix;
        std::error_code rec;
        fs::remove_all(stage, rec);
        staged.push_back(stage);
        if (!CopySaveTree(d, stage, ec))
        {
            error = "Restore copy failed: " + ec.message();
            dropStaged();
            return false;
        }
    }
    // 2. Move the current save folders aside.
    std::vector<fs::path> clear;
    for (const auto& e : fs::directory_iterator(root, ec))
    {
        if (ec) break;
        if (IsSaveFolder(e.path().filename())) clear.push_back(e.path());
    }
    std::vector<std::pair<fs::path, fs::path>> movedAside;   // (folder, folder.old)
    auto putBack = [&] {
        std::error_code rec;
        for (auto& [cur, old] : movedAside)
        {
            fs::remove_all(cur, rec);
            fs::rename(old, cur, rec);
        }
    };
    for (const fs::path& p : clear)
    {
        fs::path old = p;
        old += kOldSuffix;
        std::error_code rec;
        fs::remove_all(old, rec);
        fs::rename(p, old, ec);
        if (ec)
        {
            error = "Could not move the current save aside: " + ec.message();
            putBack();
            dropStaged();
            return false;
        }
        movedAside.push_back({ p, old });
    }
    // 3. Put the copies in place; on failure, go back to the save as it was.
    for (size_t i = 0; i < from.size(); i++)
    {
        fs::rename(staged[i], root / from[i].filename(), ec);
        if (ec)
        {
            error = "Could not put the restored save in place: " + ec.message();
            std::error_code rec;
            for (size_t j = 0; j < i; j++) fs::remove_all(root / from[j].filename(), rec);
            putBack();
            dropStaged();
            return false;
        }
    }
    // 4. Only now is the old save no longer needed.
    for (auto& [cur, old] : movedAside)
    {
        std::error_code rec;
        fs::remove_all(old, rec);
    }
    return true;
}

struct ListedBackup
{
    fs::path path;
    bool dated = false;   // the name is a backup time (see BackupNameTime)
};

// Newest first: dated folders by their time, then any other folders by name.
inline std::vector<ListedBackup> ListBackupsDetailed(const fs::path& root)
{
    struct Entry { ListedBackup b; int64_t secs = 0; int seq = 0; };
    std::vector<Entry> all;
    fs::path dir = root / "save_backups";
    std::error_code ec;
    if (!fs::exists(dir, ec)) return {};
    for (const auto& e : fs::directory_iterator(dir, ec))
    {
        if (ec) break;
        std::error_code dec;
        if (!e.is_directory(dec) || IsPartial(e.path())) continue;
        Entry x;
        x.b.path = e.path();
        x.b.dated = BackupNameTime(e.path().filename().string(), x.secs, x.seq);
        all.push_back(std::move(x));
    }
    std::sort(all.begin(), all.end(), [](const Entry& a, const Entry& b) {
        if (a.b.dated != b.b.dated) return a.b.dated;
        if (!a.b.dated) return a.b.path.filename() > b.b.path.filename();
        if (a.secs != b.secs) return a.secs > b.secs;
        return a.seq > b.seq;
    });
    std::vector<ListedBackup> out;
    for (auto& x : all) out.push_back(std::move(x.b));
    return out;
}

inline bool LatestBackupIn(const fs::path& root, fs::path& out)
{
    auto listed = ListBackupsDetailed(root);
    if (listed.empty()) return false;
    out = listed.front().path;
    return true;
}

// Newest-first list of save_backups/* directories.
inline std::vector<fs::path> ListBackupsIn(const fs::path& root)
{
    std::vector<fs::path> out;
    for (auto& b : ListBackupsDetailed(root)) out.push_back(std::move(b.path));
    return out;
}

// Keep the newest `keep` timestamp folders under save_backups/. 0 = unlimited.
// Returns how many directories were removed.
inline size_t PruneBackupsIn(const fs::path& root, int keep)
{
    if (keep <= 0) return 0;
    std::lock_guard lk(TreeMutex());
    // Only folders named by backup time are pruned; anything else there was put by hand.
    std::vector<fs::path> listed;
    for (auto& b : ListBackupsDetailed(root))
        if (b.dated) listed.push_back(std::move(b.path));   // newest-first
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
