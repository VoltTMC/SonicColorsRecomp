# A7v — Launcher SDL3 Renderer

The launcher window is an SDL3 window with `SDL_Renderer` + Dear ImGui `imgui_impl_sdl3` / `imgui_impl_sdlrenderer3`. Present is `SDL_RenderPresent`.

Helpers:

- `ui_image` — `SDL_Texture` via `UiImage_SetRenderer`
- `ui_shot` — `UI_SaveRendererTarget` (`SDL_RenderReadPixels`)

The launcher window must not request a Vulkan surface (`SDL_WINDOW_VULKAN` removed on Linux). Gameplay still uses a separate Vulkan SDL window.
