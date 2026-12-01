// A7x: launcher hide+destroy leaves zero SDL windows before game create.
#include <SDL3/SDL.h>
#include <cstdio>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static int LiveCount()
{
    int n = 0;
    SDL_GetWindows(&n);
    return n;
}

int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "scr_a7x_launcher_handoff_visibility_test: SKIP (%s)\n", SDL_GetError());
        return 0;
    }
    SDL_Window* launch =
        SDL_CreateWindow("A7x launcher", 1728, 972, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_Renderer* rend = launch ? SDL_CreateRenderer(launch, nullptr) : nullptr;
    Expect(launch && rend, "launcher created");
    Expect(LiveCount() == 1, "one launcher window");
    if (rend) SDL_DestroyRenderer(rend);
    if (launch)
    {
        SDL_HideWindow(launch);
        SDL_DestroyWindow(launch);
    }
    // Drain destruction.
    for (int i = 0; i < 30 && LiveCount() > 0; i++)
    {
        SDL_Event e;
        while (SDL_PollEvent(&e))
        {
        }
        SDL_Delay(1);
    }
    Expect(LiveCount() == 0, "zero windows after handoff destroy");
    SDL_Quit();
    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7x_launcher_handoff_visibility_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7x_launcher_handoff_visibility_test: ok\n");
    return 0;
}
