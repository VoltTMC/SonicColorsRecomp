// A5q: EFB-copy generation / invalidate / deferred retire model (host-only).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct EfbEntry
{
    int viewId = 0;
    uint32_t w = 0, h = 0;
    uint64_t gen = 0;
    uint32_t lastValidFrame = 0;
    uint64_t ramHash = 0;
};

struct EfbCache
{
    std::unordered_map<uint32_t, EfbEntry> map;
    std::vector<int> retired;
    int nextView = 1;
    uint64_t gen = 1;

    int Insert(uint32_t addr, uint32_t w, uint32_t h, uint32_t frame, uint64_t ramHash)
    {
        auto it = map.find(addr);
        if (it != map.end() && it->second.viewId)
            retired.push_back(it->second.viewId);
        EfbEntry e;
        e.viewId = nextView++;
        e.w = w;
        e.h = h;
        e.gen = gen++;
        e.lastValidFrame = frame;
        e.ramHash = ramHash;
        map[addr] = e;
        return e.viewId;
    }

    bool Lookup(uint32_t addr, uint32_t frame, uint64_t liveRamHash, int& outView, uint32_t& outW,
                uint32_t& outH)
    {
        auto it = map.find(addr);
        if (it == map.end() || !it->second.viewId) return false;
        // Guest RAM overwrite invalidates EFB shadow (D3D/A4i parity).
        if (liveRamHash != 0 && it->second.ramHash != 0 && liveRamHash != it->second.ramHash)
            return false;
        if (frame < it->second.lastValidFrame) return false;
        outView = it->second.viewId;
        outW = it->second.w;
        outH = it->second.h;
        return true;
    }

    void Invalidate(uint32_t addr)
    {
        auto it = map.find(addr);
        if (it == map.end() || !it->second.viewId) return;
        retired.push_back(it->second.viewId);
        it->second = {};
    }

    void RetireAfterAllSlots()
    {
        // Models WaitAllFrameFences then destroy — retirement list drains once.
        retired.clear();
    }
};

int main()
{
    EfbCache c;
    const uint32_t ea = 0x80A00000u;
    const int v1 = c.Insert(ea, 640, 480, 10, 0x1111);
    int view = 0;
    uint32_t w = 0, h = 0;
    if (!c.Lookup(ea, 11, 0x1111, view, w, h) || view != v1 || w != 640) return Fail("lookup hit");
    if (c.Lookup(ea, 11, 0x2222, view, w, h)) return Fail("ram hash mismatch must miss");

    const int v2 = c.Insert(ea, 320, 240, 12, 0x3333); // half-scale replacement
    if (v2 == v1) return Fail("new view");
    if (c.retired.size() != 1 || c.retired[0] != v1) return Fail("retire old on replace");
    if (!c.Lookup(ea, 12, 0x3333, view, w, h) || view != v2 || w != 320) return Fail("half-scale");

    c.Invalidate(ea);
    if (c.Lookup(ea, 13, 0x3333, view, w, h)) return Fail("invalidate");
    if (c.retired.size() != 2) return Fail("invalidate retire");

    // Multi-slot: replacement while prior view still "in flight" stays in retired until drain.
    const int v3 = c.Insert(ea, 640, 480, 14, 0x4444);
    (void)v3;
    if (c.retired.empty()) return Fail("pending retire");
    c.RetireAfterAllSlots();
    if (!c.retired.empty()) return Fail("drain");

    std::printf("scr_a5q_efb_copy_correctness_test: ok\n");
    return 0;
}
