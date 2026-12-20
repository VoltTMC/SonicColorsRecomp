#include "fs_atomic.h"
#include "../log.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace
{
namespace fs = std::filesystem;

// Writes `data` to `path` and makes it durable before returning: the rename that follows
// must never be able to land before the bytes do. Without the sync a power cut (a Steam
// Deck battery running out mid-save) could leave the save empty or old after the rename,
// depending on the filesystem.
bool WriteDurable(const fs::path& path, const void* data, size_t size, std::string& why)
{
#ifdef _WIN32
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        why = "open";
        return false;
    }
    const uint8_t* p = (const uint8_t*)data;
    size_t left = size;
    bool ok = true;
    while (ok && left)
    {
        DWORD n = 0;
        const DWORD chunk = (DWORD)std::min<size_t>(left, 1u << 30);
        ok = WriteFile(h, p, chunk, &n, nullptr) && n == chunk;
        p += n;
        left -= n;
    }
    if (!ok) why = "write";
    else if (!FlushFileBuffers(h))
    {
        why = "flush";
        ok = false;
    }
    CloseHandle(h);
    return ok;
#else
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
    {
        why = std::string("open: ") + std::strerror(errno);
        return false;
    }
    const uint8_t* p = (const uint8_t*)data;
    size_t left = size;
    while (left)
    {
        const ssize_t n = ::write(fd, p, left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0)
        {
            why = std::string("write: ") + std::strerror(errno);
            ::close(fd);
            return false;
        }
        p += n;
        left -= (size_t)n;
    }
    if (::fsync(fd) != 0)
    {
        why = std::string("fsync: ") + std::strerror(errno);
        ::close(fd);
        return false;
    }
    if (::close(fd) != 0)
    {
        why = std::string("close: ") + std::strerror(errno);
        return false;
    }
    return true;
#endif
}

// Makes the rename itself durable (the directory entry). Best effort: a failure here
// leaves the new file in place, only its durability is not guaranteed.
void SyncDir([[maybe_unused]] const fs::path& dir)
{
#ifndef _WIN32
    const int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
#endif
}

bool ReplaceFile(const fs::path& tmp, const fs::path& dest, std::string& why)
{
#ifdef _WIN32
    // WRITE_THROUGH: return only once the rename is on disk.
    if (MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    why = "error " + std::to_string(GetLastError());
    return false;
#else
    std::error_code ec;
    fs::rename(tmp, dest, ec);
    if (ec)
    {
        why = ec.message();
        return false;
    }
    SyncDir(dest.parent_path());
    return true;
#endif
}
}   // namespace

bool Fs_WriteFileAtomic(const std::filesystem::path& dest, const void* data, size_t size)
{
    fs::path tmp = dest;
    tmp += ".tmp";
    std::error_code ec;
    fs::create_directories(dest.parent_path(), ec);
    std::string why;
    if (!WriteDurable(tmp, data, size, why))
    {
        LOG_WARN("FS: failed to write {} ({})", tmp.string(), why);
        fs::remove(tmp, ec);
        return false;
    }
    if (!ReplaceFile(tmp, dest, why))
    {
        LOG_WARN("FS: failed to replace {}: {}", dest.string(), why);
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}
