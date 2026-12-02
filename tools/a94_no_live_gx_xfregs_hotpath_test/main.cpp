// A94: normal runtime must not read g_gx.xfregs (source contract).
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
static bool HasLive(const char* path, const char* tok) {
    std::ifstream in(path);
    std::string s((std::istreambuf_iterator<char>(in)), {});
    return s.find(tok) != std::string::npos;
}
int main() {
    // Relative to binary cwd=out or repo; try both.
    const char* paths[] = {
        "../runtime/gx/renderer.cpp",
        "runtime/gx/renderer.cpp",
        "../../runtime/gx/renderer.cpp",
    };
    bool found = false;
    for (const char* p : paths) {
        std::ifstream in(p);
        if (!in) continue;
        found = true;
        std::string s((std::istreambuf_iterator<char>(in)), {});
        // Allow comments mentioning g_gx.xfregs; ban array reads.
        size_t pos = 0;
        while ((pos = s.find("g_gx.xfregs[", pos)) != std::string::npos) {
            // check not in comment line
            size_t line = s.rfind('\n', pos);
            std::string ln = s.substr(line == std::string::npos ? 0 : line + 1,
                                      s.find('\n', pos) - (line == std::string::npos ? 0 : line + 1));
            if (ln.find("//") == std::string::npos) return Fail("renderer live xfregs");
            pos += 12;
        }
        break;
    }
    if (!found) return Fail("missing renderer.cpp");
    std::printf("scr_a94_no_live_gx_xfregs_hotpath_test OK\n");
    return 0;
}
