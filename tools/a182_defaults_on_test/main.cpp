#include <cstdio>
#include <fstream>
#include <string>

static bool Has(const std::string& s, const char* n) { return s.find(n) != std::string::npos; }

int main()
{
    std::ifstream in("runtime/gx/gfx_direct.cpp");
    std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!Has(s, "A182-") || !Has(s, "a4aMidUnique=60"))
    {
        std::printf("scr_a182_defaults_on_test FAIL missing A182 ledger log\n");
        return 1;
    }
    std::ifstream py("tools/a182_dx11_budget.py");
    std::string p((std::istreambuf_iterator<char>(py)), std::istreambuf_iterator<char>());
    if (!Has(p, "A182 ledger") || !Has(p, "mid>=60"))
    {
        std::printf("scr_a182_defaults_on_test FAIL missing budget script\n");
        return 1;
    }
    std::printf("scr_a182_defaults_on_test OK\n");
    return 0;
}
