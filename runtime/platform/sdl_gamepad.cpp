// Shared SDL3 gamepad → XInput-layout PadState (Linux + Windows/Wine).
#include "sdl_gamepad.h"
#include "../input/gamepad.h"
#include "../input/input_latency.h"
#include "../log.h"
#include "../ui/overlay.h"

#include <atomic>
#include <format>
#include <mutex>
#include <string>

namespace
{

std::mutex s_mu;
SDL_Gamepad* s_pads[4]{};
bool s_inited = false;
std::atomic<uint64_t> s_acquireSeq{ 0 };
// Last acquire seq per packed slot (for InputLatency_OnPublish correlation).
uint64_t s_lastSeq[4]{};

void CompactPads()
{
    int w = 0;
    for (int r = 0; r < 4; r++)
        if (s_pads[r]) s_pads[w++] = s_pads[r];
    while (w < 4) s_pads[w++] = nullptr;
}

void AddPad(SDL_JoystickID id, bool toast)
{
    std::lock_guard lk(s_mu);
    for (SDL_Gamepad* p : s_pads)
        if (p && SDL_GetGamepadID(p) == id) return;
    for (int i = 0; i < 4; i++)
    {
        if (s_pads[i]) continue;
        s_pads[i] = SDL_OpenGamepad(id);
        if (!s_pads[i])
        {
            LOG_WARN("input: SDL_OpenGamepad({}) failed: {}", (int)id, SDL_GetError());
            return;
        }
        const char* name = SDL_GetGamepadName(s_pads[i]);
        LOG_INFO("controller {} connected: {}", i + 1, name ? name : "?");
        if (toast)
        {
            std::string msg = std::format("Controller {} connected{}", i + 1,
                                          name && name[0] ? std::format(" ({})", name) : "");
            Overlay_Toast(msg.c_str());
        }
        return;
    }
    LOG_WARN("controller ignored (4 already connected)");
}

void ReopenListed()
{
    if (!s_inited) return;
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    if (!ids) return;
    for (int i = 0; i < n; i++)
        AddPad(ids[i], true);
    SDL_free(ids);
}

void RemovePad(SDL_JoystickID id)
{
    int slot = -1;
    int before = 0;
    {
        std::lock_guard lk(s_mu);
        for (SDL_Gamepad* p : s_pads)
            if (p) before++;
        for (int i = 0; i < 4; i++)
        {
            if (!s_pads[i] || SDL_GetGamepadID(s_pads[i]) != id) continue;
            SDL_CloseGamepad(s_pads[i]);
            s_pads[i] = nullptr;
            slot = i;
            break;
        }
        if (slot < 0) return;
        // Leave the hole. Compacting first slides player 2 into slot 0, and the
        // pad that never left is then reopened as player 2.
    }
    // XInput and hidraw both post REMOVED while the controller is still plugged in,
    // then list it again under a new id. Reopen into the hole before packing slots.
    ReopenListed();
    std::lock_guard lk(s_mu);
    int after = 0;
    for (SDL_Gamepad* p : s_pads)
        if (p) after++;
    if (after >= before) return;
    CompactPads();
    LOG_INFO("controller {} disconnected", slot + 1);
    if (slot == 0)
    {
        LOG_INFO("controller: player 1 pad gone — keyboard/mouse still control player 1");
        Overlay_Toast("Controller 1 disconnected — keyboard/mouse active");
    }
    else if (slot > 0)
        Overlay_Toast(std::format("Controller {} disconnected", slot + 1).c_str());
}

int16_t Axis(SDL_Gamepad* p, SDL_GamepadAxis a, bool invert)
{
    int v = SDL_GetGamepadAxis(p, a);
    if (invert) v = -v - 1;  // SDL: down +, XInput: up +
    return (int16_t)v;
}

}  // namespace

void SdlGamepad_ApplyHints()
{
    // Must run before SDL_Init(GAMEPAD).
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
#if defined(_WIN32)
    // DualShock / DualSense have no inbox driver. Xbox stays on XInput.
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_XBOX, "0");
    // XInput is not thread-safe. SDL's joystick thread calls XInputGetCapabilities
    // while the game thread calls XInputGetState, and a failure comes back as
    // ERROR_DEVICE_NOT_CONNECTED. SDL then removes an Xbox pad that is still
    // plugged in. Detect on the game thread instead, same thread as the reads.
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "0");
#else
    // hid-playstation and xpad already own these devices. SDL HIDAPI opens hidraw
    // as well, and hid_read returning an error posts GAMEPAD_REMOVED while the
    // USB device is still there (DualShock on Linux, the same pattern on Xbox).
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_XBOX, "0");
    LOG_INFO("input: PS4/PS5/Xbox use the kernel driver (SDL HIDAPI off for those)");
#endif
}

void SdlGamepad_Init()
{
    s_inited = true;
    SdlGamepad_ProbeConnected(false);
}

void SdlGamepad_Shutdown()
{
    std::lock_guard lk(s_mu);
    for (SDL_Gamepad*& p : s_pads)
    {
        if (p)
        {
            SDL_CloseGamepad(p);
            p = nullptr;
        }
    }
    s_inited = false;
}

void SdlGamepad_HandleEvent(const SDL_Event& e)
{
    if (e.type == SDL_EVENT_GAMEPAD_ADDED) AddPad(e.gdevice.which, true);
    else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) RemovePad(e.gdevice.which);
}

void SdlGamepad_Rescan()
{
    ReopenListed();
}

void SdlGamepad_ProbeConnected(bool toast)
{
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    if (!ids)
    {
        if (s_inited)
            LOG_INFO("input: SDL_GetGamepads → 0 ({})", SDL_GetError());
        return;
    }
    LOG_INFO("input: SDL reports {} gamepad(s)", n);
    for (int i = 0; i < n; i++)
        AddPad(ids[i], toast);
    SDL_free(ids);
}

void SdlGamepad_PumpHotplug()
{
    if (!s_inited) return;
    SDL_PumpEvents();
    SDL_Event e;
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_EVENT_GAMEPAD_ADDED, SDL_EVENT_GAMEPAD_REMOVED) > 0)
        SdlGamepad_HandleEvent(e);
    // Also accept joystick add that SDL promotes to gamepad.
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_EVENT_JOYSTICK_ADDED, SDL_EVENT_JOYSTICK_REMOVED) > 0)
    {
        if (e.type == SDL_EVENT_JOYSTICK_ADDED && SDL_IsGamepad(e.jdevice.which))
            AddPad(e.jdevice.which, true);
        else if (e.type == SDL_EVENT_JOYSTICK_REMOVED)
            RemovePad(e.jdevice.which);
    }
    // An ADDED event is easy to miss (Windows pumps this at 4 Hz). The device
    // is still in SDL's list; open it.
    ReopenListed();
}

int SdlGamepad_Count()
{
    std::lock_guard lk(s_mu);
    int n = 0;
    for (SDL_Gamepad* p : s_pads)
        if (p) n++;
    return n;
}

const char* SdlGamepad_Name(int index)
{
    // SDL's string belongs to the gamepad and is freed when another thread closes it on
    // unplug, so hand out a copy taken under the lock (valid until this thread calls again).
    thread_local std::string name;
    std::lock_guard lk(s_mu);
    SDL_Gamepad* p = index >= 0 && index < 4 ? s_pads[index] : nullptr;
    if (!p) return nullptr;
    const char* n = SDL_GetGamepadName(p);
    name = n && n[0] ? n : "Gamepad";
    return name.c_str();
}

bool SdlGamepad_Read(int index, PadState& out)
{
    // SDL caches joystick/gamepad state until SDL_UpdateJoysticks() (or PumpEvents).
    // Windows Input_PollHotplug throttles PumpEvents to ~4 Hz for hotplug only — without
    // an explicit UpdateJoysticks here, XInput/HIDAPI pads stay stale up to ~250 ms
    // (regression from 4205982). Linux window loop pumps every frame; this call is still
    // correct and cheap (XInputGetState per open pad).
    //
    // Once per 500 us at most, not per read: a sample of all four slots read every pad
    // four times, and the frame pacer samples on every wait step (about once a ms).
    // 0.5 ms is far below a frame and below any pad's report interval.
    static std::atomic<uint64_t> s_lastUpdateNs{ 0 };
    const uint64_t nowNs = SDL_GetTicksNS();
    uint64_t prevNs = s_lastUpdateNs.load(std::memory_order_relaxed);
    if (nowNs - prevNs >= 500000 &&
        s_lastUpdateNs.compare_exchange_strong(prevNs, nowNs, std::memory_order_relaxed))
        SDL_UpdateJoysticks();
    // Player 1 is polled every frame on both platforms. A pad SDL dropped and
    // then listed again is reopened here, not only from the window thread.
    if (index == 0)
    {
        static Uint64 s_lastRescan = 0;
        const Uint64 now = SDL_GetTicks();
        if (!s_lastRescan || now - s_lastRescan >= 500)
        {
            s_lastRescan = now;
            SDL_JoystickID dead = 0;
            {
                std::lock_guard lk(s_mu);
                if (s_pads[0] && !SDL_GamepadConnected(s_pads[0]))
                    dead = SDL_GetGamepadID(s_pads[0]);
            }
            if (dead) RemovePad(dead);
            else ReopenListed();
        }
    }

    std::lock_guard lk(s_mu);
    SDL_Gamepad* p = index >= 0 && index < 4 ? s_pads[index] : nullptr;
    if (!p) return false;
    static const struct
    {
        SDL_GamepadButton b;
        uint16_t bit;
    } kButtons[] = {
        { SDL_GAMEPAD_BUTTON_DPAD_UP, PAD_DPAD_UP },
        { SDL_GAMEPAD_BUTTON_DPAD_DOWN, PAD_DPAD_DOWN },
        { SDL_GAMEPAD_BUTTON_DPAD_LEFT, PAD_DPAD_LEFT },
        { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PAD_DPAD_RIGHT },
        { SDL_GAMEPAD_BUTTON_START, PAD_START },
        { SDL_GAMEPAD_BUTTON_BACK, PAD_BACK },
        { SDL_GAMEPAD_BUTTON_LEFT_STICK, PAD_LTHUMB },
        { SDL_GAMEPAD_BUTTON_RIGHT_STICK, PAD_RTHUMB },
        { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PAD_LB },
        { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PAD_RB },
        { SDL_GAMEPAD_BUTTON_SOUTH, PAD_A },
        { SDL_GAMEPAD_BUTTON_EAST, PAD_B },
        { SDL_GAMEPAD_BUTTON_WEST, PAD_X },
        { SDL_GAMEPAD_BUTTON_NORTH, PAD_Y },
    };
    out = PadState();
    for (auto& k : kButtons)
        if (SDL_GetGamepadButton(p, k.b)) out.buttons |= k.bit;
    out.lx = Axis(p, SDL_GAMEPAD_AXIS_LEFTX, false);
    out.ly = Axis(p, SDL_GAMEPAD_AXIS_LEFTY, true);
    out.rx = Axis(p, SDL_GAMEPAD_AXIS_RIGHTX, false);
    out.ry = Axis(p, SDL_GAMEPAD_AXIS_RIGHTY, true);
    out.lt = (uint8_t)(SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) * 255 / 32767);
    out.rt = (uint8_t)(SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) * 255 / 32767);

    const uint64_t seq = ++s_acquireSeq;
    if (index >= 0 && index < 4) s_lastSeq[index] = seq;
    InputLatency_OnAcquire(index, out.buttons, out.lx, out.ly, out.lt, out.rt, seq);
    return true;
}

uint64_t SdlGamepad_LastAcquireSeq(int index)
{
    if (index < 0 || index >= 4) return 0;
    std::lock_guard lk(s_mu);
    return s_lastSeq[index];
}

void SdlGamepad_SetRumble(int index, uint16_t low, uint16_t high)
{
    std::lock_guard lk(s_mu);
    SDL_Gamepad* p = index >= 0 && index < 4 ? s_pads[index] : nullptr;
    if (p) SDL_RumbleGamepad(p, low, high, low || high ? 0xFFFF : 0);
}
