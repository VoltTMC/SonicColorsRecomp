#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Models A124 safe present chain vs legacy wait-before-record ordering.
enum class Stage : uint8_t
{
    Idle,
    DrawSubmitted,
    PresentRecorded,
    DrawFenced,
    Presented
};

struct Model
{
    bool chain = true;
    bool async = false; // A4n async — not default
    Stage stage = Stage::Idle;
    uint32_t cpuDrawWaits = 0;
    uint32_t presentRecords = 0;
    uint32_t overlapRecords = 0; // present recorded before draw fence

    void FlushDraw()
    {
        stage = Stage::DrawSubmitted;
        if (!chain)
        {
            cpuDrawWaits++;
            stage = Stage::DrawFenced;
        }
    }

    void Present()
    {
        if (stage == Stage::Idle) return;
        if (chain && stage == Stage::DrawSubmitted)
        {
            // Record while GPU runs draw.
            presentRecords++;
            overlapRecords++;
            stage = Stage::PresentRecorded;
            if (!async)
            {
                cpuDrawWaits++; // safe join before acquire/submit
                stage = Stage::DrawFenced;
            }
        }
        else
        {
            presentRecords++;
        }
        stage = Stage::Presented;
    }
};

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a124 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a124=0");

    {
        Model m;
        m.chain = true;
        m.FlushDraw();
        m.Present();
        if (m.overlapRecords != 1) return Fail("safe chain overlaps record");
        if (m.cpuDrawWaits != 1) return Fail("safe chain still joins fence");
    }
    {
        Model m;
        m.chain = false;
        m.FlushDraw();
        m.Present();
        if (m.overlapRecords != 0) return Fail("legacy no overlap");
        if (m.cpuDrawWaits != 1) return Fail("legacy waits before record");
    }
    {
        Model m;
        m.chain = true;
        m.async = true;
        m.FlushDraw();
        m.Present();
        if (m.cpuDrawWaits != 0) return Fail("async skips CPU fence join");
        if (m.overlapRecords != 1) return Fail("async still overlaps");
    }

    std::printf("scr_a124_present_chain_test OK\n");
    return 0;
}
