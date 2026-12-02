#include <cstdint>
#include <cstdio>
#include <vector>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

// Two models: after CP bank switch, each typed idx must see its own base.
int main()
{
    uint32_t cp = 0x1000;
    uint32_t xf0 = 0, xf1 = 0;
    size_t decoded = 0;
    struct T { size_t after; uint32_t slot; uint32_t expectBase; };
    std::vector<T> typed = {{6, 0, 0x2000}, {12, 1, 0x3000}};
    struct F { int kind; uint32_t val; size_t n; }; // 0=cp,1=draw
    std::vector<F> fifo = {{0, 0x2000, 6}, {0, 0x3000, 6}, {1, 0, 8}};

    auto drain = [&]() {
        while (!typed.empty() && typed.front().after <= decoded)
        {
            T t = typed.front();
            typed.erase(typed.begin());
            uint32_t v = (cp == t.expectBase) ? (0xA0000000u + t.slot) : 0xDEADBEEFu;
            if (t.slot == 0) xf0 = v;
            else xf1 = v;
        }
    };
    while (!fifo.empty() || !typed.empty())
    {
        drain();
        if (fifo.empty()) break;
        F f = fifo.front();
        fifo.erase(fifo.begin());
        if (f.kind == 0) cp = f.val;
        decoded += f.n;
    }
    drain();
    if (xf0 != 0xA0000000u) return Fail("model0");
    if (xf1 != 0xA0000001u) return Fail("model1");
    std::printf("scr_a84_indexed_xf_command_order_test OK\n");
    return 0;
}
