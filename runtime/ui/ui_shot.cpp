#include "ui_shot.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

bool UI_SaveRendererTarget(SDL_Renderer* renderer, const char* path)
{
    if (!renderer || !path || !path[0]) return false;
    int w = 0, h = 0;
    if (!SDL_GetRenderOutputSize(renderer, &w, &h) || w <= 0 || h <= 0) return false;
    SDL_Surface* surf = SDL_RenderReadPixels(renderer, nullptr);
    if (!surf) return false;

    // Convert to 24-bit BGR BMP for stable golden screenshots.
    SDL_Surface* bgr = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_BGR24);
    SDL_DestroySurface(surf);
    if (!bgr) return false;

    FILE* f = fopen(path, "wb");
    bool ok = false;
    if (f)
    {
        const uint32_t width = (uint32_t)bgr->w;
        const uint32_t height = (uint32_t)bgr->h;
        const uint32_t rowBytes = width * 3;
        const uint32_t pad = (4 - (rowBytes % 4)) % 4;
        const uint32_t img = (rowBytes + pad) * height;
        uint8_t hdr[54] = { 'B', 'M' };
        auto put32 = [&](int o, uint32_t v) { memcpy(hdr + o, &v, 4); };
        put32(2, 54 + img);
        put32(10, 54);
        put32(14, 40);
        put32(18, width);
        put32(22, height);
        hdr[26] = 1;
        hdr[28] = 24;
        put32(34, img);
        fwrite(hdr, 1, 54, f);
        std::vector<uint8_t> row(rowBytes + pad, 0);
        const uint8_t* pixels = (const uint8_t*)bgr->pixels;
        for (int y = (int)height - 1; y >= 0; y--)
        {
            const uint8_t* src = pixels + (size_t)y * (size_t)bgr->pitch;
            memcpy(row.data(), src, rowBytes);
            fwrite(row.data(), 1, row.size(), f);
        }
        fclose(f);
        ok = true;
    }
    SDL_DestroySurface(bgr);
    return ok;
}
