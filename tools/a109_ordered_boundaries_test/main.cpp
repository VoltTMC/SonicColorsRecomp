// A109: ordered seal/execute boundaries — Sync Record→Execute; guest-visible waits.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

enum class Kind : uint8_t { Draw, Clear, EfbCopy, XfbPresent, XfWrite };

struct Cmd
{
    Kind k;
    uint32_t xfGen = 0;
    float xf0 = 0;
};

struct Engine
{
    std::vector<Cmd> sealed; // immutable after append
    std::vector<Cmd> execOrder;
    uint32_t xfGen = 1;
    float xf0 = 0;
    bool pendingGeom = false;
    uint32_t backpressure = 0;
    static constexpr uint32_t kMaxPending = 8;

    void SealDraw()
    {
        if (sealed.size() >= kMaxPending)
        {
            FlushExec(); // backpressure: execute, never discard
            backpressure++;
        }
        Cmd c{Kind::Draw, xfGen, xf0};
        sealed.push_back(c);
        pendingGeom = false;
    }
    void XfWrite(float v)
    {
        if (pendingGeom) SealDraw(); // Imm XF barrier — seal with old state
        xf0 = v;
        xfGen++;
    }
    void Clear()
    {
        if (pendingGeom) SealDraw();
        sealed.push_back({Kind::Clear, xfGen, xf0});
    }
    void EfbCopy()
    {
        if (pendingGeom) SealDraw();
        sealed.push_back({Kind::EfbCopy, xfGen, xf0});
        FlushExec(); // guest-visible EFB result — execute + complete
    }
    void XfbPresent()
    {
        if (pendingGeom) SealDraw();
        sealed.push_back({Kind::XfbPresent, xfGen, xf0});
        FlushExec(); // present boundary
    }
    void NoteGeom() { pendingGeom = true; }
    void FlushExec()
    {
        for (const Cmd& c : sealed)
            execOrder.push_back(c);
        sealed.clear();
    }
};

int main()
{
    // Draw → XF → Draw: A sealed under S0, B under S1, A before B.
    Engine e;
    e.xf0 = 1.0f;
    e.NoteGeom();
    e.XfWrite(2.0f); // seals A with xf0=1
    e.NoteGeom();
    e.SealDraw();    // B with xf0=2
    e.FlushExec();
    if (e.execOrder.size() != 2) return Fail("two draws");
    if (e.execOrder[0].xf0 != 1.0f || e.execOrder[1].xf0 != 2.0f) return Fail("S0 then S1");
    if (e.execOrder[0].xfGen >= e.execOrder[1].xfGen) return Fail("gen order");

    // Draw → clear → draw ordering.
    Engine e2;
    e2.NoteGeom();
    e2.SealDraw();
    e2.Clear();
    e2.NoteGeom();
    e2.SealDraw();
    e2.FlushExec();
    if (e2.execOrder.size() != 3) return Fail("draw clear draw");
    if (e2.execOrder[0].k != Kind::Draw || e2.execOrder[1].k != Kind::Clear ||
        e2.execOrder[2].k != Kind::Draw)
        return Fail("clear order");

    // EFB copy forces execution (guest-visible).
    Engine e3;
    e3.NoteGeom();
    e3.SealDraw();
    e3.EfbCopy();
    if (!e3.sealed.empty()) return Fail("efb must drain");
    if (e3.execOrder.size() != 2) return Fail("draw+efb exec");

    // XFB present boundary.
    Engine e4;
    e4.NoteGeom();
    e4.SealDraw();
    e4.XfbPresent();
    if (!e4.sealed.empty()) return Fail("xfb must drain");

    // Backpressure never discards.
    Engine e5;
    for (int i = 0; i < 20; i++)
    {
        e5.NoteGeom();
        e5.SealDraw();
    }
    e5.FlushExec();
    if (e5.execOrder.size() != 20) return Fail("no discard under backpressure");
    if (e5.backpressure == 0) return Fail("backpressure engaged");

    // A7r Sync: recording then immediate execute (model — no async).
    Engine sync;
    sync.NoteGeom();
    sync.SealDraw();
    sync.FlushExec(); // immediate
    if (sync.sealed.size() != 0 || sync.execOrder.size() != 1) return Fail("sync execute");

    std::printf("scr_a109_ordered_boundaries_test OK\n");
    return 0;
}
