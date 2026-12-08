#include <cstdio>
#include <cstdlib>

int main()
{
    const char* e = std::getenv("SCR_A179_IDENT_FAST");
    const int on = !(e && e[0] == '0');
    if (!on)
    {
        std::printf("scr_a179_defaults_on_test FAIL env forced off\n");
        return 1;
    }
    std::printf("scr_a179_defaults_on_test OK\n");
    return 0;
}
