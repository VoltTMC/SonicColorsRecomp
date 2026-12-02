// A81: XF dirty-range reuse must full-confirm; sticky desc invalidates on upload.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

struct Xf
{
    float mem[64]{};
    uint32_t dirtyBegin = 0, dirtyEnd = 0;
    uint64_t gen = 0;
    uint64_t bindOff = 0;
};

struct Model
{
    Xf last{};
    uint64_t nextOff = 0;
    uint64_t uploads = 0;
    bool stickyValid = false;

    bool Upload(const Xf& src)
    {
        if (last.gen && src.dirtyEnd > src.dirtyBegin)
        {
            const size_t off = src.dirtyBegin * sizeof(float);
            const size_t n = (src.dirtyEnd - src.dirtyBegin) * sizeof(float);
            if (std::memcmp((const uint8_t*)src.mem + off, (const uint8_t*)last.mem + off, n) == 0 &&
                std::memcmp(src.mem, last.mem, sizeof(src.mem)) == 0)
                return true;
        }
        last = src;
        last.bindOff = nextOff;
        nextOff += 0x4000;
        uploads++;
        stickyValid = false;
        return false;
    }
};

int main()
{
    Model m;
    Xf a{};
    a.gen = 1;
    a.dirtyBegin = 0;
    a.dirtyEnd = 16;
    a.mem[4] = 2.0f;
    Expect(!m.Upload(a), "first upload");
    m.stickyValid = true;

    Xf same = a;
    same.gen = 2;
    Expect(m.Upload(same), "exact reuse");
    Expect(m.uploads == 1, "no upload on reuse");
    Expect(m.stickyValid, "sticky kept on xf reuse");

    Xf ch = a;
    ch.gen = 3;
    ch.mem[4] = 9.0f;
    Expect(!m.Upload(ch), "dirty change uploads");
    Expect(!m.stickyValid, "sticky cleared on xf upload");

    Xf narrow = ch;
    narrow.gen = 4;
    narrow.dirtyBegin = 0;
    narrow.dirtyEnd = 1;
    narrow.mem[20] = 1.0f;
    Expect(!m.Upload(narrow), "full confirm catches unmarked");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a81_xf_dirty_range_correctness_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a81_xf_dirty_range_correctness_test: ok\n");
    return 0;
}
