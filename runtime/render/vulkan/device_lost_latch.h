#pragma once
// First VK_ERROR_DEVICE_LOST (-4) is recorded once. Later -4 results are the latch.
struct VkDeviceLostLatch
{
    bool lost = false;
    int result = 0;
    const char* where = "";

    bool Note(int vkResult, const char* site)
    {
        if (vkResult != -4) return false;
        if (lost) return false;
        lost = true;
        result = vkResult;
        where = site ? site : "";
        return true;
    }
};

// Guest EFB copy rectangles are 10-bit and can extend past the image. Clamp to
// the embedded framebuffer. Returns false when the intersection is empty.
inline bool A147ClampGuestRect(int efbW, int efbH, int& x, int& y, int& w, int& h)
{
    if (efbW < 0) efbW = 0;
    if (efbH < 0) efbH = 0;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x > efbW) x = efbW;
    if (y > efbH) y = efbH;
    if (x + w > efbW) w = efbW - x;
    if (y + h > efbH) h = efbH - y;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    return w > 0 && h > 0;
}

// Inclusive-exclusive pixel span. Used by clears and blits.
inline void A147ClampPixelSpan(int limitW, int limitH, int& x0, int& y0, int& x1, int& y1)
{
    if (limitW < 0) limitW = 0;
    if (limitH < 0) limitH = 0;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x0 > limitW) x0 = limitW;
    if (y0 > limitH) y0 = limitH;
    if (x1 > limitW) x1 = limitW;
    if (y1 > limitH) y1 = limitH;
}
