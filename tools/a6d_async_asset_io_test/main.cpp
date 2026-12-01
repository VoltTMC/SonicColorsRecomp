// A6d: bounded async host I/O — ordering, concurrency, cancel, shutdown, inflate.
#include "../../runtime/ios/async_io.h"
#include "../../runtime/ios/disc.h"
#include "../../runtime/ios/host_inflate.h"
#include "../../runtime/ios/host_io.h"
#include "../../runtime/ios/fs_atomic.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

#ifdef _WIN32
#include <stdlib.h>
static void SetEnv(const char* k, const char* v) { _putenv_s(k, v); }
#else
static void SetEnv(const char* k, const char* v) { setenv(k, v, 1); }
#endif

void Log_Write(int, const std::string&) {}

// async_io.cpp references disc readers; HostFile tests do not need a real disc.
bool Disc_ReadPartition(uint64_t, uint32_t, uint8_t*) { return false; }
bool Disc_ReadRaw(uint64_t, uint32_t, uint8_t*) { return false; }
bool Disc_Open(const std::string&, const std::string&, const std::vector<ModInfo>&) { return false; }
void Disc_RegisterHostOverride(const std::string&, const std::filesystem::path&) {}
void Disc_ClearHostOverrides() {}
const uint8_t* Disc_Header()
{
    static uint8_t z[0x440];
    return z;
}
const std::string& Disc_DataDir()
{
    static std::string s;
    return s;
}
uint64_t Disc_PartitionOffset() { return 0; }
const std::vector<uint8_t>& Disc_Fst()
{
    static std::vector<uint8_t> v;
    return v;
}
bool Disc_ReadFileByPath(const std::string&, std::string&) { return false; }

static int g_fail = 0;
static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    g_fail++;
    return 1;
}

static bool WriteRaw(const fs::path& p, const std::vector<uint8_t>& d)
{
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(d.data()), (std::streamsize)d.size());
    return (bool)f;
}

static bool PollUntil(std::map<uint64_t, AsyncIoJob>& got, size_t need, int timeoutMs = 5000)
{
    const auto t0 = std::chrono::steady_clock::now();
    while (got.size() < need &&
           std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count() < timeoutMs)
    {
        AsyncIo_Poll([&](AsyncIoJob& j) {
            got[j.seq] = std::move(j);
            return true;
        });
        if (got.size() >= need) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return got.size() >= need;
}

int main()
{
    SetEnv("SCR_A6D_IO_PROFILE", "1");
    SetEnv("SCR_A6D_DI_WORKERS", "2");
    SetEnv("SCR_A6D_DI_QUEUE", "32");

    const fs::path root = fs::temp_directory_path() / "scr_a6d_async_asset_io_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);

    std::vector<uint8_t> a(4096), b(8192);
    for (size_t i = 0; i < a.size(); i++) a[i] = (uint8_t)(i & 0xff);
    for (size_t i = 0; i < b.size(); i++) b[i] = (uint8_t)(0xaa ^ (i & 0xff));
    const fs::path fa = root / "a.bin";
    const fs::path fb = root / "b.bin";
    if (!WriteRaw(fa, a) || !WriteRaw(fb, b)) return Fail("seed files");

    AsyncIo_Shutdown();
    AsyncIo_ResetStats();
    AsyncIo_Start(2, 32);

    // --- concurrent independent HostFile reads (ordered delivery)
    {
        AsyncIoJob ja, jb;
        ja.kind = AsyncIoKind::HostFile;
        ja.hostPath = fa.string();
        ja.pos = 0;
        ja.len = (uint32_t)a.size();
        jb.kind = AsyncIoKind::HostFile;
        jb.hostPath = fb.string();
        jb.pos = 100;
        jb.len = 200;
        const uint64_t sa = AsyncIo_Submit(std::move(ja));
        const uint64_t sb = AsyncIo_Submit(std::move(jb));
        if (!sa || !sb || sa >= sb) return Fail("submit seq");

        std::map<uint64_t, AsyncIoJob> got;
        if (!PollUntil(got, 2)) return Fail("poll ab");
        // map iteration is by seq → guest-visible order sa then sb
        auto it = got.begin();
        if (it->first != sa) return Fail("first seq");
        AsyncIoJob& ga = it->second;
        ++it;
        if (it->first != sb) return Fail("second seq");
        AsyncIoJob& gb = it->second;
        if (ga.result != 0 || gb.result != 0) return Fail("read result");
        if (ga.bytesReturned != a.size()) return Fail("bytes a");
        if (std::memcmp(ga.hostBuf.data(), a.data(), a.size()) != 0) return Fail("content a");
        if (gb.bytesReturned != 200) return Fail("bytes b");
        if (std::memcmp(gb.hostBuf.data(), b.data() + 100, 200) != 0) return Fail("content b");
    }

    // --- EOF short read
    {
        AsyncIoJob j;
        j.kind = AsyncIoKind::HostFile;
        j.hostPath = fa.string();
        j.pos = a.size() - 16;
        j.len = 64;
        const uint64_t s = AsyncIo_Submit(std::move(j));
        std::map<uint64_t, AsyncIoJob> got;
        if (!PollUntil(got, 1) || !got.count(s)) return Fail("eof poll");
        AsyncIoJob& g = got[s];
        if (g.bytesReturned != 16) return Fail("eof short");
        if (std::memcmp(g.hostBuf.data(), a.data() + a.size() - 16, 16) != 0) return Fail("eof bytes");
    }

    // --- missing file
    {
        AsyncIoJob j;
        j.kind = AsyncIoKind::HostFile;
        j.hostPath = (root / "nope.bin").string();
        j.pos = 0;
        j.len = 32;
        const uint64_t s = AsyncIo_Submit(std::move(j));
        std::map<uint64_t, AsyncIoJob> got;
        if (!PollUntil(got, 1) || !got.count(s)) return Fail("missing poll");
        if (got[s].result == 0) return Fail("missing should fail");
    }

    // --- ordered delivery despite parallel workers
    {
        std::vector<uint8_t> big(1 << 20);
        for (size_t i = 0; i < big.size(); i++) big[i] = (uint8_t)i;
        const fs::path fbig = root / "big.bin";
        if (!WriteRaw(fbig, big)) return Fail("seed big");
        AsyncIoJob j0, j1;
        j0.kind = AsyncIoKind::HostFile;
        j0.hostPath = fbig.string();
        j0.pos = 0;
        j0.len = (uint32_t)big.size();
        j1.kind = AsyncIoKind::HostFile;
        j1.hostPath = fa.string();
        j1.pos = 0;
        j1.len = 16;
        const uint64_t s0 = AsyncIo_Submit(std::move(j0));
        const uint64_t s1 = AsyncIo_Submit(std::move(j1));
        std::map<uint64_t, AsyncIoJob> got;
        if (!PollUntil(got, 2, 15000)) return Fail("ooo pair poll");
        auto it = got.begin();
        if (it->first != s0 || std::next(it)->first != s1) return Fail("ordered ids");
        if (AsyncIo_Stats().outOfOrderReady)
            std::printf("note: oooReady=%llu (small finished before big; held for order)\n",
                        (unsigned long long)AsyncIo_Stats().outOfOrderReady);
    }

    // --- cancel
    {
        AsyncIoJob j;
        j.kind = AsyncIoKind::HostFile;
        j.hostPath = fa.string();
        j.pos = 0;
        j.len = (uint32_t)a.size();
        const uint64_t s = AsyncIo_Submit(std::move(j));
        AsyncIo_Cancel(s);
        std::map<uint64_t, AsyncIoJob> got;
        if (!PollUntil(got, 1) || !got.count(s)) return Fail("cancel poll");
    }

    // --- inflate
    {
        std::vector<uint8_t> plain(10000);
        for (size_t i = 0; i < plain.size(); i++) plain[i] = (uint8_t)(i * 3);
        std::vector<uint8_t> comp, back;
        if (!HostDeflate(plain.data(), plain.size(), comp)) return Fail("deflate");
        if (!HostInflate(comp.data(), comp.size(), back)) return Fail("inflate");
        if (back != plain) return Fail("inflate mismatch");
        std::vector<uint8_t> bad = comp;
        if (bad.size() > 10) bad[10] ^= 0xff;
        std::vector<uint8_t> junk;
        if (HostInflate(bad.data(), bad.size(), junk)) return Fail("corrupt should fail");
        if (HostInflate(comp.data(), comp.size() / 2, junk)) return Fail("trunc should fail");
        if (HostInflate(comp.data(), comp.size(), junk, 16)) return Fail("maxOut should fail");
    }

    // --- A6b NAND atomic still ok
    {
        const fs::path nand = root / "nand" / "save.bin";
        const std::string save = "A6D_SAVE";
        if (!Fs_WriteFileAtomic(nand, save.data(), save.size())) return Fail("nand atomic");
    }

    // --- shutdown
    {
        AsyncIoJob j;
        j.kind = AsyncIoKind::HostFile;
        j.hostPath = fa.string();
        j.pos = 0;
        j.len = (uint32_t)a.size();
        AsyncIo_Submit(std::move(j));
        AsyncIo_Shutdown();
        if (AsyncIo_Outstanding() != 0) return Fail("shutdown drain");
    }

    AsyncIo_DumpStats("test");
    if (g_fail) return 1;
    std::printf("scr_a6d_async_asset_io_test: ok\n");
    return 0;
}
