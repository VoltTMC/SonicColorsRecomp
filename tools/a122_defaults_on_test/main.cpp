#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a122 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a122=0");
    if (ParseOnUnlessZero("1") != 1) return Fail("a122=1");
    // A5f deferred BP remains opt-in (truthy only when explicitly set).
    auto a5f = [](const char* e) {
        return e && e[0] && e[0] != '0';
    };
    if (a5f(nullptr)) return Fail("a5f must stay opt-in default");
    if (!a5f("1")) return Fail("a5f=1");
    std::printf("scr_a122_defaults_on_test OK\n");
    return 0;
}
