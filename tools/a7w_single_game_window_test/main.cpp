// A7w: after handoff + fullscreen, exactly one visible game window (SDL3; no Vulkan).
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

struct WinInfo
{
    SDL_WindowID id = 0;
    int logicalW = 0, logicalH = 0;
    int pixelW = 0, pixelH = 0;
    Uint64 flags = 0;
    bool visible = false;
};

static int Collect(WinInfo* out, int maxN)
{
    int n = 0;
    SDL_Window** wins = SDL_GetWindows(&n);
    int wrote = 0;
    for (int i = 0; i < n && wrote < maxN; i++)
    {
        WinInfo& w = out[wrote++];
        w.id = SDL_GetWindowID(wins[i]);
        SDL_GetWindowSize(wins[i], &w.logicalW, &w.logicalH);
        SDL_GetWindowSizeInPixels(wins[i], &w.pixelW, &w.pixelH);
        w.flags = SDL_GetWindowFlags(wins[i]);
        w.visible = (w.flags & SDL_WINDOW_HIDDEN) == 0;
    }
    return wrote;
}

int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "scr_a7w_single_game_window_test: SKIP (SDL_Init: %s)\n", SDL_GetError());
        return 0;
    }

    SDL_Window* launch = SDL_CreateWindow("A7w launch", 1728, 972, SDL_WINDOW_RESIZABLE);
    SDL_Renderer* r = launch ? SDL_CreateRenderer(launch, nullptr) : nullptr;
    if (r) SDL_ShowWindow(launch);
    if (r) SDL_DestroyRenderer(r);
    if (launch)
    {
        SDL_HideWindow(launch);
        SDL_DestroyWindow(launch);
    }
    SDL_Event e;
    while (SDL_PollEvent(&e))
    {
    }

    SDL_Window* game = SDL_CreateWindow("A7w game", 1912, 1040,
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    Expect(game != nullptr, "game window");
    if (game)
    {
        SDL_SetWindowFullscreen(game, true);
        for (int i = 0; i < 60; i++)
        {
            while (SDL_PollEvent(&e))
            {
            }
            if (SDL_GetWindowFlags(game) & SDL_WINDOW_FULLSCREEN) break;
            SDL_Delay(8);
        }
    }

    WinInfo infos[8]{};
    const int n = Collect(infos, 8);
    Expect(n == 1, "exactly one live SDL window");
    if (n == 1)
    {
        Expect(infos[0].visible, "game window visible");
        Expect((infos[0].flags & SDL_WINDOW_VULKAN) != 0, "Vulkan flag on game window");
        Expect(infos[0].pixelW >= 640 && infos[0].pixelH >= 480, "drawable not degenerate");
        // A second 640×480 surface must not exist beside fullscreen.
        Expect(!(n > 1 && infos[1].pixelW == 640 && infos[1].pixelH == 480), "no 640x480 sibling");
        std::printf("window id=%u pixel=%dx%d flags=0x%llx\n", (unsigned)infos[0].id, infos[0].pixelW,
                    infos[0].pixelH, (unsigned long long)infos[0].flags);
    }

    if (game) SDL_DestroyWindow(game);
    SDL_Quit();
    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7w_single_game_window_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7w_single_game_window_test: ok\n");
    return 0;
}
