#include <cstdio>
#include <cstdint>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    uint64_t gen = 0;
    auto mint = [&]() { return ++gen; };
    const uint64_t a = mint();
    const uint64_t b = mint();
    if (a == 0 || a == b) return Fail("mint");
    // Full sticky: key match + non-zero equal generations.
    const uint64_t stickyGen = a;
    const uint64_t batchGen = a;
    if (!(batchGen != 0 && batchGen == stickyGen)) return Fail("full sticky hit");
    if (b != 0 && b == stickyGen) return Fail("different gen must miss");
    std::printf("scr_a128_param_gen_sticky_test OK\n");
    return 0;
}
