#include "host_io.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace
{
std::mutex s_mu;
std::mutex s_statMu;
std::mutex s_seekMu;   // seek+fread fallback; pread/ReadFile do not take it
struct CachedRead
{
    FILE* f = nullptr;
    int refs = 0;   // OpenRead calls not yet released; eviction must not fclose these
};
std::map<std::string, CachedRead> s_files;
std::map<FILE*, void*> s_ownedBufs;
std::map<FILE*, uint64_t> s_nextOff;   // expected next offset for sequentialHits
HostIoStats s_stats;
std::atomic<bool> s_profile{ false };
std::atomic<bool> s_profileInited{ false };

size_t BufBytes()
{
    size_t kb = 256;
    if (const char* e = std::getenv("SCR_A6B_DISC_BUF_KB"))
    {
        char* end = nullptr;
        unsigned long v = std::strtoul(e, &end, 10);
        if (end != e && v >= 16 && v <= 4096) kb = (size_t)v;
    }
    return kb * 1024u;
}

void EnsureProfile()
{
    if (s_profileInited.load(std::memory_order_relaxed)) return;
    bool want = false;
    if (const char* e = std::getenv("SCR_A6B_IO_PROFILE"))
        want = e[0] && e[0] != '0';
    s_profile.store(want, std::memory_order_relaxed);
    s_profileInited.store(true, std::memory_order_relaxed);
}

void AttachBuffer(FILE* f)
{
    if (!f) return;
    const size_t n = BufBytes();
    void* buf = std::malloc(n);
    if (!buf) return;
    if (setvbuf(f, (char*)buf, _IOFBF, n) != 0)
    {
        std::free(buf);
        return;
    }
    s_ownedBufs[f] = buf;
}

void FreeBuffer(FILE* f)
{
    auto it = s_ownedBufs.find(f);
    if (it == s_ownedBufs.end()) return;
    std::free(it->second);
    s_ownedBufs.erase(it);
}

FILE* OpenHost(const std::filesystem::path& host)
{
    FILE* f = nullptr;
#ifdef _WIN32
    HANDLE h = CreateFileW(host.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return nullptr;
    int fd = _open_osfhandle((intptr_t)h, _O_RDONLY | _O_BINARY);
    if (fd < 0)
    {
        CloseHandle(h);
        return nullptr;
    }
    f = _fdopen(fd, "rb");
    if (!f) _close(fd);
#else
    f = fopen(host.c_str(), "rb");
#endif
    if (f) AttachBuffer(f);
    return f;
}

void NoteRead(FILE* f, uint64_t offset, size_t requested, size_t got, bool usedPread, bool usedSeek)
{
    std::lock_guard<std::mutex> lk(s_statMu);
    s_stats.reads++;
    s_stats.bytesRequested += requested;
    s_stats.bytesReturned += got;
    if (usedPread) s_stats.preadHits++;
    if (usedSeek) s_stats.seeks++;
    auto it = s_nextOff.find(f);
    if (it != s_nextOff.end() && it->second == offset) s_stats.sequentialHits++;
    s_nextOff[f] = offset + got;
}
}   // namespace

bool HostIo_ProfileEnabled()
{
    EnsureProfile();
    return s_profile.load(std::memory_order_relaxed);
}

FILE* HostIo_OpenRead(const std::string& key, const std::filesystem::path& hostPath)
{
    EnsureProfile();
    std::lock_guard<std::mutex> lk(s_mu);
    auto it = s_files.find(key);
    if (it != s_files.end() && it->second.f)
    {
        it->second.refs++;
        if (HostIo_ProfileEnabled())
        {
            std::lock_guard<std::mutex> sk(s_statMu);
            s_stats.cacheHits++;
        }
        return it->second.f;
    }
    if (HostIo_ProfileEnabled())
    {
        std::lock_guard<std::mutex> sk(s_statMu);
        s_stats.cacheMisses++;
    }
    if (s_files.size() > 64)
    {
        for (auto ev = s_files.begin(); ev != s_files.end();)
        {
            if (!ev->second.f || ev->second.refs > 0)
            {
                ++ev;
                continue;
            }
            {
                std::lock_guard<std::mutex> sk(s_statMu);
                s_nextOff.erase(ev->second.f);
            }
            FreeBuffer(ev->second.f);
            fclose(ev->second.f);
            if (HostIo_ProfileEnabled())
            {
                std::lock_guard<std::mutex> sk(s_statMu);
                s_stats.closes++;
            }
            ev = s_files.erase(ev);
        }
        if (HostIo_ProfileEnabled())
        {
            std::lock_guard<std::mutex> sk(s_statMu);
            s_stats.cacheEvictions++;
        }
    }
    FILE* f = OpenHost(hostPath);
    if (!f) return nullptr;
    s_files[key] = CachedRead{ f, 1 };
    if (f && HostIo_ProfileEnabled())
    {
        std::lock_guard<std::mutex> sk(s_statMu);
        s_stats.opens++;
    }
    return f;
}

void HostIo_CloseAll()
{
    std::lock_guard<std::mutex> lk(s_mu);
    for (auto& kv : s_files)
    {
        if (!kv.second.f) continue;
        s_nextOff.erase(kv.second.f);
        FreeBuffer(kv.second.f);
        fclose(kv.second.f);
        if (HostIo_ProfileEnabled()) s_stats.closes++;
    }
    s_files.clear();
}

void HostIo_Release(FILE* f)
{
    if (!f) return;
    std::lock_guard<std::mutex> lk(s_mu);
    for (auto& kv : s_files)
    {
        if (kv.second.f != f) continue;
        if (kv.second.refs > 0) kv.second.refs--;
        return;
    }
}

size_t HostIo_ReadAt(FILE* f, uint64_t offset, void* out, size_t length)
{
    EnsureProfile();
    if (!f || !out || length == 0) return 0;
    const bool prof = HostIo_ProfileEnabled();

#if defined(_WIN32)
    int fd = _fileno(f);
    if (fd >= 0)
    {
        HANDLE h = (HANDLE)_get_osfhandle(fd);
        if (h != INVALID_HANDLE_VALUE && h != (HANDLE)-1)
        {
            OVERLAPPED ov{};
            ov.Offset = (DWORD)(offset & 0xffffffffu);
            ov.OffsetHigh = (DWORD)(offset >> 32);
            DWORD got = 0;
            if (ReadFile(h, out, (DWORD)length, &got, &ov) || GetLastError() == ERROR_HANDLE_EOF)
            {
                if (prof) NoteRead(f, offset, length, got, true, false);
                return (size_t)got;
            }
        }
    }
#elif defined(__linux__) || defined(__APPLE__)
    int fd = fileno(f);
    if (fd >= 0)
    {
        ssize_t n = pread(fd, out, length, (off_t)offset);
        if (n >= 0)
        {
            if (prof) NoteRead(f, offset, length, (size_t)n, true, false);
            return (size_t)n;
        }
    }
#endif

    std::lock_guard<std::mutex> seekLk(s_seekMu);
#ifdef _WIN32
    if (_fseeki64(f, (int64_t)offset, SEEK_SET) != 0) return 0;
#else
    if (fseeko(f, (off_t)offset, SEEK_SET) != 0) return 0;
#endif
    size_t n = fread(out, 1, length, f);
    if (prof) NoteRead(f, offset, length, n, false, true);
    return n;
}

bool HostIo_ReadWhole(const std::filesystem::path& path, std::vector<uint8_t>& out)
{
    EnsureProfile();
    std::error_code ec;
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec) return false;
    FILE* f = nullptr;
#ifdef _WIN32
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
#else
    f = fopen(path.c_str(), "rb");
    if (!f) return false;
#endif
    out.resize((size_t)sz);
    size_t n = 0;
    if (sz) n = fread(out.data(), 1, (size_t)sz, f);
    fclose(f);
    if (n != (size_t)sz)
    {
        out.clear();
        return false;
    }
    if (HostIo_ProfileEnabled())
    {
        std::lock_guard<std::mutex> sk(s_statMu);
        s_stats.reads++;
        s_stats.bytesRequested += sz;
        s_stats.bytesReturned += n;
    }
    return true;
}

const HostIoStats& HostIo_Stats() { return s_stats; }

void HostIo_ResetStats()
{
    std::lock_guard<std::mutex> lk(s_mu);
    s_stats = {};
}

void HostIo_DumpStats(const char* tag)
{
    EnsureProfile();
    if (!HostIo_ProfileEnabled()) return;
    const HostIoStats s = s_stats;
    std::fprintf(stderr,
                 "[a6b-io%s%s] opens=%llu closes=%llu reads=%llu req=%llu ret=%llu seeks=%llu "
                 "seq=%llu pread=%llu cacheHit=%llu cacheMiss=%llu evict=%llu\n",
                 (tag && tag[0]) ? " " : "", (tag && tag[0]) ? tag : "",
                 (unsigned long long)s.opens, (unsigned long long)s.closes, (unsigned long long)s.reads,
                 (unsigned long long)s.bytesRequested, (unsigned long long)s.bytesReturned,
                 (unsigned long long)s.seeks, (unsigned long long)s.sequentialHits,
                 (unsigned long long)s.preadHits, (unsigned long long)s.cacheHits,
                 (unsigned long long)s.cacheMisses, (unsigned long long)s.cacheEvictions);
}
