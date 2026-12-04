// A100: Case A/B/C/D hint bits from stall dump.
#include "debug/a100_frame_progress.h"

#include <cstdio>
#include <cstdlib>
#include <string>

void Log_Open(const char*) {}
const std::string& Log_Path()
{
    static std::string p;
    return p;
}
void Log_Write(int, const std::string&) {}
void Log_MarkAbnormalExit(const char*) {}
bool Log_TakeAbnormalExit(std::string&) { return false; }
[[noreturn]] void Fatal(const std::string& s)
{
    std::fprintf(stderr, "fatal: %s\n", s.c_str());
    std::abort();
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Case C shape: wait enter without exit.
    A100_OnViRetrace(5, true);
    A100_OnViWaitEnter(true, false);
    A100_DumpStall(100);
    auto s = A100_Snapshot();
    if ((s.caseHints & 4) == 0)
        return Fail("Case C: viWaitEnter without exit");

    // Fresh snapshot path — Case B: more toXFB than present.
    // (Counters are cumulative in-process; check B bit can latch.)
    A100_OnToXfb(101, 0);
    A100_OnToXfb(102, 0);
    A100_OnToXfb(103, 0);
    A100_OnPresent(101);
    A100_DumpStall(101);
    s = A100_Snapshot();
    if ((s.caseHints & 2) == 0)
        return Fail("Case B: toXfb ahead of present");

    std::printf("ok a100_case_classify\n");
    return 0;
}
