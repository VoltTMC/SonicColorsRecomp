// /dev/fs and NAND file access, backed by a host directory.
#include "../config.h"
#include "ios.h"
#include "fs_atomic.h"
#include "nand_autosave.h"
#include "nand_backup.h"
#include "../kernel/memory.h"
#include "../gx/flush_track.h"
#include "../log.h"
#include "../region.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

static fs::path HostPath(const std::string& nandPath)
{
    std::string p = nandPath;
    while (!p.empty() && p[0] == '/') p.erase(0, 1);
    return fs::path(IOS_NandRoot()) / fs::path(std::u8string(p.begin(), p.end()));
}

// A NAND path stays under the NAND root: no "..", and no ':' or '\\', which on
// Windows make a drive or root-relative path that replaces the root when joined.
static bool ValidPath(const std::string& p)
{
    return !p.empty() && p[0] == '/' && p.find("..") == std::string::npos &&
           p.find_first_of(":\\") == std::string::npos;
}

// ------------------------------------------------------------------ file handle
class NandFile : public IOSDevice
{
public:
    NandFile(const std::string& path, uint32_t mode) : IOSDevice(path), m_mode(mode) {}

    bool Load(int32_t* err)
    {
        fs::path hp = HostPath(m_name);
        std::error_code ec;
        if (!fs::is_regular_file(hp, ec))
        {
            *err = FS_ENOENT;
            return false;
        }
        // Sized host read (A6b) — avoid istreambuf_iterator per-char overhead.
        std::error_code szEc;
        const auto sz = fs::file_size(hp, szEc);
        if (szEc) { *err = FS_ENOENT; return false; }
        std::ifstream f(hp, std::ios::binary);
        if (!f) { *err = FS_ENOENT; return false; }
        m_data.resize((size_t)sz);
        if (sz)
            f.read(reinterpret_cast<char*>(m_data.data()), (std::streamsize)sz);
        if (!f && !f.eof()) { *err = FS_ENOENT; return false; }
        return true;
    }

    IOSReply Close() override
    {
        // The fd is dropped after this returns, so a failed write cannot be
        // retried on the same handle. Tell the game the save did not land.
        if (!Flush()) return { -103 };
        return { IPC_SUCCESS };
    }

    IOSReply Read(uint32_t addr, uint32_t size) override
    {
        if (!(m_mode & 1)) return { FS_EACCES };
        uint32_t n = (uint32_t)std::min<size_t>(size, m_data.size() > m_pos ? m_data.size() - m_pos : 0);
        memcpy(PhysPtr(addr), m_data.data() + m_pos, n);
        FlushTrack_MarkHostWrite(addr, n);   // NAND read: no CPU flush
        m_pos += n;
        return { (int32_t)n, false, 2000 + n / 4 };
    }

    IOSReply Write(uint32_t addr, uint32_t size) override
    {
        if (!(m_mode & 2)) return { FS_EACCES };
        if (m_pos + size > m_data.size()) m_data.resize(m_pos + size);
        memcpy(m_data.data() + m_pos, PhysPtr(addr), size);
        m_pos += size;
        m_dirty = true;
        return { (int32_t)size, false, 4000 + size / 2 };
    }

    IOSReply Seek(int32_t off, uint32_t whence) override
    {
        int64_t np;
        switch (whence)
        {
        case 0: np = off; break;
        case 1: np = (int64_t)m_pos + off; break;
        case 2: np = (int64_t)m_data.size() + off; break;
        default: return { FS_EINVAL };
        }
        if (np < 0 || np > (int64_t)m_data.size()) return { FS_EINVAL };
        m_pos = (size_t)np;
        return { (int32_t)m_pos };
    }

    IOSReply Ioctl(const IOSRequest& r) override
    {
        if (r.ioctl == 11)   // GetFileStats
        {
            Write32(0x80000000 | r.outAddr, (uint32_t)m_data.size());
            Write32(0x80000000 | (r.outAddr + 4), (uint32_t)m_pos);
            return { IPC_SUCCESS };
        }
        return IOSDevice::Ioctl(r);
    }

private:
    bool Flush()
    {
        if (!m_dirty) return true;
        // write-then-rename so an interrupted save never leaves a truncated file.
        fs::path hp = HostPath(m_name);
        if (!Fs_WriteFileAtomic(hp, m_data.data(), m_data.size()))
            return false;
        m_dirty = false;
        NandAutosave_OnFlush();
        return true;
    }

    uint32_t m_mode;
    std::vector<uint8_t> m_data;
    size_t m_pos = 0;
    bool m_dirty = false;
};

std::shared_ptr<IOSDevice> MakeNandFile(const std::string& path, uint32_t mode, int32_t* err)
{
    if (!ValidPath(path)) { *err = FS_EINVAL; return nullptr; }
    auto f = std::make_shared<NandFile>(path, mode);
    if (!f->Load(err)) return nullptr;
    *err = IPC_SUCCESS;
    return f;
}

// ------------------------------------------------------------------ /dev/fs
class FSDevice : public IOSDevice
{
public:
    FSDevice() : IOSDevice("/dev/fs") {}

    IOSReply Ioctl(const IOSRequest& r) override
    {
        uint32_t in = 0x80000000 | r.inAddr;
        uint32_t out = 0x80000000 | r.outAddr;
        switch (r.ioctl)
        {
        case 0x02:   // GetStats
        {
            memset(PhysPtr(r.outAddr), 0, r.outSize);
            if (r.outSize >= 0x1C)
            {
                Write32(out + 0x00, 0x4000);   // cluster size
                Write32(out + 0x04, 0x5DEC);   // free clusters
                Write32(out + 0x08, 0x1DD4);   // used clusters
                Write32(out + 0x0C, 0x10);
                Write32(out + 0x10, 0x10);
                Write32(out + 0x14, 0x146B);   // free inodes
                Write32(out + 0x18, 0x0394);   // used inodes
            }
            return { IPC_SUCCESS };
        }
        case 0x03:   // CreateDir
        case 0x09:   // CreateFile
        {
            std::string path = ReadGuestString(r.inAddr + 6);
            if (!ValidPath(path)) return { FS_EINVAL };
            fs::path hp = HostPath(path);
            std::error_code ec;
            if (fs::exists(hp, ec)) return { FS_EEXIST };
            if (!fs::exists(hp.parent_path(), ec)) return { FS_ENOENT };
            if (r.ioctl == 0x03)
                fs::create_directory(hp, ec);
            else
                std::ofstream(hp, std::ios::binary);
            LOG_INFO("FS: create {} {}", r.ioctl == 3 ? "dir" : "file", path);
            return { IPC_SUCCESS };
        }
        case 0x05:   // SetAttr
            return { IPC_SUCCESS };
        case 0x06:   // GetAttr
        {
            std::string path = ReadGuestString(r.inAddr);
            if (!ValidPath(path)) return { FS_EINVAL };
            std::error_code ec;
            if (!fs::exists(HostPath(path), ec)) return { FS_ENOENT };
            if (r.outSize >= 0x4C)
            {
                memset(PhysPtr(r.outAddr), 0, 0x4C);
                Write32(out, 0x1000);                 // owner uid
                Write16(out + 4, 0x3031);             // gid ("01")
                strncpy_s((char*)PhysPtr(r.outAddr + 6), 64, path.c_str(), 63);
                Write8(out + 0x46, 3);                // owner rw
                Write8(out + 0x47, 3);                // group rw
                Write8(out + 0x48, 3);                // other rw
                Write8(out + 0x49, 0);
            }
            return { IPC_SUCCESS };
        }
        case 0x07:   // Delete
        {
            std::string path = ReadGuestString(r.inAddr);
            if (!ValidPath(path)) return { FS_EINVAL };
            std::error_code ec;
            fs::path hp = HostPath(path);
            if (!fs::exists(hp, ec)) return { FS_ENOENT };
            fs::remove_all(hp, ec);
            LOG_INFO("FS: delete {}", path);
            return { IPC_SUCCESS };
        }
        case 0x08:   // Rename
        {
            std::string from = ReadGuestString(r.inAddr);
            std::string to = ReadGuestString(r.inAddr + 64);
            if (!ValidPath(from) || !ValidPath(to)) return { FS_EINVAL };
            std::error_code ec;
            fs::path a = HostPath(from), b = HostPath(to);
            if (!fs::exists(a, ec)) return { FS_ENOENT };
            // A directory is never a rename target. remove_all here deleted the
            // tree, and deleting a file before the rename left neither name when
            // the rename failed.
            if (fs::is_directory(b, ec)) return { FS_EEXIST };
            // The old file is kept at a ".hold" name until the new one is in place. A hold
            // left by an earlier crash is not ours to delete: NAND_RecoverHolds puts it back
            // at startup if its file is missing, and otherwise leaves it. Pick a free name.
            bool held = false;
            fs::path hold;
            if (fs::exists(b, ec))
            {
                for (int n = 0; n < 100 && hold.empty(); n++)
                {
                    fs::path h = b;
                    h += n ? std::format(".hold{}", n) : std::string(".hold");
                    if (!fs::exists(h, ec)) hold = h;
                }
                if (hold.empty()) return { FS_EEXIST };
                fs::rename(b, hold, ec);
                if (ec) return { FS_EEXIST };
                held = true;
            }
            fs::rename(a, b, ec);
            if (ec)
            {
                std::error_code undo;
                if (held) fs::rename(hold, b, undo);
                LOG_INFO("FS: rename {} -> {} failed", from, to);
                return { FS_EINVAL };
            }
            if (held) fs::remove(hold, ec);
            LOG_INFO("FS: rename {} -> {}", from, to);
            return { IPC_SUCCESS };
        }
        case 0x0A:   // SetFileVersionControl
            return { IPC_SUCCESS };
        case 0x0D:   // Shutdown
            return { IPC_SUCCESS };
        default:
            return IOSDevice::Ioctl(r);
        }
    }

    IOSReply Ioctlv(const IOSRequest& r) override
    {
        switch (r.ioctl)
        {
        case 0x04:   // ReadDir
        {
            if (r.in.empty()) return { FS_EINVAL };
            std::string path = ReadGuestString(r.in[0].addr);
            if (!ValidPath(path)) return { FS_EINVAL };
            fs::path hp = HostPath(path);
            std::error_code ec;
            if (!fs::is_directory(hp, ec)) return { FS_ENOENT };
            std::vector<std::string> names;
            for (auto& e : fs::directory_iterator(hp, ec))
                names.push_back(e.path().filename().string());
            if (r.in.size() == 1 && r.io.size() == 1)
            {
                Write32(0x80000000 | r.io[0].addr, (uint32_t)names.size());
                return { IPC_SUCCESS };
            }
            // The listing form takes the path and the entry limit in, the names and
            // the count out. Any other shape would index past the vectors.
            if (r.in.size() < 2 || r.io.size() < 2) return { FS_EINVAL };
            uint32_t maxEntries = Read32(0x80000000 | r.in[1].addr);
            uint8_t* o = PhysPtr(r.io[0].addr);
            memset(o, 0, r.io[0].size);
            // ISFS directory entries are 13 bytes: 12 characters and a NUL.
            constexpr uint32_t kNameSlot = 13;
            uint32_t n = 0;
            for (auto& nm : names)
            {
                if (n >= maxEntries) break;
                if ((n + 1ull) * kNameSlot > r.io[0].size) break;
                uint8_t* dst = o + (size_t)n * kNameSlot;
                const size_t copy = std::min(nm.size(), (size_t)12);
                memcpy(dst, nm.data(), copy);
                n++;
            }
            Write32(0x80000000 | r.io[1].addr, n);
            return { IPC_SUCCESS };
        }
        case 0x0C:   // GetUsage
        {
            if (r.io.size() >= 2)
            {
                Write32(0x80000000 | r.io[0].addr, 4);   // clusters
                Write32(0x80000000 | r.io[1].addr, 4);   // inodes
            }
            return { IPC_SUCCESS };
        }
        default:
            return IOSDevice::Ioctlv(r);
        }
    }
};

std::shared_ptr<IOSDevice> MakeFSDevice() { return std::make_shared<FSDevice>(); }

// ------------------------------------------------------------------ system files
struct SCEntry { uint8_t type; std::string name; std::vector<uint8_t> data; };

static std::vector<uint8_t> BuildSysconf()
{
    std::vector<SCEntry> e;
    e.push_back({ 1, "BT.DINF", std::vector<uint8_t>(0x460 + 1) });
    e.push_back({ 1, "BT.CDIF", std::vector<uint8_t>(0x204 + 1) });
    e.push_back({ 5, "BT.SENS", { 0, 0, 0, 3 } });
    e.push_back({ 3, "BT.BAR", { 1 } });
    e.push_back({ 3, "BT.SPKV", { 0x58 } });
    e.push_back({ 3, "BT.MOT", { 1 } });
    std::vector<uint8_t> nick = { 0, 'R', 0, 'e', 0, 'c', 0, 'o', 0, 'm', 0, 'p' };
    nick.resize(22);
    nick[21] = 6;
    e.push_back({ 2, "IPL.NIK", nick });
    e.push_back({ 3, "IPL.LNG", { (uint8_t)g_config.language } });
    std::vector<uint8_t> sadr(0x1007 + 1);
    sadr[0] = Region_Current().country;   // a country of the release's region
    e.push_back({ 1, "IPL.SADR", sadr });
    std::vector<uint8_t> pc(0x49 + 1);
    pc[1] = 0x04; pc[2] = 0x14;
    e.push_back({ 2, "IPL.PC", pc });
    e.push_back({ 5, "IPL.CB", { 0, 0, 0, 0 } });
    e.push_back({ 3, "IPL.AR", { (uint8_t)(g_config.widescreen ? 1 : 0) } });
    e.push_back({ 3, "IPL.SSV", { 1 } });
    e.push_back({ 7, "IPL.CD", { 0 } });
    e.push_back({ 7, "IPL.CD2", { 0 } });
    e.push_back({ 7, "IPL.EULA", { 1 } });
    e.push_back({ 3, "IPL.UPT", { 2 } });
    e.push_back({ 3, "IPL.PGS", { 1 } });   // progressive scan
    e.push_back({ 3, "IPL.E60", { 1 } });   // EuRGB60
    e.push_back({ 3, "IPL.DH", { 0 } });
    e.push_back({ 5, "IPL.INC", { 0, 0, 0, 8 } });
    e.push_back({ 5, "IPL.FRC", { 0, 0, 0, 0x28 } });
    e.push_back({ 2, "IPL.IDL", { 0, 1 } });
    e.push_back({ 5, "NET.WCFG", { 0, 0, 0, 1 } });
    e.push_back({ 5, "NET.CTPC", std::vector<uint8_t>(4) });
    e.push_back({ 3, "WWW.RST", { 0 } });
    e.push_back({ 7, "MPLS.MOVIE", { 1 } });

    std::vector<uint8_t> buf = { 'S', 'C', 'v', '0' };
    auto put16 = [](std::vector<uint8_t>& b, uint16_t v) { b.push_back(v >> 8); b.push_back((uint8_t)v); };
    put16(buf, (uint16_t)e.size());
    size_t entriesBegin = buf.size() + 2 * (e.size() + 1);
    std::vector<uint8_t> ent;
    for (auto& it : e)
    {
        put16(buf, (uint16_t)(entriesBegin + ent.size()));
        ent.push_back((uint8_t)((it.type << 5) | (it.name.size() - 1)));
        ent.insert(ent.end(), it.name.begin(), it.name.end());
        if (it.type == 1) put16(ent, (uint16_t)(it.data.size() - 1));
        else if (it.type == 2) ent.push_back((uint8_t)(it.data.size() - 1));
        ent.insert(ent.end(), it.data.begin(), it.data.end());
    }
    put16(buf, (uint16_t)(entriesBegin + ent.size()));
    buf.insert(buf.end(), ent.begin(), ent.end());
    buf.resize(0x4000);
    memcpy(buf.data() + 0x4000 - 4, "SCed", 4);
    return buf;
}

std::vector<uint8_t> BuildSettingTxt()
{
    std::vector<uint8_t> out(0x100, 0);
    uint32_t key = 0x73B5DBFA;
    size_t pos = 0;
    auto line = [&](const std::string& s) {
        for (char c : s)
        {
            if (pos >= out.size()) return;
            out[pos++] = (uint8_t)(c ^ (key & 0xFF));
            key = (key >> 31) | (key << 1);
        }
    };
    // a console of the release's region
    const GameRelease& r = Region_Current();
    line(std::string("AREA=") + r.area + "\r\n");
    line(std::string("MODEL=") + r.model + "\r\n");
    line("DVD=0\r\n");
    line("MPCH=0x7FFE\r\n");
    line(std::string("CODE=") + r.code + "\r\n");
    line("SERNO=123456789\r\n");
    line(std::string("VIDEO=") + r.video + "\r\n");
    line(std::string("GAME=") + r.game + "\r\n");
    return out;
}

// A crash between Rename's two renames leaves the save only at "<file>.hold[N]". Put it
// back before the game looks for the file; one whose file exists is left alone.
static void NAND_RecoverHolds()
{
    const fs::path root(IOS_NandRoot());
    std::error_code ec;
    for (const auto& top : fs::directory_iterator(root, ec))
    {
        if (ec) break;
        const fs::path name = top.path().filename();
        std::error_code tec;
        if (!top.is_directory(tec) || (!nand_backup::IsSaveFolder(name) && name != "tmp")) continue;
        std::vector<fs::path> holds;
        for (auto it = fs::recursive_directory_iterator(top.path(), ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec))
        {
            const std::string fn = it->path().filename().string();
            const size_t at = fn.rfind(".hold");
            if (at == std::string::npos || at == 0) continue;
            const std::string tail = fn.substr(at + 5);
            if (!std::all_of(tail.begin(), tail.end(), [](char c) { return c >= '0' && c <= '9'; })) continue;
            holds.push_back(it->path());
        }
        ec.clear();
        for (const fs::path& h : holds)
        {
            const std::string fn = h.filename().string();
            const fs::path target = h.parent_path() / fn.substr(0, fn.rfind(".hold"));
            std::error_code rec;
            if (fs::exists(target, rec)) continue;
            fs::rename(h, target, rec);
            if (rec)
                LOG_WARN("NAND: cannot restore {} from {}: {}", target.string(), h.string(), rec.message());
            else
                LOG_INFO("NAND: restored {} left by an interrupted rename", target.string());
        }
    }
}

void NAND_InitSystemFiles()
{
    std::error_code ec;
    // An interrupted save restore (settings menu) or rename is undone before anything
    // below creates folders the game would then see as an empty save.
    nand_backup::RecoverInterruptedRestore(fs::path(IOS_NandRoot()));
    NAND_RecoverHolds();
    fs::create_directories(HostPath("/shared2/sys"), ec);
    fs::create_directories(HostPath(Region_TitleDataDir()), ec);
    fs::create_directories(HostPath("/title/00000001/00000002/data"), ec);
    fs::create_directories(HostPath("/tmp"), ec);
    fs::create_directories(HostPath("/meta"), ec);
    fs::create_directories(HostPath("/sys"), ec);
    fs::path sc = HostPath("/shared2/sys/SYSCONF");
    {
        // regenerated every boot so config.ini changes (language, aspect) apply
        auto b = BuildSysconf();
        std::ofstream out(sc, std::ios::binary);
        if (!out)
            LOG_ERROR("NAND: cannot write {}", sc.string());
        else
            out.write((const char*)b.data(), b.size());
    }
    fs::path st = HostPath("/title/00000001/00000002/data/setting.txt");
    if (!fs::exists(st, ec))
    {
        auto b = BuildSettingTxt();
        std::ofstream(st, std::ios::binary).write((const char*)b.data(), b.size());
    }
}
