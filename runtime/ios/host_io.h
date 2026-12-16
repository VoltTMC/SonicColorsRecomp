#pragma once
// A6b — host-native file I/O helpers used under IOS/DI/disc HLE.
// Guest ABI and completion ordering stay in the HLE layers; this module only
// reduces seek/copy overhead for host-backed reads.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

struct HostIoStats
{
    uint64_t opens = 0;
    uint64_t closes = 0;
    uint64_t reads = 0;
    uint64_t bytesRequested = 0;
    uint64_t bytesReturned = 0;
    uint64_t seeks = 0;
    uint64_t sequentialHits = 0;   // contiguous offset streams (informational)
    uint64_t preadHits = 0;        // reads served by offset I/O (no FILE cursor)
    uint64_t cacheHits = 0;
    uint64_t cacheMisses = 0;
    uint64_t cacheEvictions = 0;
};

// Open (or reuse) a read-only host file with a large stdio buffer.
// Cache key is `key` (typically a stable path string). Returns nullptr on failure.
FILE* HostIo_OpenRead(const std::string& key, const std::filesystem::path& hostPath);

// Drop one OpenRead reference. The file stays cached until it is idle and the
// cache is over its cap. Required after every successful OpenRead.
void HostIo_Release(FILE* f);

// Close every cached file (call from Disc_Open / shutdown).
void HostIo_CloseAll();

// Read `length` bytes at absolute `offset` into `out`.
// Prefer OS offset-read (pread / ReadFile) so concurrent workers do not race the FILE cursor.
// Falls back to seek+fread under the caller's lock. Returns bytes actually read (may be short at EOF).
size_t HostIo_ReadAt(FILE* f, uint64_t offset, void* out, size_t length);

// Optional whole-file load (sized fread; not istreambuf_iterator).
bool HostIo_ReadWhole(const std::filesystem::path& path, std::vector<uint8_t>& out);

const HostIoStats& HostIo_Stats();
void HostIo_ResetStats();
void HostIo_DumpStats(const char* tag);

// Env:
//   SCR_A6B_IO_PROFILE=1     — enable counters
//   SCR_A6B_DISC_BUF_KB=N    — stdio buffer size in KiB (default 256, clamp 16..4096)
bool HostIo_ProfileEnabled();
