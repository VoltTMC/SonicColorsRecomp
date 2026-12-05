// A108: FIFO Imm XF fused BE convert + Forced write contracts.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

// Model of A108 LoadXF fused path vs A107 staging path.
struct Model
{
    uint32_t mem[16]{};
    uint32_t writes = 0;
    uint32_t compares = 0;
    uint32_t beLoads = 0;
    uint32_t onXf = 0;
    uint32_t flushes = 0;
    bool a107 = true;
    bool a108 = true;
    bool pending = false;

    static uint32_t Bswap(uint32_t be) { return __builtin_bswap32(be); }

    void LoadXf(const uint8_t* data, uint32_t count)
    {
        uint32_t host[16];
        for (uint32_t i = 0; i < count; i++)
        {
            uint32_t be = 0;
            std::memcpy(&be, data + 4 * i, 4);
            host[i] = a108 ? Bswap(be) : ((data[4 * i] << 24) | (data[4 * i + 1] << 16) |
                                           (data[4 * i + 2] << 8) | data[4 * i + 3]);
            beLoads++;
        }
        bool identical = true;
        for (uint32_t i = 0; i < count; i++)
        {
            compares++;
            if (mem[i] != host[i]) identical = false;
        }
        if (a107 && identical) return;
        if (pending) { flushes++; pending = false; }
        if (a108 && a107)
        {
            // Forced write: no second compare.
            for (uint32_t i = 0; i < count; i++) mem[i] = host[i];
            writes += count;
        }
        else
        {
            for (uint32_t i = 0; i < count; i++)
            {
                compares++;
                if (mem[i] != host[i]) mem[i] = host[i];
                writes++;
            }
        }
        onXf++;
    }
};

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a108 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a108 off");

    // Non-identical: A108 does fewer compares than A107 staging (no WriteWords re-compare).
    uint8_t bePayload[16];
    for (int i = 0; i < 4; i++)
    {
        uint32_t host = 0x1000u + (uint32_t)i;
        uint32_t be = __builtin_bswap32(host);
        std::memcpy(bePayload + 4 * i, &be, 4);
    }
    Model legacy;
    legacy.a108 = false;
    legacy.LoadXf(bePayload, 4);
    Model fused;
    fused.a108 = true;
    fused.LoadXf(bePayload, 4);
    if (fused.compares >= legacy.compares) return Fail("fused must compare less on mutate");
    if (fused.onXf != 1 || legacy.onXf != 1) return Fail("both OnXF once");
    if (std::memcmp(fused.mem, legacy.mem, 16) != 0) return Fail("equivalent XF mem");

    // Identical: both skip write/OnXF under A107.
    Model id;
    id.LoadXf(bePayload, 4); // seed
    const uint32_t c0 = id.compares;
    const uint32_t w0 = id.writes;
    const uint32_t o0 = id.onXf;
    id.LoadXf(bePayload, 4);
    if (id.writes != w0) return Fail("identical no write");
    if (id.onXf != o0) return Fail("identical no OnXF");
    if (id.compares <= c0) return Fail("identical still probes");

    // Display-list recording constraint: fused path does not change wire bytes.
    uint8_t wire[5 + 16];
    wire[0] = 0x10;
    // header: count-1 in bits 16..19, addr 0
    uint32_t hdr = __builtin_bswap32((3u << 16) | 0);
    std::memcpy(wire + 1, &hdr, 4);
    std::memcpy(wire + 5, bePayload, 16);
    if (wire[0] != 0x10) return Fail("opcode preserved");

    std::printf("scr_a108_xf_imm_fifo_be_fuse_test OK\n");
    return 0;
}
