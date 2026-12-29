#include "flush_track.h"

#include <algorithm>
#include <atomic>

// See flush_track.h. One epoch per 32-byte line of MEM1 (24 MiB) and MEM2 (64 MiB):
// 2.75 M lines. Lines start at 0 and the epoch at 1, so an untouched line never counts
// as touched. 64-bit epochs never wrap (a 32-bit one wrapped in hours at ~300 k
// advances a second, and a wrapped line looked older than the list it guards).
//
// Ordering. A reader (the GX thread) advances the epoch and then hashes a range. A
// writer (a guest flush, a device write) has already written its data, then stores the
// epoch into the line and re-reads the epoch with a read-modify-write, storing again
// until the two agree. Take the writer's last RMW and the reader's advance, both RMWs
// on s_epoch:
//   - writer's first: the reader's advance reads from it, so it synchronizes with the
//     writer and the reader's hash sees the written data. The hash is current.
//   - reader's first: the writer's RMW reads the advanced epoch (>= the reader's), so
//     the line ends up >= that epoch and the next check counts the range as touched.
// The next check itself runs after the guest wrote the GX command that uses the list,
// which the guest did after its flush; the FIFO's release/acquire makes the line
// store visible to that check.
namespace
{
constexpr uint32_t kMem1 = 0x01800000u;
constexpr uint32_t kMem2Base = 0x10000000u, kMem2 = 0x04000000u;
constexpr uint32_t kLines = (kMem1 + kMem2) / 32u;
std::atomic<uint64_t> s_line[kLines];   // zero-initialized static storage
// Newest epoch of any line in each 4 KiB page (128 lines). Range checks over large
// vertex arrays read the pages first and only look at the lines of a touched page.
constexpr uint32_t kPageShift = 7;
constexpr uint32_t kPages = kLines >> kPageShift;
std::atomic<uint64_t> s_page[kPages];
std::atomic<uint64_t> s_epoch{ 1 };

// Line index of a guest address (physical or any mirror), or kLines outside RAM.
inline uint32_t LineOf(uint32_t addr)
{
    const uint32_t phys = addr & 0x1FFFFFFFu;
    if (phys < kMem1) return phys >> 5;
    if (phys - kMem2Base < kMem2) return (kMem1 + (phys - kMem2Base)) >> 5;
    return kLines;
}

// Store the epoch into lines [first, last] until a read-modify-write of the epoch
// agrees with what was stored (see the ordering note above).
inline void StampLines(uint32_t first, uint32_t last)
{
    uint64_t e = s_epoch.load(std::memory_order_relaxed);
    for (;;)
    {
        for (uint32_t i = first; i <= last; i++) s_line[i].store(e, std::memory_order_relaxed);
        for (uint32_t pg = first >> kPageShift; pg <= (last >> kPageShift); pg++)
            s_page[pg].store(e, std::memory_order_relaxed);
        const uint64_t now = s_epoch.fetch_add(0, std::memory_order_acq_rel);
        if (now == e) return;
        e = now;
    }
}
}

void FlushTrack_OnFlush(uint32_t ea)
{
    const uint32_t i = LineOf(ea);
    if (i < kLines) StampLines(i, i);
}

void FlushTrack_MarkHostWrite(uint32_t addr, uint32_t len)
{
    if (!len) return;
    const uint32_t first = LineOf(addr), last = LineOf(addr + len - 1);
    if (first >= kLines || last >= kLines || last < first) return;
    StampLines(first, last);
}

uint64_t FlushTrack_Advance()
{
    return s_epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
}

bool FlushTrack_RangeTouchedSince(uint32_t physAddr, uint32_t size, uint64_t epoch)
{
    if (!size || !epoch) return true;
    const uint32_t first = LineOf(physAddr), last = LineOf(physAddr + size - 1);
    if (first >= kLines || last >= kLines || last < first) return true;   // unknown: say touched
    // A page holds the newest epoch of its lines (stored in the same loop), so an
    // untouched page proves all its lines untouched.
    for (uint32_t pg = first >> kPageShift; pg <= (last >> kPageShift); pg++)
    {
        if (s_page[pg].load(std::memory_order_acquire) < epoch) continue;
        const uint32_t lo = std::max(first, pg << kPageShift);
        const uint32_t hi = std::min(last, ((pg + 1) << kPageShift) - 1);
        for (uint32_t i = lo; i <= hi; i++)
            if (s_line[i].load(std::memory_order_acquire) >= epoch) return true;
    }
    return false;
}
