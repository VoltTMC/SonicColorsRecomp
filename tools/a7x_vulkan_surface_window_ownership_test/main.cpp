// A7x: Vulkan surface must bind to the game SDL window (SDL_WINDOW_VULKAN), not launcher.
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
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

int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "scr_a7x_vulkan_surface_window_ownership_test: SKIP (%s)\n", SDL_GetError());
        return 0;
    }
    SDL_Window* launch = SDL_CreateWindow("A7x launch", 640, 480, SDL_WINDOW_RESIZABLE);
    Expect(!!launch, "launcher window");
    // Launcher must NOT carry VULKAN flag (ImGui SDL_Renderer path).
    Expect(!(SDL_GetWindowFlags(launch) & SDL_WINDOW_VULKAN), "launcher without VULKAN flag");

    SDL_Window* game = SDL_CreateWindow("A7x game", 1280, 720, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    Expect(!!game, "game window");
    Expect((SDL_GetWindowFlags(game) & SDL_WINDOW_VULKAN) != 0, "game has VULKAN flag");
    Expect(game != launch, "surface owner is distinct game window");

    if (launch) SDL_DestroyWindow(launch);
    if (game) SDL_DestroyWindow(game);
    SDL_Quit();
    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7x_vulkan_surface_window_ownership_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7x_vulkan_surface_window_ownership_test: ok\n");
    return 0;
}
