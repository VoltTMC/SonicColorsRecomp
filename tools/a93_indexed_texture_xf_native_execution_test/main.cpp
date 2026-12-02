// A93: texture-matrix indexed command decode + native XF write ranges.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

struct Cmd {
    uint8_t op; int array; uint32_t index, size, xfAddr;
    uint32_t arrayBase, stride, guestEa; uint8_t cpResolved;
};
static Cmd MakeTex(uint16_t index, uint32_t texIdx, uint8_t type) {
    Cmd c{};
    c.op = 0x30; c.array = 14; c.index = index;
    c.size = (type == 1u) ? 8u : 12u;
    if (texIdx < 0x40u) c.xfAddr = (texIdx << 2) & 0xFFF;
    else c.xfAddr = (0x500u + ((texIdx - 0x40u) << 2)) & 0xFFF;
    return c;
}
static void Resolve(Cmd& c, uint32_t base, uint32_t stride) {
    c.arrayBase = base; c.stride = stride;
    c.guestEa = base + c.index * stride; c.cpResolved = 1;
}
static void NativeExec(const Cmd& c, const uint32_t* hostWords, uint32_t* native, uint32_t* mirror) {
    if (!c.cpResolved) return;
    for (uint32_t i = 0; i < c.size; i++) {
        const uint32_t a = (c.xfAddr + i) & 0xFFF;
        native[a] = hostWords[i];
        mirror[a] = hostWords[i];
    }
}
int main() {
    uint32_t native[0x1000]{}, mirror[0x1000]{};
    const uint32_t ids[] = {0, 1, 7, 0x3F, 0x40, 0x41, 0x48};
    for (uint32_t id : ids) {
        for (uint8_t type = 0; type < 2; type++) {
            Cmd c = MakeTex(3, id, type);
            Resolve(c, 0x10000u, (type == 1) ? 32u : 48u);
            if (c.array != 14 || c.op != 0x30) return Fail("tex bank");
            if (c.guestEa != 0x10000u + 3u * c.stride) return Fail("tex ea");
            uint32_t words[12];
            for (uint32_t i = 0; i < c.size; i++)
                words[i] = 0xA5000000u + id * 17u + i + type * 100u;
            NativeExec(c, words, native, mirror);
            for (uint32_t i = 0; i < c.size; i++) {
                if (native[(c.xfAddr + i) & 0xFFF] != words[i]) return Fail("native word");
                if (mirror[(c.xfAddr + i) & 0xFFF] != words[i]) return Fail("mirror");
            }
        }
    }
    if (MakeTex(0, 0, 0).xfAddr == MakeTex(0, 0x40, 0).xfAddr) return Fail("dtt overlap");
    std::printf("scr_a93_indexed_texture_xf_native_execution_test OK\n");
    return 0;
}
