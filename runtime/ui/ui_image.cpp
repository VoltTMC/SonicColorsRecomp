#include "ui_image.h"
#include "../log.h"
#include "../net/http.h"
#include "../platform/image.h"

#include <SDL3/SDL.h>

#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
struct Image
{
    enum State { Queued, Loading, Decoded, Ready, Failed } state = Queued;
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    SDL_Texture* tex = nullptr;
};

std::mutex s_mutex;
std::condition_variable& s_cv = *new std::condition_variable;
std::map<std::string, std::shared_ptr<Image>> s_images;
std::deque<std::string> s_queue;
bool s_worker = false;
SDL_Renderer* s_renderer = nullptr; // UI thread only

void Worker()
{
    for (;;)
    {
        std::string url;
        std::shared_ptr<Image> img;
        {
            std::unique_lock lk(s_mutex);
            s_cv.wait(lk, [] { return !s_queue.empty(); });
            url = s_queue.back();
            s_queue.pop_back();
            auto it = s_images.find(url);
            if (it == s_images.end()) continue;
            img = it->second;
            img->state = Image::Loading;
        }
        std::string body, error;
        std::vector<uint8_t> rgba;
        uint32_t w = 0, h = 0;
        bool ok = Http_Get(url, body, error) && Image_Decode(body.data(), body.size(), w, h, rgba);
        if (!ok) LOG_DEBUG("ui image {}: {}", url, error.empty() ? "cannot decode" : error);
        std::lock_guard lk(s_mutex);
        img->rgba = std::move(rgba);
        img->w = (int)w;
        img->h = (int)h;
        img->state = ok ? Image::Decoded : Image::Failed;
    }
}
} // namespace

void UiImage_SetRenderer(SDL_Renderer* renderer)
{
    std::lock_guard lk(s_mutex);
    if (renderer == s_renderer) return;
    for (auto& [url, img] : s_images)
        if (img->tex)
        {
            SDL_DestroyTexture(img->tex);
            img->tex = nullptr;
            img->state = Image::Failed;
        }
    for (auto it = s_images.begin(); it != s_images.end();)
        it = it->second->state == Image::Failed ? s_images.erase(it) : std::next(it);
    s_renderer = renderer;
}

ImTextureID UiImage_Get(const std::string& url, ImVec2* size)
{
    if (url.empty() || !s_renderer) return ImTextureID{};
    std::lock_guard lk(s_mutex);
    auto& img = s_images[url];
    if (!img)
    {
        img = std::make_shared<Image>();
        s_queue.push_back(url);
        if (!s_worker)
        {
            s_worker = true;
            std::thread(Worker).detach();
        }
        s_cv.notify_one();
        return ImTextureID{};
    }
    if (img->state == Image::Decoded)
    {
        SDL_Surface* surf = SDL_CreateSurfaceFrom(img->w, img->h, SDL_PIXELFORMAT_RGBA32,
                                                  img->rgba.data(), img->w * 4);
        if (surf)
        {
            img->tex = SDL_CreateTextureFromSurface(s_renderer, surf);
            SDL_DestroySurface(surf);
        }
        img->rgba.clear();
        img->rgba.shrink_to_fit();
        img->state = img->tex ? Image::Ready : Image::Failed;
    }
    if (img->state != Image::Ready) return ImTextureID{};
    if (size) *size = ImVec2((float)img->w, (float)img->h);
    return (ImTextureID)(intptr_t)img->tex;
}
