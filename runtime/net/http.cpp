#include "http.h"
#include "../log.h"
#include "../platform/http.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

bool Http_Get(const std::string& url, std::string& body, std::string& error, HttpProgress* progress)
{
    body.clear();
    return Http_Fetch(url, [&](const uint8_t* p, size_t n) { body.append((const char*)p, n); return true; }, error,
                      progress, kHttpMaxGet);
}

bool Http_Download(const std::string& url, const std::filesystem::path& file, std::string& error, HttpProgress* progress,
                   uint64_t maxBytes)
{
    if (_strnicmp(url.c_str(), "https://", 8) != 0)
    {
        error = "not an https address: " + url;
        return false;
    }
    std::filesystem::path part = file;
    part += ".part";
    FILE* f = _wfopen(part.c_str(), L"wb");
    if (!f)
    {
        error = "cannot create " + part.string();
        return false;
    }
    bool ok = Http_Fetch(url, [&](const uint8_t* p, size_t n) { return fwrite(p, 1, n, f) == n; }, error, progress,
                         maxBytes);
    ok = fclose(f) == 0 && ok;
    std::error_code ec;
    if (ok) std::filesystem::rename(part, file, ec);
    if (!ok || ec)
    {
        std::filesystem::remove(part, ec);
        if (ok) error = "cannot write " + file.string();
        return false;
    }
    return true;
}

bool Http_ParseContentRange(const std::string& value, uint64_t& first, uint64_t& last, uint64_t& total)
{
    size_t i = value.find_first_not_of(" \t");
    if (i == std::string::npos || _strnicmp(value.c_str() + i, "bytes ", 6) != 0) return false;
    unsigned long long a = 0, b = 0, t = 0;
    if (sscanf(value.c_str() + i + 6, " %llu-%llu/%llu", &a, &b, &t) != 3 || b < a || t <= b) return false;
    first = a;
    last = b;
    total = t;
    return true;
}

namespace
{
using Clock = std::chrono::steady_clock;
double Seconds(Clock::time_point since) { return std::chrono::duration<double>(Clock::now() - since).count(); }

std::string Host(const std::string& url) { return url.substr(0, url.find('/', 8)); }
}   // namespace

bool Http_DownloadParallel(const std::string& url, const std::filesystem::path& file, std::string& error,
                           HttpProgress* progress, uint64_t maxBytes, int connections)
{
    namespace fs = std::filesystem;
    if (_strnicmp(url.c_str(), "https://", 8) != 0)
    {
        error = "not an https address: " + url;
        return false;
    }
    HttpProgress own;
    HttpProgress& prog = progress ? *progress : own;
    const auto start = Clock::now();

    // the first part: the full size, whether the server sends parts, the address after redirects
    // (small: it is the one part on its own, before the other connections start)
    constexpr uint64_t kFirst = 64 << 10;
    HttpRange probe;
    probe.first = 0;
    probe.last = kFirst - 1;
    std::string head;
    bool probed = Http_Fetch(url, [&](const uint8_t* p, size_t n) { head.append((const char*)p, n); return true; },
                             error, &prog, maxBytes, &probe);
    if (prog.cancel) return false;
    if (!probed || head.size() != std::min(probe.total, kFirst))
    {
        LOG_INFO("http: {}: no parts of files ({}), one connection", Host(url), probed ? "short answer" : error);
        prog.done = 0;
        return Http_Download(url, file, error, progress, maxBytes);
    }
    const uint64_t total = probe.total;
    if (total > maxBytes)
    {
        error = std::format("{} is larger than {} MB", url, maxBytes >> 20);
        return false;
    }
    // the parts come from where the address led (GameBanana's /dl/ link: once, not per part)
    const std::string source = _strnicmp(probe.effectiveUrl.c_str(), "https://", 8) == 0 ? probe.effectiveUrl : url;
    prog.total = total;

    fs::path part = file;
    part += ".part";
    std::error_code ec;
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        f.write(head.data(), (std::streamsize)head.size());
        if (!f)
        {
            error = "cannot create " + part.string();
            return false;
        }
    }
    fs::resize_file(part, total, ec);
    if (ec)
    {
        error = std::format("cannot create {} ({})", part.string(), ec.message());
        fs::remove(part, ec);
        return false;
    }

    // the rest in pieces, several at once
    struct Piece
    {
        uint64_t first = 0, last = 0;
        int failures = 0, reconnects = 0;
    };
    // what a connection is loading (guarded by mutex). A connection with nothing left to do
    // takes over from the one that would finish last, so a slow or stalled connection does
    // not hold up the end of the download.
    struct Slot
    {
        bool busy = false;
        uint64_t first = 0, at = 0, last = 0;   // at: written or being written up to here
        int reconnects = 0;
        Clock::time_point since;
        HttpProgress* connection = nullptr;     // cancel: ends it, also while it waits for data
    };
    // about 8 pieces per connection; small files (most mods) still get several connections
    const uint64_t pieceSize =
        std::clamp<uint64_t>(total / ((uint64_t)std::max(connections, 1) * 8), 256ull << 10, 8ull << 20);
    constexpr uint64_t kMinSplit = 256ull << 10;
    constexpr double kWorthNewConnection = 3.0;   // seconds left: below this, let it finish
    constexpr int kMaxReconnects = 3;
    std::deque<Piece> todo;
    for (uint64_t at = head.size(); at < total; at += pieceSize) todo.push_back({ at, std::min(total, at + pieceSize) - 1 });
    const int workers = (int)std::min<size_t>((size_t)std::max(connections, 1), todo.size());
    std::mutex mutex;
    std::string failure;               // why a piece could not be had
    std::atomic<bool> stop{ false };   // a failure or cancel: every worker ends
    std::atomic<int> running{ workers };
    std::vector<std::unique_ptr<HttpProgress>> local;   // each connection's (cancel)
    std::vector<Slot> slots(workers);
    for (int i = 0; i < workers; i++)
    {
        local.push_back(std::make_unique<HttpProgress>());
        slots[i].connection = local.back().get();
    }
    const uint64_t doneBefore = prog.done;
    const auto piecesStart = Clock::now();
    // bytes per second of an average connection so far
    auto share = [&] { return (double)(prog.done - doneBefore) / std::max(Seconds(piecesStart), 1.0) / workers; };
    auto fail = [&](std::string why) {
        std::lock_guard lk(mutex);
        if (failure.empty()) failure = std::move(why);
        stop = true;
    };
    // under mutex: the next piece, or false when there is none now
    auto next = [&](Piece& pc) {
        if (todo.empty())
        {
            Slot* worst = nullptr;
            double worstLeft = kWorthNewConnection, worstSpeed = 0;
            for (auto& sl : slots)
            {
                double t = Seconds(sl.since);
                if (!sl.busy || sl.at > sl.last || t < 2) continue;   // done, or its speed not known yet
                double speed = (double)(sl.at - sl.first) / t;
                double left = (double)(sl.last + 1 - sl.at) / std::max(speed, 1.0);
                if (left > worstLeft)
                {
                    worstLeft = left;
                    worst = &sl;
                    worstSpeed = speed;
                }
            }
            if (!worst) return false;
            uint64_t from, left = worst->last + 1 - worst->at;
            int reconnects = worst->reconnects;
            if (worstSpeed < share() / 3 && reconnects < kMaxReconnects)
            {
                from = worst->at;   // much slower than the others: all of the rest, on a new connection
                reconnects++;
                worst->connection->cancel = true;
            }
            else if (left >= kMinSplit)
                from = worst->at + left / 2;   // half each
            else
                return false;
            todo.push_back({ from, worst->last, 0, reconnects });
            worst->last = from - 1;
        }
        pc = todo.front();
        todo.pop_front();
        return true;
    };
    auto work = [&](int w) {
        struct Done { std::atomic<int>& n; ~Done() { n--; } } done{ running };
        Slot& slot = slots[w];
        std::fstream f(part, std::ios::in | std::ios::out | std::ios::binary);
        if (!f) return fail("cannot write " + part.string());
        for (;;)
        {
            Piece pc;
            {
                std::unique_lock lk(mutex);
                if (stop) break;
                if (!next(pc))
                {
                    // nothing to take now: wait while others load (their pieces may fail or slow down)
                    bool others = std::any_of(slots.begin(), slots.end(), [](const Slot& s) { return s.busy; });
                    lk.unlock();
                    if (!others) break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    continue;
                }
                slot.busy = true;
                slot.first = slot.at = pc.first;
                slot.last = pc.last;
                slot.reconnects = pc.reconnects;
                slot.since = Clock::now();
                slot.connection->cancel = false;
            }
            HttpRange r;
            r.first = pc.first;
            r.last = pc.last;
            uint64_t at = pc.first;
            bool slow = false, writeFailed = false;
            std::string err;
            Http_Fetch(
                source,
                [&](const uint8_t* p, size_t n) {
                    uint64_t take, end;
                    {
                        std::lock_guard lk(mutex);
                        if (stop || at > slot.last) return false;
                        end = slot.last + 1;   // less once another connection took over the rest
                        take = std::min<uint64_t>(n, end - at);
                        slot.at = at + take;   // a connection taking over starts after this
                    }
                    f.seekp((std::streamoff)at);
                    f.write((const char*)p, (std::streamsize)take);
                    if (!f)
                    {
                        writeFailed = true;
                        return false;
                    }
                    at += take;
                    prog.done += take;
                    if (take < n) return false;   // the rest is another connection's
                    // connections to the file servers differ a lot in speed: one much slower
                    // than the others is replaced by a new one
                    double s = Seconds(slot.since);
                    if (pc.reconnects < kMaxReconnects && s > 3)
                    {
                        double speed = (double)(at - pc.first) / s;
                        slow = speed < share() / 3 && (double)(end - at) / std::max(speed, 1.0) > kWorthNewConnection;
                    }
                    return !slow;
                },
                err, slot.connection, maxBytes, &r);
            std::unique_lock lk(mutex);
            slot.busy = false;
            uint64_t last = slot.last;
            if (at > last) continue;   // the piece (or what was left of it to this one) is complete
            if (stop) break;
            if (writeFailed)
            {
                lk.unlock();
                return fail("cannot write " + part.string());
            }
            Piece rest{ at, last, pc.failures + (slow ? 0 : 1), pc.reconnects + (slow ? 1 : 0) };
            if (rest.failures > 4)
            {
                lk.unlock();
                return fail(err.empty() ? std::format("{} ended a part early", Host(source)) : err);
            }
            todo.push_front(rest);
            if (!slow)
            {
                lk.unlock();
                LOG_WARN("http: part {}-{} of {}: {}; trying again", at, last, Host(source), err);
                for (int i = 0; i < rest.failures * 10 && !stop; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
        f.flush();
        if (!f) fail("cannot write " + part.string());
    };
    std::vector<std::thread> threads;
    for (int i = 0; i < workers; i++) threads.emplace_back(work, i);
    while (running > 0)
    {
        if (prog.cancel) stop = true;
        if (stop)
            for (auto& l : local) l->cancel = true;   // also ends connections waiting for data
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    for (auto& t : threads) t.join();

    if (prog.cancel || !failure.empty() || !todo.empty())
    {
        error = prog.cancel ? "canceled" : !failure.empty() ? failure : "the download stopped early";
        fs::remove(part, ec);
        return false;
    }
    fs::rename(part, file, ec);
    if (ec)
    {
        error = "cannot write " + file.string();
        fs::remove(part, ec);
        return false;
    }
    double s = Seconds(start);
    LOG_INFO("http: {:.1f} MB from {} in {:.1f} s ({:.2f} MB/s, {} connections)", (double)total / 1e6, Host(source), s,
             (double)total / 1e6 / std::max(s, 0.001), std::max(workers, 1));
    return true;
}
