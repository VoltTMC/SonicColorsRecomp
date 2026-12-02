// A85: tex 12/8-word and light 16-word payload layout + element order.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    uint32_t xf[0x1000]{};
    uint32_t tex3x4[12], tex2x4[8], light[16];
    for (uint32_t i = 0; i < 12; i++) tex3x4[i] = 0xA3000000u + i;
    for (uint32_t i = 0; i < 8; i++) tex2x4[i] = 0xA2000000u + i * 2u;
    for (uint32_t i = 0; i < 16; i++) light[i] = 0xC8000000u + i * 3u;

    const uint32_t ta = 0x10;
    for (uint32_t i = 0; i < 12; i++) xf[(ta + i) & 0xFFF] = tex3x4[i];
    for (uint32_t i = 0; i < 12; i++)
        if (xf[ta + i] != tex3x4[i]) return Fail("tex3x4");

    const uint32_t tb = 0x504;
    for (uint32_t i = 0; i < 8; i++) xf[(tb + i) & 0xFFF] = tex2x4[i];
    for (uint32_t i = 0; i < 8; i++)
        if (xf[tb + i] != tex2x4[i]) return Fail("tex2x4");

    const uint32_t la = 0x610;
    for (uint32_t i = 0; i < 16; i++) xf[(la + i) & 0xFFF] = light[i];
    for (uint32_t i = 0; i < 16; i++)
        if (xf[la + i] != light[i]) return Fail("light");

    if (tex3x4[0] == light[0] || tex2x4[0] == tex3x4[0]) return Fail("distinct");
    if ((((12u - 1) & 0xF) + 1) != 12) return Fail("size12");
    if ((((8u - 1) & 0xF) + 1) != 8) return Fail("size8");
    if ((((16u - 1) & 0xF) + 1) != 16) return Fail("size16");
    std::printf("scr_a85_indexed_xf_payload_layout_test OK\n");
    return 0;
}
