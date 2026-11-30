// A5q: XF dirty-range + slot-generation + no premature reuse model (host-only).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct XfRing
{
    static constexpr size_t kSlot = 0x1000 * sizeof(float);
    static constexpr size_t kPayload = 0x680 * sizeof(float);
    std::vector<uint8_t> buf;
    size_t pos = 0;
    uint8_t lastCpu[kSlot]{};
    size_t lastOff = 0;
    size_t lastBytes = 0;
    uint64_t lastGen = 0;
    bool uploaded = false;
    uint64_t uploads = 0, dedup = 0;

    XfRing() { buf.resize(kSlot * 64); }

    bool Upload(const float* src, size_t nbytes, uint64_t gen, uint32_t dirtyBegin, uint32_t dirtyEnd)
    {
        if (nbytes > kSlot) return false;
        if (uploaded && nbytes == lastBytes)
        {
            const bool rangeOk = dirtyEnd > dirtyBegin && dirtyEnd * sizeof(float) <= nbytes;
            if (rangeOk)
            {
                const size_t off = (size_t)dirtyBegin * sizeof(float);
                const size_t nb = (size_t)(dirtyEnd - dirtyBegin) * sizeof(float);
                if (std::memcmp((const uint8_t*)src + off, lastCpu + off, nb) == 0 &&
                    std::memcmp(src, lastCpu, nbytes) == 0)
                {
                    dedup++;
                    lastGen = gen;
                    return true; // reuse lastOff
                }
            }
            else if (std::memcmp(src, lastCpu, nbytes) == 0)
            {
                dedup++;
                lastGen = gen;
                return true;
            }
        }
        if (pos + kSlot > buf.size()) return false;
        std::memcpy(buf.data() + pos, src, nbytes);
        if (nbytes < kSlot) std::memset(buf.data() + pos + nbytes, 0, kSlot - nbytes);
        std::memcpy(lastCpu, src, nbytes);
        if (nbytes < kSlot) std::memset(lastCpu + nbytes, 0, kSlot - nbytes);
        lastOff = pos;
        lastBytes = nbytes;
        lastGen = gen;
        uploaded = true;
        pos += kSlot;
        uploads++;
        return true;
    }

    const uint8_t* SlotBytes() const { return buf.data() + lastOff; }
};

int main()
{
    XfRing ring;
    alignas(16) float a[0x680];
    alignas(16) float b[0x680];
    std::memset(a, 0, sizeof(a));
    std::memset(b, 0, sizeof(b));
    a[0] = 1.f;
    a[3] = 10.f; // translation X
    a[0x400] = 1.f;
    a[0x600 + 3] = 1.f; // light0 colour bits as float payload

    if (!ring.Upload(a, sizeof(a), 1, 0, 0x680)) return Fail("upload a");
    const size_t off1 = ring.lastOff;
    if (!ring.Upload(a, sizeof(a), 1, 0, 12)) return Fail("dedup identical");
    if (ring.dedup != 1 || ring.uploads != 1 || ring.lastOff != off1) return Fail("expected reuse");

    // Same dirty range bytes but different elsewhere → must upload (missed mark).
    std::memcpy(b, a, sizeof(a));
    b[100] = 2.f;
    if (!ring.Upload(b, sizeof(b), 2, 0, 12)) return Fail("upload dirty-miss");
    if (ring.uploads != 2 || ring.lastOff == off1) return Fail("must advance slot");
    if (ring.lastGen != 2) return Fail("gen");

    // Indexed pos then nrm mutation: prior slot must still hold a.
    if (std::memcmp(ring.buf.data() + off1, a, sizeof(a)) != 0) return Fail("prior slot clobbered");

    // Endian-stable light colour word survives as raw float bits.
    uint32_t lightWord = 0xFF804020u;
    float lw;
    std::memcpy(&lw, &lightWord, 4);
    b[0x600 + 3] = lw;
    if (!ring.Upload(b, sizeof(b), 3, 0x600, 0x610)) return Fail("light upload");
    uint32_t got;
    std::memcpy(&got, ring.SlotBytes() + (0x600 + 3) * 4, 4);
    if (got != lightWord) return Fail("light endian/bit identity");

    // Stride: slot size remains 16 KiB even for 0x680 payload.
    if (ring.lastOff % XfRing::kSlot != 0) return Fail("slot align");

    std::printf("scr_a5q_xf_state_correctness_test: ok\n");
    return 0;
}
