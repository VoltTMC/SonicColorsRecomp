#include <cstdio>
#include <fstream>
#include <string>

static bool Has(const std::string& s, const char* n) { return s.find(n) != std::string::npos; }

int main()
{
    std::ifstream replay("runtime/gx/gx_dl_replay.cpp");
    std::string r((std::istreambuf_iterator<char>(replay)), std::istreambuf_iterator<char>());
    std::ifstream ren("runtime/gx/renderer.cpp");
    std::string e((std::istreambuf_iterator<char>(ren)), std::istreambuf_iterator<char>());
    if (!Has(r, "Render_ClearA140DlLayoutPtr") || !Has(r, "ce.l"))
    {
        std::printf("scr_a184_dl_layout_ptr_test FAIL replay\n");
        return 1;
    }
    if (!Has(e, "s_a140InputLayoutPtr") || !Has(e, "GxDl_ReplayActiveAddr"))
    {
        std::printf("scr_a184_dl_layout_ptr_test FAIL renderer\n");
        return 1;
    }
    std::printf("scr_a184_dl_layout_ptr_test OK\n");
    return 0;
}
