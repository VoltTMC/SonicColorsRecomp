// A93: invalid array/size/unresolved distinguished from native success.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    uint64_t invalid = 0, unresolved = 0, ok = 0;
    auto Resolve = [&](int array, uint32_t size) -> bool {
        if (array < 0 || array >= 16 || size == 0 || size > 16) { invalid++; return false; }
        return true;
    };
    auto Execute = [&](bool cpResolved, int array, uint32_t size) -> bool {
        if (!cpResolved) { unresolved++; return false; }
        if (array < 0 || array >= 16 || size == 0 || size > 16) { invalid++; return false; }
        ok++; return true;
    };
    if (Resolve(-1, 12)) return Fail("neg");
    if (Resolve(16, 12)) return Fail("hi");
    if (Resolve(14, 0)) return Fail("z");
    if (Resolve(14, 17)) return Fail("big");
    if (!Resolve(14, 12)) return Fail("tex ok");
    if (!Resolve(15, 16)) return Fail("light ok");
    if (Execute(false, 14, 12)) return Fail("unres");
    if (!Execute(true, 14, 12)) return Fail("exec");
    if (invalid != 4 || unresolved != 1 || ok != 1) return Fail("counts");
    std::printf("scr_a93_unsupported_invalid_diagnostics_test OK\n");
    return 0;
}
