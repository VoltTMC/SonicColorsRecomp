// Unit test for save backup / restore (isolated temp tree; no game / IOS).
#include "../../runtime/ios/nand_backup.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                             \
            g_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

int main()
{
    fs::path tmp = fs::temp_directory_path() / "scr_nand_backup_test";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp / "title" / "00010000" / "534e4350" / "data", ec);
    {
        std::ofstream f(tmp / "title" / "00010000" / "534e4350" / "data" / "banner.bin");
        f << "save";
    }

    fs::path bak;
    std::string err;
    CHECK(nand_backup::BackupTree(tmp, bak, err));
    CHECK(fs::exists(bak / "title" / "00010000" / "534e4350" / "data" / "banner.bin"));
    CHECK(bak.string().find("save_backups") != std::string::npos);

    fs::remove_all(tmp / "title", ec);
    CHECK(!fs::exists(tmp / "title" / "00010000" / "534e4350" / "data" / "banner.bin", ec));
    CHECK(nand_backup::RestoreTree(tmp, bak, err));
    CHECK(fs::exists(tmp / "title" / "00010000" / "534e4350" / "data" / "banner.bin"));

    fs::path latest;
    CHECK(nand_backup::LatestBackupIn(tmp, latest));
    CHECK(latest == bak);

    // Second backup (newer name) — ListBackupsIn must be newest-first.
    {
        std::ofstream f(tmp / "title" / "00010000" / "534e4350" / "data" / "banner.bin");
        f << "save2";
    }
    // Ensure a distinct timestamp folder even if BackupTree runs in the same second.
    fs::path bak2 = tmp / "save_backups" / "99991231_235959";
    fs::create_directories(bak2 / "title" / "00010000" / "534e4350" / "data", ec);
    {
        std::ofstream f(bak2 / "title" / "00010000" / "534e4350" / "data" / "banner.bin");
        f << "newer";
    }
    auto listed = nand_backup::ListBackupsIn(tmp);
    CHECK(listed.size() >= 2);
    CHECK(listed.front().filename() == "99991231_235959");
    CHECK(nand_backup::LatestBackupIn(tmp, latest));
    CHECK(latest.filename() == "99991231_235959");

    fs::path empty = tmp / "empty_root";
    fs::create_directories(empty, ec);
    fs::path ignored;
    CHECK(!nand_backup::BackupTree(empty, ignored, err));

    // Prune keeps newest N; older folders are removed.
    {
        fs::path bak3 = tmp / "save_backups" / "20000101_000000";
        fs::create_directories(bak3 / "title", ec);
        {
            std::ofstream f(bak3 / "title" / "x.bin");
            f << "old";
        }
        CHECK(nand_backup::ListBackupsIn(tmp).size() >= 3);
        size_t pruned = nand_backup::PruneBackupsIn(tmp, 2);
        CHECK(pruned >= 1);
        auto kept = nand_backup::ListBackupsIn(tmp);
        CHECK(kept.size() == 2);
        CHECK(kept.front().filename() == "99991231_235959");
        CHECK(!fs::exists(bak3, ec));
    }

    // Only the save folders: music mods in the same root are neither backed up nor
    // deleted by a restore, and a save being written (*.tmp) is skipped.
    {
        fs::path root = tmp / "mixed_root";
        fs::create_directories(root / "title" / "data", ec);
        fs::create_directories(root / "music_mods" / "pack", ec);
        fs::create_directories(root / "tmp", ec);
        { std::ofstream f(root / "title" / "data" / "game.sav"); f << "v1"; }
        { std::ofstream f(root / "title" / "data" / "game.sav.tmp"); f << "half"; }
        { std::ofstream f(root / "music_mods" / "pack" / "big.adx"); f << "music"; }
        fs::path b;
        CHECK(nand_backup::BackupTree(root, b, err));
        CHECK(fs::exists(b / "title" / "data" / "game.sav"));
        CHECK(!fs::exists(b / "title" / "data" / "game.sav.tmp", ec));
        CHECK(!fs::exists(b / "music_mods", ec));
        CHECK(!fs::exists(b / "tmp", ec));

        { std::ofstream f(root / "title" / "data" / "game.sav"); f << "v2"; }
        // An old-style backup that also holds music must not bring it back.
        fs::create_directories(b / "music_mods" / "old", ec);
        CHECK(nand_backup::RestoreTree(root, b, err));
        std::ifstream in(root / "title" / "data" / "game.sav");
        std::string v;
        in >> v;
        CHECK(v == "v1");
        CHECK(fs::exists(root / "music_mods" / "pack" / "big.adx"));
        CHECK(!fs::exists(root / "music_mods" / "old", ec));

        // A root with only non-save folders has nothing to back up.
        fs::path onlyMusic = tmp / "only_music";
        fs::create_directories(onlyMusic / "music_mods", ec);
        CHECK(!nand_backup::BackupTree(onlyMusic, ignored, err));
    }

    // A backup cut off mid-copy (the process exits without shutdown) stays ".partial":
    // never listed, never restored, and removed by the next backup. Two backups in the
    // same second get separate folders.
    {
        fs::path root = tmp / "partial_root";
        fs::create_directories(root / "title", ec);
        { std::ofstream f(root / "title" / "a.sav"); f << "x"; }
        fs::path cut = root / "save_backups" / "29991231_235959.partial";
        fs::create_directories(cut / "title", ec);
        fs::path latest;
        CHECK(!nand_backup::LatestBackupIn(root, latest));
        CHECK(nand_backup::ListBackupsIn(root).empty());
        CHECK(!nand_backup::RestoreTree(root, cut, err));
        fs::path b1, b2;
        CHECK(nand_backup::BackupTree(root, b1, err));
        CHECK(nand_backup::BackupTree(root, b2, err));
        CHECK(!fs::exists(cut, ec));
        CHECK(b1 != b2);
        CHECK(fs::exists(b1 / "title" / "a.sav") && fs::exists(b2 / "title" / "a.sav"));
        CHECK(nand_backup::ListBackupsIn(root).size() == 2);
        CHECK(nand_backup::LatestBackupIn(root, latest) && latest == b2);
    }

    fs::remove_all(tmp, ec);
    if (g_fail)
    {
        fprintf(stderr, "nand_backup_test: %d failure(s)\n", g_fail);
        return 1;
    }
    puts("nand_backup_test OK");
    return 0;
}
