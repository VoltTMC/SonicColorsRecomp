// A130: XF shadow dirty-patch model — GPU slot always from xfmem; lastCpu may patch.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct XfShadowModel
{
    static constexpr size_t kFloatN = 0x680;
    static constexpr size_t kSlotBytes = 16u * 1024u;
    static constexpr size_t kPayload = kFloatN * sizeof(float);

    std::vector<float> xfmem;
    std::vector<uint8_t> lastCpu;
    std::vector<uint8_t> ring;
    size_t ringPos = 0;
    bool uploaded = false;
    uint32_t lastBytes = 0;
    uint32_t dirtyBegin = 0;
    uint32_t dirtyEnd = 0;
    bool dirty = true;
    bool patchOpt = true;

    uint64_t uploads = 0;
    uint64_t shadowPatch = 0;
    uint64_t shadowFull = 0;
    uint64_t hostCopyBytes = 0;
    size_t lastOff = 0;

    explicit XfShadowModel(bool patch) : xfmem(kFloatN, 0.f), lastCpu(kSlotBytes, 0),
                                         ring(16u * 1024u * 1024u, 0), patchOpt(patch)
    {
    }

    void MarkDirty(uint32_t addr, uint32_t count)
    {
        dirty = true;
        uint32_t end = addr + count;
        if (end > kFloatN) end = (uint32_t)kFloatN;
        if (dirtyEnd == 0 && dirtyBegin == 0)
        {
            dirtyBegin = addr;
            dirtyEnd = end;
            return;
        }
        if (addr < dirtyBegin) dirtyBegin = addr;
        if (end > dirtyEnd) dirtyEnd = end;
    }

    void WriteRange(uint32_t addr, uint32_t count, float v)
    {
        for (uint32_t i = 0; i < count && addr + i < kFloatN; i++)
            xfmem[addr + i] = v;
        MarkDirty(addr, count);
    }

    bool Upload()
    {
        if (!dirty && uploaded) return true;
        const size_t n = kPayload;
        size_t off = (ringPos + kSlotBytes - 1) / kSlotBytes * kSlotBytes;
        if (off + kSlotBytes > ring.size()) return false;
        uint8_t* dst = ring.data() + off;
        std::memcpy(dst, xfmem.data(), n);
        hostCopyBytes += n;
        if (n < kSlotBytes) std::memset(dst + n, 0, kSlotBytes - n);

        const bool rangeOk = dirtyEnd > dirtyBegin && dirtyEnd <= kFloatN;
        const bool canPatch = patchOpt && rangeOk && uploaded && lastBytes == (uint32_t)n && n > 0;
        if (canPatch)
        {
            const size_t offB = (size_t)dirtyBegin * sizeof(float);
            const size_t nb = (size_t)(dirtyEnd - dirtyBegin) * sizeof(float);
            std::memcpy(lastCpu.data() + offB, (const uint8_t*)xfmem.data() + offB, nb);
            hostCopyBytes += nb;
            shadowPatch++;
        }
        else
        {
            std::memcpy(lastCpu.data(), xfmem.data(), n);
            hostCopyBytes += n;
            if (n < kSlotBytes) std::memset(lastCpu.data() + n, 0, kSlotBytes - n);
            shadowFull++;
        }
        lastOff = off;
        ringPos = off + kSlotBytes;
        lastBytes = (uint32_t)n;
        uploaded = true;
        uploads++;
        dirty = false;
        dirtyBegin = dirtyEnd = 0;
        return true;
    }

    bool SlotMatchesXf() const
    {
        return uploaded && std::memcmp(ring.data() + lastOff, xfmem.data(), kPayload) == 0;
    }

    bool ShadowMatchesXf() const
    {
        return uploaded && std::memcmp(lastCpu.data(), xfmem.data(), kPayload) == 0;
    }
};

int main()
{
    // 1. First upload always full-shadow.
    {
        XfShadowModel m(true);
        m.dirtyBegin = 0;
        m.dirtyEnd = (uint32_t)XfShadowModel::kFloatN;
        if (!m.Upload()) return Fail("initial");
        if (m.shadowFull != 1 || m.shadowPatch != 0) return Fail("initial full shadow");
        if (!m.SlotMatchesXf() || !m.ShadowMatchesXf()) return Fail("initial match");
    }

    // 2. Dirty-range change → patch shadow; GPU slot still matches xfmem.
    {
        XfShadowModel m(true);
        m.dirtyBegin = 0;
        m.dirtyEnd = (uint32_t)XfShadowModel::kFloatN;
        m.Upload();
        const uint64_t host0 = m.hostCopyBytes;
        m.WriteRange(16, 12, 3.5f);
        if (!m.Upload()) return Fail("patch upload");
        if (m.shadowPatch != 1) return Fail("expected shadow patch");
        if (m.shadowFull != 1) return Fail("only first was full");
        if (!m.SlotMatchesXf() || !m.ShadowMatchesXf()) return Fail("patch match");
        // Host volume: one full payload to dst + 12*4 shadow bytes (not second full).
        const uint64_t delta = m.hostCopyBytes - host0;
        const uint64_t expect = XfShadowModel::kPayload + 12u * sizeof(float);
        if (delta != expect) return Fail("patch host bytes");
    }

    // 3. Opt off → always full shadow.
    {
        XfShadowModel m(false);
        m.dirtyBegin = 0;
        m.dirtyEnd = (uint32_t)XfShadowModel::kFloatN;
        m.Upload();
        m.WriteRange(0, 4, 1.f);
        m.Upload();
        if (m.shadowPatch != 0) return Fail("opt-off must not patch");
        if (m.shadowFull != 2) return Fail("opt-off full twice");
        if (!m.SlotMatchesXf() || !m.ShadowMatchesXf()) return Fail("opt-off match");
    }

    // 4. Ambiguous 0/0 dirty → full shadow (safe).
    {
        XfShadowModel m(true);
        m.dirtyBegin = 0;
        m.dirtyEnd = (uint32_t)XfShadowModel::kFloatN;
        m.Upload();
        m.xfmem[50] = 7.f;
        m.dirty = true;
        m.dirtyBegin = 0;
        m.dirtyEnd = 0;
        if (!m.Upload()) return Fail("ambiguous");
        if (m.shadowFull != 2) return Fail("ambiguous full shadow");
        if (!m.SlotMatchesXf() || !m.ShadowMatchesXf()) return Fail("ambiguous match");
    }

    // 5. Prior slot preserved when second upload patches.
    {
        XfShadowModel m(true);
        m.dirtyBegin = 0;
        m.dirtyEnd = (uint32_t)XfShadowModel::kFloatN;
        m.Upload();
        const size_t off0 = m.lastOff;
        std::vector<uint8_t> snap(m.ring.begin() + (std::ptrdiff_t)off0,
                                  m.ring.begin() + (std::ptrdiff_t)off0 +
                                      (std::ptrdiff_t)XfShadowModel::kPayload);
        m.WriteRange(0, 12, 9.f);
        m.Upload();
        if (m.lastOff == off0) return Fail("new slot");
        if (std::memcmp(m.ring.data() + off0, snap.data(), snap.size()) != 0)
            return Fail("prior slot");
        if (!m.SlotMatchesXf()) return Fail("new slot contents");
    }

    // 6. Defaults-on parse contract for SCR_A130_XF_DIRTY_PATCH.
    auto parse = [](const char* e) { return (e && e[0] == '0') ? 0 : 1; };
    if (parse(nullptr) != 1) return Fail("default on");
    if (parse("0") != 0) return Fail("=0");
    if (parse("1") != 1) return Fail("=1");

    std::printf("scr_a130_xf_dirty_patch_test OK\n");
    return 0;
}
