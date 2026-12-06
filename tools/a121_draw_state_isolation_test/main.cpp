// A121: alternating texmap sticky state stays isolated across slots and CBs.
#include <cstdint>
#include <cstdio>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

struct Slot
{
    uint64_t key = 0, hash = 0, view = 0;
    uint32_t samp = 0;
    bool valid = false;
};

struct State
{
    Slot s[8]{};
    void Clear()
    {
        for (auto& x : s) x = {};
    }
    uint64_t Bind(int i, uint64_t key, uint64_t hash, uint32_t samp, uint64_t view, uint64_t& hits,
                  uint64_t& miss)
    {
        if (s[i].valid && s[i].key == key && s[i].hash == hash && s[i].samp == samp && hash != 0)
        {
            hits++;
            return s[i].view;
        }
        miss++;
        s[i] = {key, hash, view, samp, true};
        return view;
    }
};

int main()
{
    State st;
    uint64_t hits = 0, miss = 0;
    Expect(st.Bind(0, 1, 10, 1, 100, hits, miss) == 100 && miss == 1, "a");
    Expect(st.Bind(1, 2, 20, 2, 200, hits, miss) == 200 && miss == 2, "b");
    Expect(st.Bind(0, 1, 10, 1, 100, hits, miss) == 100 && hits == 1, "a sticky");
    Expect(st.Bind(1, 2, 20, 2, 200, hits, miss) == 200 && hits == 2, "b sticky");
    // Switch slot0 texture while slot1 sticky remains.
    Expect(st.Bind(0, 3, 30, 1, 300, hits, miss) == 300 && miss == 3, "a replace");
    Expect(st.Bind(1, 2, 20, 2, 200, hits, miss) == 200 && hits == 3, "b still sticky");
    st.Clear();
    Expect(st.Bind(1, 2, 20, 2, 200, hits, miss) == 200 && miss == 4, "cb reset");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a121_draw_state_isolation_test OK\n");
    return 0;
}
