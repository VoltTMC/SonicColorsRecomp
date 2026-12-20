#pragma once
// A6d — bounded host I/O workers with guest-visible ordered completion.
// Workers never run guest code or touch GX. Completions are drained in
// submission-sequence order on the game/sched thread.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <new>
#include <utility>
#include <string>
#include <vector>

// Leaves new elements uninitialised: a read buffer is overwritten by the read, and
// zero-filling a multi-MB disc read first (twice, before) was wasted work.
template <typename T>
struct NoInitAllocator : std::allocator<T>
{
    template <typename U>
    struct rebind { using other = NoInitAllocator<U>; };
    NoInitAllocator() = default;
    template <typename U>
    NoInitAllocator(const NoInitAllocator<U>&) noexcept {}
    template <typename U>
    void construct(U* p) noexcept { ::new ((void*)p) U; }
    template <typename U, typename... A>
    void construct(U* p, A&&... a) { ::new ((void*)p) U(std::forward<A>(a)...); }
};
using AsyncIoBuffer = std::vector<uint8_t, NoInitAllocator<uint8_t>>;

struct AsyncIoStats
{
    uint64_t submitted = 0;
    uint64_t completed = 0;
    uint64_t cancelled = 0;
    uint64_t rejectedFull = 0;
    uint64_t bytesRead = 0;
    uint64_t readNs = 0;
    uint64_t hostCopyNs = 0;       // host→guest memcpy on delivery
    uint64_t peakOutstanding = 0;
    uint64_t peakQueue = 0;
    uint64_t outOfOrderReady = 0;  // finished ahead of seq head (held)
    uint64_t workers = 0;
};

enum class AsyncIoKind : uint8_t
{
    DiscPartition = 0,
    DiscRaw = 1,
    HostFile = 2,   // path + absolute host offset (tests / tooling)
};

struct AsyncIoJob
{
    uint64_t seq = 0;
    AsyncIoKind kind = AsyncIoKind::DiscPartition;
    uint64_t pos = 0;
    uint32_t len = 0;
    // Guest delivery (DI): filled by submitter; workers never write guest RAM.
    uint32_t guestOutAddr = 0;
    uint32_t replyAddr = 0;
    uint64_t readyTb = 0;
    std::string hostPath;           // HostFile only
    AsyncIoBuffer hostBuf;          // owned by request; filled by worker; only the
                                    // first bytesReturned bytes are defined
    uint32_t bytesReturned = 0;     // actual bytes read (may be < len at EOF)
    int result = 0;                 // 0 ok, <0 error
    bool cancel = false;
};

// Optional wake hook (game: Sched_WakeIdle + irq). Tests leave null.
void AsyncIo_SetWakeHook(void (*fn)());

// Start workers (idempotent). workers 0 → env SCR_A6D_DI_WORKERS (default 2); queueCap 0 → env/64.
void AsyncIo_Start(unsigned workers = 0, unsigned queueCap = 0);
void AsyncIo_Shutdown();

// Enqueue by value. Returns assigned seq (>0) or 0 if rejected (queue full / shutdown).
uint64_t AsyncIo_Submit(AsyncIoJob job);

// Cancel by seq (best-effort: may already be running/complete).
void AsyncIo_Cancel(uint64_t seq);

// Drain in-order completed jobs on the calling thread.
using AsyncIoDeliverFn = std::function<bool(AsyncIoJob&)>;
void AsyncIo_Poll(const AsyncIoDeliverFn& deliver);

size_t AsyncIo_Outstanding();
const AsyncIoStats& AsyncIo_Stats();
void AsyncIo_ResetStats();
void AsyncIo_DumpStats(const char* tag);
bool AsyncIo_ProfileEnabled();
void AsyncIo_AddHostCopyNs(uint64_t ns);
