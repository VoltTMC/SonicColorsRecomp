// A100: frame-progress snapshot classification bits.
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
    A100_OnViRetrace(1, true);
    A100_OnViWaitEnter(true, false);
    A100_OnViWaitExit();
    A100_OnToXfb(1, 0x1000);
    A100_OnPresent(1);
    A100_OnToXfb(2, 0x2000);
    A100_OnPresent(2);

    auto s = A100_Snapshot();
    if (s.toXfbCount != 2)
        return Fail("toXfbCount");
    if (s.presentCount != 2)
        return Fail("presentCount");
    if (s.viWaitEnters != 1 || s.viWaitExits != 1)
        return Fail("vi wait enter/exit");
    if (s.viWaitHostBacked != 1)
        return Fail("hostBacked");
    if (s.retraceEvents < 1)
        return Fail("retrace");
    if (s.lastXfb != 2)
        return Fail("lastXfb");

    // Stall dump with production stopped after content.
    A100_DumpStall(2);
    s = A100_Snapshot();
    if ((s.caseHints & 1) == 0)
        return Fail("expected Case A hint when xfb stalled with retrace alive");

    std::printf("ok a100_frame_progress_counters\n");
    return 0;
}
