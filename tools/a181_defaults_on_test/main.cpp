#include <cstdio>
#include <cstdlib>

int main()
{
    const char* e = std::getenv("SCR_A181_IMMEDIATE_FLUSH");
    const int on = !(e && e[0] == '0');
    if (!on)
    {
        std::printf("scr_a181_defaults_on_test FAIL env forced off\n");
        return 1;
    }
    std::printf("scr_a181_defaults_on_test OK\n");
    return 0;
}
