// A7w: launcher → game window ownership handoff (SDL3; no Vulkan).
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

static int LiveWindowCount()
{
    int n = 0;
    SDL_GetWindows(&n);
    return n;
}

int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "scr_a7w_launcher_game_handoff_test: SKIP (SDL_Init: %s)\n", SDL_GetError());
        return 0;
    }

    // Launcher: SDL_Renderer path (no SDL_WINDOW_VULKAN), matching A7v.
    SDL_Window* launch =
        SDL_CreateWindow("A7w launcher", 800, 560, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    Expect(launch != nullptr, "launcher CreateWindow");
    SDL_Renderer* rend = launch ? SDL_CreateRenderer(launch, nullptr) : nullptr;
    Expect(rend != nullptr, "launcher CreateRenderer");
    if (rend)
    {
        SDL_ShowWindow(launch);
        SDL_SetRenderDrawColor(rend, 15, 15, 13, 255);
        SDL_RenderClear(rend);
        SDL_RenderPresent(rend);
    }
    Expect(LiveWindowCount() == 1, "one launcher window while open");

    // Handoff: destroy renderer, hide, destroy window (A7w order).
    if (rend) SDL_DestroyRenderer(rend);
    if (launch)
    {
        SDL_HideWindow(launch);
        SDL_DestroyWindow(launch);
    }
    SDL_Event e;
    while (SDL_PollEvent(&e))
    {
    }
    Expect(LiveWindowCount() == 0, "no leftover launcher window after handoff");

    // Game window with Vulkan flag (surface created later by Vk_Init).
    SDL_Window* game = SDL_CreateWindow("A7w game", 1280, 720,
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    Expect(game != nullptr, "game CreateWindow");
    Expect(LiveWindowCount() == 1, "exactly one game window");
    if (game)
    {
        Expect((SDL_GetWindowFlags(game) & SDL_WINDOW_VULKAN) != 0, "game owns VULKAN flag");
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(game, &pw, &ph);
        Expect(pw >= 320 && ph >= 240, "game drawable size sane");
        // Must not be a mysterious 640×480 second surface.
        Expect(!(LiveWindowCount() == 2), "no second surface");
        SDL_DestroyWindow(game);
    }
    while (SDL_PollEvent(&e))
    {
    }
    Expect(LiveWindowCount() == 0, "clean shutdown leaves zero windows");

    SDL_Quit();
    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7w_launcher_game_handoff_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7w_launcher_game_handoff_test: ok\n");
    return 0;
}
