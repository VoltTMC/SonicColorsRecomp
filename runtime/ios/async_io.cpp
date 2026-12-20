#include "async_io.h"
#include "disc.h"
#include "host_io.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
std::mutex s_mu;
std::condition_variable s_cvSubmit;
std::condition_variable s_cvSpace;
std::deque<AsyncIoJob> s_queue;
std::map<uint64_t, AsyncIoJob> s_ready;
std::atomic<uint64_t> s_nextSeq{ 1 };
uint64_t s_deliverNext = 1;
unsigned s_queueCap = 64;
unsigned s_workerCount = 0;
std::vector<std::thread> s_workers;
std::atomic<bool> s_running{ false };
std::atomic<bool> s_started{ false };
AsyncIoStats s_stats;
std::atomic<bool> s_prof{ false };
std::atomic<bool> s_profInited{ false };
std::mutex s_cancelMu;
std::map<uint64_t, bool> s_cancel;
void (*s_wake)() = nullptr;

void EnsureProf()
{
    if (s_profInited.load(std::memory_order_relaxed)) return;
    bool want = false;
    if (const char* e = std::getenv("SCR_A6D_IO_PROFILE"))
        want = e[0] && e[0] != '0';
    s_prof.store(want, std::memory_order_relaxed);
    s_profInited.store(true, std::memory_order_relaxed);
}

unsigned EnvWorkers()
{
    unsigned n = 2;
    if (const char* e = std::getenv("SCR_A6D_DI_WORKERS"))
    {
        char* end = nullptr;
        unsigned long v = std::strtoul(e, &end, 10);
        if (end != e) n = (unsigned)v;
    }
    if (n < 1) n = 1;
    if (n > 4) n = 4;
    return n;
}

unsigned EnvQueue()
{
    unsigned n = 64;
    if (const char* e = std::getenv("SCR_A6D_DI_QUEUE"))
    {
        char* end = nullptr;
        unsigned long v = std::strtoul(e, &end, 10);
        if (end != e) n = (unsigned)v;
    }
    if (n < 4) n = 4;
    if (n > 512) n = 512;
    return n;
}

bool IsCancelled(uint64_t seq)
{
    std::lock_guard lk(s_cancelMu);
    auto it = s_cancel.find(seq);
    return it != s_cancel.end() && it->second;
}

void Wake()
{
    if (s_wake) s_wake();
}

void RunJob(AsyncIoJob& j)
{
    EnsureProf();
    using clock = std::chrono::steady_clock;
    clock::time_point t0;
    if (AsyncIo_ProfileEnabled()) t0 = clock::now();

    if (IsCancelled(j.seq) || j.cancel)
    {
        j.result = -1;
        j.cancel = true;
        j.bytesReturned = 0;
        return;
    }

    j.hostBuf.resize(j.len);   // not zeroed (NoInitAllocator); delivery zeroes past bytesReturned
    j.bytesReturned = 0;
    bool ok = false;
    switch (j.kind)
    {
    case AsyncIoKind::DiscPartition:
        ok = Disc_ReadPartition(j.pos, j.len, j.hostBuf.data());
        if (ok) j.bytesReturned = j.len;
        break;
    case AsyncIoKind::DiscRaw:
        ok = Disc_ReadRaw(j.pos, j.len, j.hostBuf.data());
        if (ok) j.bytesReturned = j.len;
        break;
    case AsyncIoKind::HostFile:
    {
        FILE* f = HostIo_OpenRead(j.hostPath, std::filesystem::path(j.hostPath));
        if (f)
        {
            size_t n = HostIo_ReadAt(f, j.pos, j.hostBuf.data(), j.len);
            HostIo_Release(f);
            j.bytesReturned = (uint32_t)n;
            ok = true;   // short/EOF is not a hard error
        }
        break;
    }
    }
    j.result = ok ? 0 : -2;

    if (AsyncIo_ProfileEnabled())
    {
        auto ns = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        std::lock_guard lk(s_mu);
        s_stats.readNs += ns;
        s_stats.bytesRead += j.bytesReturned;
    }
}

void WorkerMain()
{
    for (;;)
    {
        AsyncIoJob job;
        {
            std::unique_lock lk(s_mu);
            s_cvSubmit.wait(lk, [] { return !s_running.load(std::memory_order_relaxed) || !s_queue.empty(); });
            if (!s_running.load(std::memory_order_relaxed) && s_queue.empty()) return;
            if (s_queue.empty()) continue;
            job = std::move(s_queue.front());
            s_queue.pop_front();
            s_cvSpace.notify_one();
        }
        RunJob(job);
        {
            std::lock_guard lk(s_mu);
            if (job.seq > s_deliverNext) s_stats.outOfOrderReady++;
            s_ready[job.seq] = std::move(job);
            s_stats.completed++;
        }
        Wake();
    }
}
}   // namespace

void AsyncIo_SetWakeHook(void (*fn)()) { s_wake = fn; }

bool AsyncIo_ProfileEnabled()
{
    EnsureProf();
    return s_prof.load(std::memory_order_relaxed);
}

void AsyncIo_Start(unsigned workers, unsigned queueCap)
{
    std::lock_guard lk(s_mu);
    if (s_started.load(std::memory_order_relaxed)) return;
    if (workers == 0) workers = EnvWorkers();
    if (queueCap == 0) queueCap = EnvQueue();
    if (workers < 1) workers = 1;
    if (workers > 4) workers = 4;
    s_queueCap = queueCap;
    s_workerCount = workers;
    s_running.store(true, std::memory_order_relaxed);
    s_deliverNext = 1;
    s_nextSeq.store(1, std::memory_order_relaxed);
    s_stats.workers = workers;
    s_workers.clear();
    s_workers.reserve(workers);
    for (unsigned i = 0; i < workers; i++)
        s_workers.emplace_back(WorkerMain);
    s_started.store(true, std::memory_order_relaxed);
}

void AsyncIo_Shutdown()
{
    {
        std::lock_guard lk(s_mu);
        if (!s_started.load(std::memory_order_relaxed)) return;
        s_running.store(false, std::memory_order_relaxed);
    }
    s_cvSubmit.notify_all();
    for (auto& t : s_workers)
        if (t.joinable()) t.join();
    s_workers.clear();
    {
        std::lock_guard lk(s_mu);
        s_queue.clear();
        s_ready.clear();
        s_started.store(false, std::memory_order_relaxed);
        s_deliverNext = 1;
        s_nextSeq.store(1, std::memory_order_relaxed);
    }
    std::lock_guard ck(s_cancelMu);
    s_cancel.clear();
}

uint64_t AsyncIo_Submit(AsyncIoJob job)
{
    AsyncIo_Start(0, 0);
    std::unique_lock lk(s_mu);
    if (!s_running.load(std::memory_order_relaxed))
    {
        s_stats.rejectedFull++;
        return 0;
    }
    if (s_queue.size() >= s_queueCap)
    {
        if (!s_cvSpace.wait_for(lk, std::chrono::milliseconds(50),
                                [] { return !s_running.load(std::memory_order_relaxed) || s_queue.size() < s_queueCap; }))
        {
            s_stats.rejectedFull++;
            return 0;
        }
        if (!s_running.load(std::memory_order_relaxed))
        {
            s_stats.rejectedFull++;
            return 0;
        }
    }
    const uint64_t seq = s_nextSeq.fetch_add(1, std::memory_order_relaxed);
    job.seq = seq;
    s_queue.push_back(std::move(job));
    s_stats.submitted++;
    if (s_queue.size() > s_stats.peakQueue) s_stats.peakQueue = s_queue.size();
    const size_t out = s_queue.size() + s_ready.size();
    if (out > s_stats.peakOutstanding) s_stats.peakOutstanding = out;
    lk.unlock();
    s_cvSubmit.notify_one();
    return seq;
}

void AsyncIo_Cancel(uint64_t seq)
{
    {
        std::lock_guard ck(s_cancelMu);
        s_cancel[seq] = true;
    }
    std::lock_guard lk(s_mu);
    for (auto& j : s_queue)
        if (j.seq == seq) j.cancel = true;
    auto it = s_ready.find(seq);
    if (it != s_ready.end())
    {
        it->second.cancel = true;
        it->second.result = -1;
    }
}

void AsyncIo_Poll(const AsyncIoDeliverFn& deliver)
{
    for (;;)
    {
        AsyncIoJob job;
        {
            std::lock_guard lk(s_mu);
            auto it = s_ready.find(s_deliverNext);
            if (it == s_ready.end()) return;
            job = std::move(it->second);
            s_ready.erase(it);
            s_deliverNext++;
        }
        if (job.cancel && AsyncIo_ProfileEnabled())
        {
            std::lock_guard lk(s_mu);
            s_stats.cancelled++;
        }
        if (!deliver(job))
        {
            std::lock_guard lk(s_mu);
            s_deliverNext--;
            s_ready[job.seq] = std::move(job);
            return;
        }
    }
}

size_t AsyncIo_Outstanding()
{
    std::lock_guard lk(s_mu);
    return s_queue.size() + s_ready.size();
}

const AsyncIoStats& AsyncIo_Stats() { return s_stats; }

void AsyncIo_ResetStats()
{
    std::lock_guard lk(s_mu);
    unsigned w = s_stats.workers;
    s_stats = {};
    s_stats.workers = w;
}

void AsyncIo_AddHostCopyNs(uint64_t ns)
{
    if (!ns) return;
    std::lock_guard lk(s_mu);
    s_stats.hostCopyNs += ns;
}

void AsyncIo_DumpStats(const char* tag)
{
    EnsureProf();
    if (!AsyncIo_ProfileEnabled()) return;
    const AsyncIoStats s = s_stats;
    std::fprintf(stderr,
                 "[a6d-io%s%s] workers=%llu sub=%llu done=%llu cancel=%llu reject=%llu bytes=%llu "
                 "readNs=%llu copyNs=%llu peakQ=%llu peakOut=%llu oooReady=%llu\n",
                 (tag && tag[0]) ? " " : "", (tag && tag[0]) ? tag : "",
                 (unsigned long long)s.workers, (unsigned long long)s.submitted,
                 (unsigned long long)s.completed, (unsigned long long)s.cancelled,
                 (unsigned long long)s.rejectedFull, (unsigned long long)s.bytesRead,
                 (unsigned long long)s.readNs, (unsigned long long)s.hostCopyNs,
                 (unsigned long long)s.peakQueue, (unsigned long long)s.peakOutstanding,
                 (unsigned long long)s.outOfOrderReady);
}
