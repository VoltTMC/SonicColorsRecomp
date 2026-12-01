#pragma once
// Shared XFB → window letterbox (D3D11 Video_Present and Vulkan VkGx_PresentXfb).
#include <algorithm>
#include <cmath>

struct PresentLetterbox
{
    float x = 0, y = 0, w = 0, h = 0; // destination rect in window pixels
};

// Match D3D11 Video_Present: aspect from widescreen, optional integer scale of 640×(360|480).
inline PresentLetterbox Present_ComputeLetterbox(float winW, float winH, bool widescreen, bool integerScale)
{
    PresentLetterbox r{};
    if (winW < 1.0f || winH < 1.0f)
    {
        r.w = winW;
        r.h = winH;
        return r;
    }
    const float aspect = widescreen ? (16.0f / 9.0f) : (4.0f / 3.0f);
    float dw = winW, dh = winH;
    if (winW / winH > aspect) dw = winH * aspect;
    else dh = winW / aspect;
    if (integerScale)
    {
        const float baseW = 640.0f;
        const float baseH = baseW / aspect;
        const int scale = std::max(1, (int)std::floor(std::min(dw / baseW, dh / baseH)));
        dw = baseW * (float)scale;
        dh = baseH * (float)scale;
    }
    r.w = dw;
    r.h = dh;
    r.x = (winW - dw) * 0.5f;
    r.y = (winH - dh) * 0.5f;
    return r;
}
