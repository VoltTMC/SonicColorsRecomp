// A97: CaptureMaterialSnapshot / Flush pipeline path must not read g_gx.bp[.
#include <cstdio>
#include <fstream>
#include <string>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
static bool Scan(const char* path) {
    std::ifstream in(path);
    if (!in) return false;
    std::string s((std::istreambuf_iterator<char>(in)), {});
    // Ban live array reads in renderer capture path (allow comments / ForceReg paths in OnBP).
    size_t pos = 0;
    while ((pos = s.find("g_gx.bp[", pos)) != std::string::npos) {
        size_t lineStart = s.rfind('\n', pos);
        size_t lineEnd = s.find('\n', pos);
        std::string ln = s.substr(lineStart == std::string::npos ? 0 : lineStart + 1,
                                  (lineEnd == std::string::npos ? s.size() : lineEnd) -
                                      (lineStart == std::string::npos ? 0 : lineStart + 1));
        if (ln.find("//") == std::string::npos) {
            // OnBP TLUT historically used g_gx.bp — must be NativeBP::Reg now.
            std::printf("live: %s\n", ln.c_str());
            return false;
        }
        pos += 8;
    }
    return true;
}
int main() {
    const char* paths[] = {"../runtime/gx/renderer.cpp", "runtime/gx/renderer.cpp",
                           "../../runtime/gx/renderer.cpp"};
    bool ok = false;
    for (const char* p : paths) {
        std::ifstream in(p);
        if (!in) continue;
        if (!Scan(p)) return Fail("renderer live g_gx.bp");
        ok = true;
        break;
    }
    if (!ok) return Fail("missing renderer");
    std::printf("scr_a97_no_live_gx_bp_material_pipeline_capture_test OK\n");
    return 0;
}
