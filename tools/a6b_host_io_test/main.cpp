// A6b: host-native disc/NAND I/O helpers — open/read/seek/EOF/partial/cache/pread.
#include "../../runtime/ios/host_io.h"
#include "../../runtime/ios/fs_atomic.h"

#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#ifdef _WIN32
#include <stdlib.h>
static void SetEnv(const char* k, const char* v)
{
    _putenv_s(k, v);
}
#else
static void SetEnv(const char* k, const char* v) { setenv(k, v, 1); }
#endif

namespace fs = std::filesystem;

void Log_Write(int, const std::string&) {}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static bool WriteRaw(const fs::path& p, const std::string& s)
{
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(s.data(), (std::streamsize)s.size());
    return (bool)f;
}

int main()
{
    SetEnv("SCR_A6B_IO_PROFILE", "1");
    SetEnv("SCR_A6B_DISC_BUF_KB", "64");

    const fs::path root = fs::temp_directory_path() / "scr_a6b_host_io_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);

    // Patterned payload for offset/partial checks.
    std::string payload(8192, '\0');
    for (size_t i = 0; i < payload.size(); i++)
        payload[i] = (char)(i & 0xff);
    const fs::path file = root / "blob.bin";
    if (!WriteRaw(file, payload)) return Fail("seed blob");

    HostIo_ResetStats();
    HostIo_CloseAll();

    FILE* f1 = HostIo_OpenRead(file.string(), file);
    if (!f1) return Fail("open");
    FILE* f2 = HostIo_OpenRead(file.string(), file);
    if (f1 != f2) return Fail("cache reuse");
    if (HostIo_Stats().cacheHits < 1) return Fail("cacheHits");

    std::vector<uint8_t> buf(256);
    size_t n = HostIo_ReadAt(f1, 100, buf.data(), 256);
    if (n != 256) return Fail("read mid");
    if (std::memcmp(buf.data(), payload.data() + 100, 256) != 0) return Fail("mid bytes");

    // Sequential follow-on
    n = HostIo_ReadAt(f1, 356, buf.data(), 128);
    if (n != 128) return Fail("seq read");
    if (std::memcmp(buf.data(), payload.data() + 356, 128) != 0) return Fail("seq bytes");
    if (HostIo_Stats().sequentialHits < 1) return Fail("sequentialHits");

    // Partial / EOF
    n = HostIo_ReadAt(f1, payload.size() - 16, buf.data(), 64);
    if (n != 16) return Fail("eof short read");
    if (std::memcmp(buf.data(), payload.data() + payload.size() - 16, 16) != 0) return Fail("eof bytes");

    // Beyond EOF
    n = HostIo_ReadAt(f1, payload.size() + 10, buf.data(), 32);
    if (n != 0) return Fail("past eof");

    // Large / whole
    std::vector<uint8_t> whole;
    if (!HostIo_ReadWhole(file, whole) || whole.size() != payload.size()) return Fail("readwhole size");
    if (std::memcmp(whole.data(), payload.data(), payload.size()) != 0) return Fail("readwhole bytes");

    // Missing file
    std::vector<uint8_t> miss;
    if (HostIo_ReadWhole(root / "nope.bin", miss)) return Fail("missing should fail");

    // Concurrent-ish independent opens (different keys)
    const fs::path fileB = root / "blob2.bin";
    if (!WriteRaw(fileB, "ABCDEFGH")) return Fail("seed b");
    FILE* fb = HostIo_OpenRead(fileB.string(), fileB);
    if (!fb) return Fail("open b");
    char tiny[8]{};
    if (HostIo_ReadAt(fb, 2, tiny, 4) != 4) return Fail("read b");
    if (std::memcmp(tiny, "CDEF", 4) != 0) return Fail("bytes b");

    // A held file must survive the cache passing 64 entries. Closing it while
    // another thread is in pread is a use-after-free.
    for (int i = 0; i < 70; i++)
    {
        const fs::path extra = root / ("extra" + std::to_string(i) + ".bin");
        if (!WriteRaw(extra, "xyz")) return Fail("seed extra");
        FILE* fx = HostIo_OpenRead(extra.string(), extra);
        if (!fx) return Fail("open extra");
        HostIo_Release(fx);
    }
    if (HostIo_ReadAt(f1, 100, buf.data(), 4) != 4) return Fail("held read after eviction");
    if (std::memcmp(buf.data(), payload.data() + 100, 4) != 0) return Fail("held bytes");

    HostIo_Release(f1);
    HostIo_Release(f2);
    HostIo_Release(fb);

    // NAND atomic still works (unchanged contract)
    const fs::path nand = root / "nand" / "save.bin";
    const std::string save = "SAVE_BYTES_OK";
    if (!Fs_WriteFileAtomic(nand, save.data(), save.size())) return Fail("nand atomic");
    std::string got;
    {
        std::ifstream in(nand, std::ios::binary);
        got.assign(std::istreambuf_iterator<char>(in), {});
    }
    if (got != save) return Fail("nand readback");

    if (HostIo_Stats().preadHits < 1 && HostIo_Stats().seeks < 1) return Fail("no reads counted");
    HostIo_DumpStats("test");
    HostIo_CloseAll();

    std::printf("scr_a6b_host_io_test: ok\n");
    return 0;
}
