// A7x: after launcher destroy + game create, exactly one visible top-level SDL window.
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static int LiveVisible()
{
    int n = 0;
    SDL_Window** wins = SDL_GetWindows(&n);
    int vis = 0;
    for (int i = 0; i < n; i++)
    {
        const Uint32 f = SDL_GetWindowFlags(wins[i]);
        if (!(f & SDL_WINDOW_HIDDEN)) ++vis;
    }
    return vis;
}

int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "scr_a7x_duplicate_top_level_window_test: SKIP (%s)\n", SDL_GetError());
        return 0;
    }
    SDL_Window* launch = SDL_CreateWindow("A7x launch", 800, 560, SDL_WINDOW_RESIZABLE);
    SDL_Renderer* r = launch ? SDL_CreateRenderer(launch, nullptr) : nullptr;
    Expect(launch && r, "launcher window+renderer");
    if (r) SDL_DestroyRenderer(r);
    if (launch)
    {
        SDL_HideWindow(launch);
        SDL_DestroyWindow(launch);
    }
    Expect(LiveVisible() == 0, "no visible launcher leftover");

    SDL_Window* game = SDL_CreateWindow("A7x game", 1920, 1080,
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    Expect(!!game, "game window");
    Expect(LiveVisible() == 1, "exactly one visible game window");
    if (game)
    {
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(game, &pw, &ph);
        Expect(!(pw == 640 && ph == 480), "game drawable is not a stale 640x480");
        SDL_DestroyWindow(game);
    }
    SDL_Quit();
    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7x_duplicate_top_level_window_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7x_duplicate_top_level_window_test: ok\n");
    return 0;
}
