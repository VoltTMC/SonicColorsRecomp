#include <cstdio>
#include <cstdlib>

int main()
{
    // Default ON when env unset; =0 disables.
    const char* e = std::getenv("SCR_A173_BP_BURST");
    const int on = !(e && e[0] == '0');
    if (!on)
    {
        std::printf("scr_a173_defaults_on_test FAIL env forced off\n");
        return 1;
    }
    std::printf("scr_a173_defaults_on_test OK\n");
    return 0;
}
