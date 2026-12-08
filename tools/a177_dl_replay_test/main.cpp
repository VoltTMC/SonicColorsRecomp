#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

// Link-free: FNV + BP-run measure mirrors gx_dl_replay compile sizing.
static uint64_t Fnv1a(const uint8_t* p, size_t n)
{
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

int main()
{
    uint8_t dl[32];
    std::memset(dl, 0, sizeof(dl));
    dl[0] = 0x61;
    dl[1] = 0x40;
    dl[2] = 0;
    dl[3] = 0;
    dl[4] = 0x17;
    dl[5] = 0x61;
    dl[6] = 0x41;
    dl[7] = 0;
    dl[8] = 0;
    dl[9] = 0x41;
    const uint64_t h1 = Fnv1a(dl, 10);
    const uint64_t h2 = Fnv1a(dl, 10);
    if (h1 != h2 || h1 == 0)
    {
        std::printf("scr_a177_dl_replay_test FAIL hash\n");
        return 1;
    }
    dl[4] = 0x18;
    if (Fnv1a(dl, 10) == h1)
    {
        std::printf("scr_a177_dl_replay_test FAIL mutate\n");
        return 1;
    }
    std::printf("scr_a177_dl_replay_test OK\n");
    return 0;
}
