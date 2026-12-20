#include "disc.h"

#include <cstring>
#include "host_io.h"
#include "../audio/music_mod.h"
#include "movie_mod.h"
#include "../log.h"
#include "../perf.h"
#include "../mods/mods.h"
#include "../tas/tas.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mutex>
#include <vector>

struct Extent
{
    uint64_t offset;   // byte offset inside the decrypted partition
    uint64_t size;
    std::filesystem::path host;   // empty: the patched FST in memory (s_fst)
    std::string path;             // host file as text (open-file cache key, TAS file conditions)
};

static std::vector<Extent> s_extents;   // sorted by offset
static std::vector<uint8_t> s_fst;      // fst.bin with the mods' files patched in
static std::map<std::string, std::filesystem::path> s_modFiles;   // files/ path, lower case -> mod file
static std::map<std::string, std::filesystem::path> s_hostOverrides; // disc rel (any case) -> host file
static std::string s_dataDir;
static std::string s_rawPath;   // unencrypted disc area: disc/unencrypted.bin or the ISO
static uint8_t s_header[0x440];
static uint64_t s_partitionOffset = 0;
static std::mutex s_mutex;

static FILE* GetFile(const std::string& p, const std::filesystem::path& host)
{
    // Cached open + large stdio buffer; offset reads via HostIo_ReadAt (A6b).
    return HostIo_OpenRead(p, host);
}

static bool ReadWhole(const std::filesystem::path& p, std::vector<uint8_t>& out)
{
    return HostIo_ReadWhole(p, out);
}

static inline uint32_t BE32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

static void AddExtent(uint64_t off, uint64_t size, const std::filesystem::path& host, const std::string& path)
{
    if (size) s_extents.push_back({ off, size, host, path });
}

static void AddExtent(uint64_t off, uint64_t size, const std::string& path)
{
    AddExtent(off, size, std::filesystem::path(path), path);
}

static std::string Lower(std::string s)
{
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

static void PutBE32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

bool Disc_Open(const std::string& dataDir, const std::string& isoPath, const std::vector<ModInfo>& mods)
{
    s_extents.clear();
    s_modFiles.clear();
    HostIo_CloseAll();
    s_dataDir = dataDir;
    // the installer saves the unencrypted area, so the ISO is only needed for older
    // DolphinTool extractions
    s_rawPath = dataDir + "/disc/unencrypted.bin";
    if (!std::filesystem::exists(s_rawPath)) s_rawPath = isoPath;
    std::string sys = dataDir + "/sys/";
    std::vector<uint8_t> boot, fst;
    if (!ReadWhole(sys + "boot.bin", boot) || boot.size() < 0x440)
    {
        LOG_ERROR("cannot read {}boot.bin", sys);
        return false;
    }
    memcpy(s_header, boot.data(), 0x440);
    if (!ReadWhole(sys + "fst.bin", fst))
    {
        LOG_ERROR("cannot read fst.bin");
        return false;
    }
    uint64_t dolOff = (uint64_t)BE32(&boot[0x420]) << 2;
    uint64_t fstOff = (uint64_t)BE32(&boot[0x424]) << 2;
    AddExtent(0, 0x440, sys + "boot.bin");
    AddExtent(0x440, 0x2000, sys + "bi2.bin");
    {
        std::vector<uint8_t> apl;
        ReadWhole(sys + "apploader.img", apl);
        AddExtent(0x2440, apl.size(), sys + "apploader.img");
    }
    {
        std::vector<uint8_t> dol;
        ReadWhole(sys + "main.dol", dol);
        AddExtent(dolOff, dol.size(), sys + "main.dol");
    }
    AddExtent(fstOff, fst.size(), std::filesystem::path(), "fst");

    // Walk the FST
    struct FstFile { uint32_t entry; std::string rel; uint64_t offset; uint32_t size; };
    std::vector<FstFile> files;
    // fst.bin is checked against the install's file hashes, but a damaged or hand-edited
    // copy should fail with a message rather than read past the table.
    auto badFst = [&](const char* why) {
        LOG_ERROR("fst.bin is damaged ({}); verify or reinstall the game data", why);
        return false;
    };
    if (fst.size() < 12) return badFst("shorter than the root entry");
    uint32_t numEntries = BE32(&fst[8]);
    if (numEntries == 0 || (uint64_t)numEntries * 12 > fst.size()) return badFst("entry count past the end");
    const uint8_t* strings = fst.data() + (size_t)numEntries * 12;
    const size_t stringsSize = fst.size() - (size_t)numEntries * 12;
    std::vector<std::pair<uint32_t, std::string>> dirStack;   // (end index, path relative to files/)
    dirStack.push_back({ numEntries, "" });
    for (uint32_t i = 1; i < numEntries; i++)
    {
        while (dirStack.size() > 1 && i >= dirStack.back().first)
            dirStack.pop_back();
        const uint8_t* e = fst.data() + (size_t)i * 12;
        bool isDir = e[0] != 0;
        uint32_t nameOff = BE32(e) & 0xFFFFFF;
        if (nameOff >= stringsSize) return badFst("name offset past the end");
        const size_t nameLen = strnlen((const char*)strings + nameOff, stringsSize - nameOff);
        if (nameOff + nameLen >= stringsSize) return badFst("unterminated name");
        std::string name((const char*)strings + nameOff, nameLen);
        if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != std::string::npos)
            return badFst("invalid file name");
        std::string rel = dirStack.back().second.empty() ? name : dirStack.back().second + "/" + name;
        if (isDir)
        {
            const uint32_t end = BE32(e + 8);
            if (end <= i || end > dirStack.back().first) return badFst("directory end out of range");
            dirStack.push_back({ end, rel });
        }
        else
            files.push_back({ i, rel, (uint64_t)BE32(e + 4) << 2, BE32(e + 8) });
    }

    // Mods: a replaced file is read from the mod. A file that is not larger keeps its place
    // on the disc; a larger one moves behind everything else. The FST the game reads (from
    // the disc and the copy in MEM1, Disc_Fst) gets the new offsets and sizes, so the sizes
    // the game sees and its reads always match the mod's file.
    std::vector<std::string> paths;
    for (auto& f : files) paths.push_back(f.rel);
    std::map<std::string, ModOverride> overlay = Mods_BuildOverlay(mods, paths);
    // Host overrides (music-patched CPK, etc.) win over folder mods.
    for (auto& kv : s_hostOverrides)
    {
        std::error_code ec;
        const auto sz = std::filesystem::file_size(kv.second, ec);
        if (ec || sz == 0)
        {
            LOG_WARN("disc: host override missing/empty: {} → {}", kv.first, kv.second.string());
            continue;
        }
        // Match FST path case-insensitively
        for (auto& rel : paths)
        {
            if (Lower(rel) != Lower(kv.first)) continue;
            ModOverride mo;
            mo.host = kv.second;
            mo.size = (uint64_t)sz;
            mo.mod = SIZE_MAX;
            overlay[rel] = mo;
            LOG_INFO("disc: host override {} → {} ({} bytes)", rel, kv.second.string(), (uint64_t)sz);
            break;
        }
    }
    uint64_t end = 0;
    for (auto& x : s_extents) end = std::max(end, x.offset + x.size);
    for (auto& f : files) end = std::max(end, f.offset + f.size);
    auto align = [](uint64_t v) { return (v + 0x7FFF) & ~0x7FFFull; };
    end = align(end);
    for (auto& f : files)
    {
        auto o = overlay.find(f.rel);
        if (o == overlay.end())
        {
            AddExtent(f.offset, f.size, dataDir + "/files/" + f.rel);
            continue;
        }
        uint32_t size = (uint32_t)o->second.size;
        uint64_t off = f.offset;
        if (size > f.size)
        {
            off = end;
            end = align(end + size);
        }
        if ((off >> 2) > 0xFFFFFFFFull)
        {
            LOG_WARN("mods: no room for {} on the disc, using the original", f.rel);
            AddExtent(f.offset, f.size, dataDir + "/files/" + f.rel);
            continue;
        }
        auto u8 = o->second.host.u8string();
        AddExtent(off, size, o->second.host, std::string(u8.begin(), u8.end()));
        s_modFiles[Lower(f.rel)] = o->second.host;
        uint8_t* e = fst.data() + f.entry * 12;
        PutBE32(e + 4, (uint32_t)(off >> 2));
        PutBE32(e + 8, size);
    }
    s_fst = std::move(fst);
    std::sort(s_extents.begin(), s_extents.end(), [](const Extent& a, const Extent& b) { return a.offset < b.offset; });

    // Find the data partition offset (partition table at 0x40000)
    FILE* iso = nullptr;
    if (!fopen_s(&iso, s_rawPath.c_str(), "rb") && iso)
    {
        // The fallback can be a compressed image (RVZ/WBFS...) or a short file: its bytes
        // here are not a partition table. A real disc lists only a few partitions.
        constexpr uint32_t kMaxPartitions = 64;
        uint8_t pt[0x20]{};
        bool ok = _fseeki64(iso, 0x40000, SEEK_SET) == 0 && fread(pt, 1, sizeof(pt), iso) == sizeof(pt);
        const uint32_t count = ok ? BE32(pt) : 0;
        const uint64_t tableOff = (uint64_t)BE32(pt + 4) << 2;
        if (ok && count && count <= kMaxPartitions)
        {
            std::vector<uint8_t> tab((size_t)count * 8);
            if (_fseeki64(iso, (int64_t)tableOff, SEEK_SET) == 0 && fread(tab.data(), 1, tab.size(), iso) == tab.size())
            {
                for (uint32_t i = 0; i < count; i++)
                {
                    if (BE32(&tab[(size_t)i * 8 + 4]) == 0)
                        s_partitionOffset = (uint64_t)BE32(&tab[(size_t)i * 8]) << 2;
                }
            }
            else
                ok = false;
        }
        else
            ok = false;
        if (!ok)
            LOG_WARN("disc: {} has no readable partition table (not a plain ISO?)", s_rawPath);
        fclose(iso);
    }
    else
    {
        LOG_WARN("no disc/unencrypted.bin and ISO {} not available; raw disc reads will return zeros", isoPath);
    }
    LOG_INFO("disc: {} extents ({} from mods), game id {:.6}, data partition at {:x}", s_extents.size(), s_modFiles.size(),
             (const char*)s_header, s_partitionOffset);
    return true;
}

bool Disc_ReadPartition(uint64_t offset, uint32_t length, uint8_t* out)
{
    // A6d: resolve extents under lock, then HostIo_ReadAt without holding s_mutex so
    // multiple DI workers can overlap independent file reads (pread is thread-safe).
    struct Slice
    {
        bool isFst = false;
        uint64_t fstOff = 0;
        std::string path;
        std::filesystem::path host;
        uint64_t hostOff = 0;
        size_t outOff = 0;
        size_t n = 0;
        bool notifyOpen = false;
    };
    std::vector<Slice> slices;
    std::vector<uint8_t> fstSnap;
    // Bytes no file supplies (gaps between files, short reads) read as zero. Only those
    // are cleared, after the reads: clearing the whole buffer first wrote every byte of a
    // large load twice.
    size_t done = 0;   // out[0, done) is final
    auto fillTo = [&](size_t to) {
        if (to > done) memset(out + done, 0, to - done);
        done = std::max(done, to);
    };
    {
        std::lock_guard<std::mutex> lk(s_mutex);
        uint64_t end = offset + length;
        auto it = std::upper_bound(s_extents.begin(), s_extents.end(), offset,
                                   [](uint64_t v, const Extent& e) { return v < e.offset; });
        if (it != s_extents.begin()) --it;
        for (; it != s_extents.end() && it->offset < end; ++it)
        {
            uint64_t s = std::max(offset, it->offset);
            uint64_t e = std::min(end, it->offset + it->size);
            if (s >= e) continue;
            Slice sl;
            sl.outOff = (size_t)(s - offset);
            sl.n = (size_t)(e - s);
            if (it->host.empty())
            {
                sl.isFst = true;
                sl.fstOff = s - it->offset;
                slices.push_back(sl);
                continue;
            }
            sl.path = it->path;
            sl.host = it->host;
            sl.hostOff = s - it->offset;
            sl.notifyOpen = (s == it->offset);
            slices.push_back(std::move(sl));
        }
        if (slices.empty())
        {
            LOG_WARN("disc read {:x}+{:x} hits no file", offset, length);
            memset(out, 0, length);
            return true;
        }
        // Snapshot FST bytes needed while locked.
        for (auto& sl : slices)
        {
            if (!sl.isFst) continue;
            if (fstSnap.empty()) fstSnap = s_fst;
            break;
        }
    }

    bool any = false;
    for (auto& sl : slices)   // in disc order, not overlapping (sorted extents)
    {
        fillTo(sl.outOff);
        if (sl.isFst)
        {
            if (sl.fstOff + sl.n > fstSnap.size()) continue;
            memcpy(out + sl.outOff, fstSnap.data() + sl.fstOff, sl.n);
            done = std::max(done, sl.outOff + sl.n);
            any = true;
            continue;
        }
        if (sl.notifyOpen)
        {
            // Path hooks are best-effort; may run on DI worker threads.
            Tas_OnFileRead(sl.path);
            MusicMod_OnDiscPath(sl.path);
            MovieMod_OnDiscPath(sl.path);
            extern void A2gNat_OnDiscPathHint(const char*);
            A2gNat_OnDiscPathHint(sl.path.c_str());
        }
        FILE* f = GetFile(sl.path, sl.host);
        if (!f) continue;
        const size_t got = std::min(HostIo_ReadAt(f, sl.hostOff, out + sl.outOff, sl.n), sl.n);
        HostIo_Release(f);
        Perf_NoteDiscRead(sl.path.c_str(), got);
        done = std::max(done, sl.outOff + got);
        fillTo(sl.outOff + sl.n);   // a short read's tail
        if (sl.path.find("sonic2010_0.cpk") != std::string::npos)
            MusicMod_OnCpkHostRead(sl.path, sl.hostOff, (uint32_t)sl.n, out + sl.outOff);
        any = true;
    }
    fillTo(length);
    if (!any)
        LOG_WARN("disc read {:x}+{:x} produced no data", offset, length);
    return true;
}

bool Disc_ReadRaw(uint64_t offset, uint32_t length, uint8_t* out)
{
    FILE* f = nullptr;
    memset(out, 0, length);
    {
        std::lock_guard<std::mutex> lk(s_mutex);
        f = GetFile(s_rawPath, std::filesystem::path(s_rawPath));
    }
    if (!f) return false;
    HostIo_ReadAt(f, offset, out, length);
    HostIo_Release(f);
    return true;
}

const uint8_t* Disc_Header() { return s_header; }
const std::string& Disc_DataDir() { return s_dataDir; }
uint64_t Disc_PartitionOffset() { return s_partitionOffset; }
const std::vector<uint8_t>& Disc_Fst() { return s_fst; }

bool Disc_ReadFileByPath(const std::string& discPath, std::string& out)
{
    std::vector<uint8_t> v;
    auto mod = s_modFiles.find(Lower(discPath));
    if (!ReadWhole(mod != s_modFiles.end() ? mod->second : std::filesystem::path(s_dataDir + "/files/" + discPath), v))
        return false;
    out.assign((const char*)v.data(), v.size());
    return true;
}

void Disc_RegisterHostOverride(const std::string& discRelPath, const std::filesystem::path& hostPath)
{
    s_hostOverrides[Lower(discRelPath)] = hostPath;
    LOG_INFO("disc: registered host override {} → {}", discRelPath, hostPath.string());
}

void Disc_ClearHostOverrides()
{
    s_hostOverrides.clear();
}
