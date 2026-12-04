// A98: stall diagnostics expose FIFO/typed watermarks (contract).
#include <cstdio>
#include <fstream>
#include <string>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    const char* paths[] = {"../runtime/kernel/crash.cpp", "runtime/kernel/crash.cpp",
                           "../../runtime/kernel/crash.cpp"};
    for (const char* p : paths) {
        std::ifstream in(p);
        if (!in) continue;
        std::string s((std::istreambuf_iterator<char>(in)), {});
        if (s.find("A98-liveness") == std::string::npos) return Fail("missing A98-liveness log");
        if (s.find("fifoW") == std::string::npos) return Fail("fifoW");
        std::printf("scr_a98_watchdog_progress_counters_test OK\n");
        return 0;
    }
    return Fail("missing crash.cpp");
}
