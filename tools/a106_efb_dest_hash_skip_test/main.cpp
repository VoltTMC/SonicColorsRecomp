// A106: EFB→tex dest-RAM Hash64 skip contracts vs A7m freshness.
#include "../../runtime/render/native_operations.h"

#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Mirrored from EfbDestHashSkipEnabled(): default ON unless env[0]=='0'.
static int ParseDestHashSkip(const char* e)
{
    return (e && e[0] == '0') ? 0 : 1;
}

int main()
{
    if (ParseDestHashSkip(nullptr) != 1) return Fail("skip default on");
    if (ParseDestHashSkip("") != 1) return Fail("skip empty on");
    if (ParseDestHashSkip("1") != 1) return Fail("skip 1");
    if (ParseDestHashSkip("0") != 0) return Fail("skip 0 restores hash");

    // Same-frame hit does not need a sealed fingerprint (A106 skip path).
    NativeEfbCopyLookup same{};
    same.destKey = 0x1000;
    same.gxFrame = 7;
    same.hasRamFingerprint = false;
    same.ramSize = 0;
    same.ramHash = 0;
    if (!NativeEfb_FreshnessHit(same, /*entryHashedFrame=*/7, 0, 0))
        return Fail("same-frame without fp must hit");

    // Cross-frame with entry ramSize==0 (skipped seal) must miss — safe.
    if (NativeEfb_FreshnessHit(same, /*entryHashedFrame=*/6, 0, 0))
        return Fail("cross-frame no entry fp must miss");

    // Bind-path skip (gxFrame==~0u) still hits without fingerprint.
    NativeEfbCopyLookup bind{};
    bind.destKey = 0x1000;
    bind.gxFrame = ~0u;
    if (!NativeEfb_FreshnessHit(bind, 1, 0, 0))
        return Fail("bind-path skip must hit");

    // Legacy fingerprint path (SCR_A106_EFB_DEST_HASH_SKIP=0) still matches.
    NativeEfbCopyLookup fp = same;
    fp.gxFrame = 10;
    fp.hasRamFingerprint = true;
    fp.ramSize = 256;
    fp.ramHash = 0xAABB;
    if (!NativeEfb_FreshnessHit(fp, 9, 0xAABB, 256))
        return Fail("cross-frame fp match");
    if (NativeEfb_FreshnessHit(fp, 9, 0xCCDD, 256))
        return Fail("cross-frame fp mismatch");

    // Distinct dest / size must not reuse prior result under freshness rules.
    NativeEfbCopyLookup other = fp;
    other.ramSize = 128;
    if (NativeEfb_FreshnessHit(other, 9, 0xAABB, 256))
        return Fail("size mismatch must not hit");

    std::printf("scr_a106_efb_dest_hash_skip_test OK\n");
    return 0;
}
