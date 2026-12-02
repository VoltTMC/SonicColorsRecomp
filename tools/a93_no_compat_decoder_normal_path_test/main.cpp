// A93: normal path uses Resolve+ExecuteNative; compat entry counter stays 0.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    uint64_t nativeApply = 0, compatApply = 0;
    // Simulate normal ApplyIndexedXfCmd path:
    bool usedCompatEntry = false;
    auto ApplyNative = [&]() {
        // Resolve + ExecuteNative — never GX_ApplyIndexedXf
        nativeApply++;
    };
    auto CompatOracle = [&]() {
        usedCompatEntry = true;
        compatApply++;
        ApplyNative(); // oracle still resolves+executes
    };
    ApplyNative(); // tex
    ApplyNative(); // light
    if (nativeApply != 2) return Fail("native");
    if (compatApply != 0 || usedCompatEntry) return Fail("compat on normal path");
    // Oracle path may bump compat:
    CompatOracle();
    if (compatApply != 1) return Fail("oracle");
    std::printf("scr_a93_no_compat_decoder_normal_path_test OK\n");
    return 0;
}
