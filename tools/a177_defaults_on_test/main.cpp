#include <cstdio>
#include <cstdlib>

int main()
{
    const char* e = std::getenv("SCR_A177_DL_REPLAY");
    if (e && e[0] == '0')
    {
        std::printf("scr_a177_defaults_on_test FAIL env forced off\n");
        return 1;
    }
    std::printf("scr_a177_defaults_on_test OK\n");
    return 0;
}
