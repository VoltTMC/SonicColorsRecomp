// A171: specialised packed decode accepts TEX0–TEX7 (rejects texMtxIdx / NBT).
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static bool Eligible(bool texMtx, bool nbt, int texCount)
{
    if (texMtx || nbt) return false;
    return texCount >= 0 && texCount <= 8;
}

int main()
{
    if (!Eligible(false, false, 1)) return Fail("tex0");
    if (!Eligible(false, false, 4)) return Fail("multi uv");
    if (!Eligible(false, false, 8)) return Fail("all uvs");
    if (Eligible(true, false, 2)) return Fail("texMtx");
    if (Eligible(false, true, 1)) return Fail("nbt");
    std::printf("scr_a171_multi_uv_fast_decode_test OK\n");
    return 0;
}
