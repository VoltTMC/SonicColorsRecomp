// Guest side of the in-game settings (game_menu.h, docs/INGAME_OPTIONS_RE.md): overrides of the
// Options menu's and the pause menu's update. They read the controller through the game's own
// pad helper, play the game's own sounds, and leave everything else to the game's code.
#include "game_menu.h"
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace
{
float ReadF32(uint32_t ea)
{
    const uint32_t u = Read32(ea);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

// Calls a guest function with r3.. = args (and f1), on a scratch frame below the caller's
// stack; every register is restored afterwards. Returns r3.
uint32_t Call(PPCContext& ctx, uint8_t* base, GA fn, std::initializer_list<uint32_t> args, const float* f1 = nullptr)
{
    const PPCContext saved = ctx;
    ctx.r[1] -= 0x100;
    int i = 3;
    for (uint32_t a : args) ctx.r[i++] = a;
    if (f1) ctx.f[1].f64 = *f1;
    ctx.lr = 0;
    ppc_call_indirect(ctx, base, GameAddr(fn));
    const uint32_t ret = ctx.r[3];
    ctx = saved;
    return ret;
}

// The game's pad masks (UiPadPressed)
constexpr uint32_t kPadUp = 0x1, kPadDown = 0x2, kPadLeft = 0x4, kPadRight = 0x8, kPadA = 0x400, kPadB = 0x800;

bool Pressed(PPCContext& ctx, uint8_t* base, uint32_t pad, uint32_t mask)
{
    return Call(ctx, base, GA::UiPadPressed, { pad, 0, mask, 1, 0xF }) != 0;
}

uint32_t Buttons(PPCContext& ctx, uint8_t* base, uint32_t pad)
{
    uint32_t b = 0;
    if (Pressed(ctx, base, pad, kPadUp)) b |= kGameMenuUp;
    if (Pressed(ctx, base, pad, kPadDown)) b |= kGameMenuDown;
    if (Pressed(ctx, base, pad, kPadLeft)) b |= kGameMenuLeft;
    if (Pressed(ctx, base, pad, kPadRight)) b |= kGameMenuRight;
    if (Pressed(ctx, base, pad, kPadA)) b |= kGameMenuA;
    if (Pressed(ctx, base, pad, kPadB)) b |= kGameMenuB;
    return b;
}

// UiPlaySe(&handle, owner, name, volume), then the handle is released at once (as the game does)
void PlaySe(PPCContext& ctx, uint8_t* base, uint32_t owner, GA table, int index, GA volume)
{
    const PPCContext saved = ctx;
    ctx.r[1] -= 0x100;
    const uint32_t handle = ctx.r[1] + 0x20;
    Write32(handle, 0);
    Write32(handle + 4, 0);
    ctx.r[3] = handle;
    ctx.r[4] = owner;
    ctx.r[5] = Read32(GameAddr(table) + 4u * (uint32_t)index);
    ctx.f[1].f64 = ReadF32(GameAddr(volume));
    ctx.lr = 0;
    ppc_call_indirect(ctx, base, GameAddr(GA::UiPlaySe));
    ctx.r[3] = handle;
    ctx.r[4] = 0xFFFFFFFFu;
    ctx.lr = 0;
    ppc_call_indirect(ctx, base, GameAddr(GA::UiSeRelease));
    ctx = saved;
}

// Our sound bits → the Options menu's names (decide, cursor, cancel)
void PlayOptionSounds(PPCContext& ctx, uint8_t* base, uint32_t self, uint32_t s)
{
    if (s & kGameMenuSeDecide) PlaySe(ctx, base, self, GA::OptionMenuSeTable, 0, GA::OptionMenuSeVolume);
    else if (s & kGameMenuSeCancel) PlaySe(ctx, base, self, GA::OptionMenuSeTable, 2, GA::OptionMenuSeVolume);
    else if (s & kGameMenuSeCursor) PlaySe(ctx, base, self, GA::OptionMenuSeTable, 1, GA::OptionMenuSeVolume);
}

// … and the pause menu's (titlebar, cancel, decide, cursor)
void PlayPauseSounds(PPCContext& ctx, uint8_t* base, uint32_t self, uint32_t s)
{
    if (s & kGameMenuSeDecide) PlaySe(ctx, base, self, GA::PauseMenuSeTable, 2, GA::PauseMenuSeVolume);
    else if (s & kGameMenuSeCancel) PlaySe(ctx, base, self, GA::PauseMenuSeTable, 1, GA::PauseMenuSeVolume);
    else if (s & kGameMenuSeCursor) PlaySe(ctx, base, self, GA::PauseMenuSeTable, 3, GA::PauseMenuSeVolume);
}

void StepPadAndScene(PPCContext& ctx, uint8_t* base, uint32_t pad, uint32_t scene, float dt)
{
    Call(ctx, base, GA::UiPadStep, { pad }, &dt);
    if (scene) Call(ctx, base, GA::UiSceneStep, { scene }, &dt);
}

// The Options menu's own back-out (OptionMenuUpdate, state 3, B): fades, the transition at
// +0x184, cancel sound, state 4. The title code frees the menu once it reaches state 5.
void OptionsBackOut(PPCContext& ctx, uint8_t* base, uint32_t self)
{
    float fade = ReadF32(GameAddr(GA::OptionMenuFadeTime));
    Call(ctx, base, GA::OptionMenuBackFade, { self + 0x16C }, &fade);
    Call(ctx, base, GA::UiScreenFadeOut, {}, &fade);
    if (Read32(self + 0x184) == 0)
    {
        const PPCContext saved = ctx;
        ctx.r[1] -= 0x100;
        const uint32_t out = ctx.r[1] + 0x20;
        Write32(out, 0);
        Write32(out + 4, 0);
        ctx.r[3] = out;
        ctx.r[4] = Read32(self + 0x34);
        ctx.r[5] = 3;
        ctx.lr = 0;
        ppc_call_indirect(ctx, base, GameAddr(GA::UiTransitionCreate));
        Write32(self + 0x184, Read32(out));   // the reference moves to the menu (as the game's swap)
        ctx = saved;
    }
    Write32(self + 0x8C, 4);
    PlaySe(ctx, base, self, GA::OptionMenuSeTable, 2, GA::OptionMenuSeVolume);
}

// The glow round the selected tab (option_icon_cursor, menu +0x64). Off as the game turns it
// off when a tab opens (OptionMenuUpdate); on as it comes back when a page closes
// (fn_80280AF4: the tab's "Usual_Anim_<n>", play, run).
void OptionsTabGlow(PPCContext& ctx, uint8_t* base, uint32_t self, bool on)
{
    const uint32_t scene = Call(ctx, base, GA::UiSceneHandleGet, { self + 0x64 });
    if (!scene) return;
    if (!on)
    {
        Call(ctx, base, GA::UiSceneStop, { scene });
        Call(ctx, base, GA::UiSceneSetHold, { scene, 1 });
        return;
    }
    // the name goes just under the caller's stack pointer: Call() runs the callee below it
    const uint32_t name = ctx.r[1] - 0x40;
    char text[32];
    snprintf(text, sizeof(text), "Usual_Anim_%u", Read32(self + 0xFC));
    for (size_t i = 0; i <= strlen(text); i++) Write8(name + (uint32_t)i, (uint8_t)text[i]);
    Call(ctx, base, GA::UiSceneSetAnim, { scene, name });
    Call(ctx, base, GA::UiScenePlay, { scene });
    Call(ctx, base, GA::UiSceneSetHold, { scene, 0 });
}

uint32_t s_optionsSelf = 0;
bool s_onOurTab = false;
bool s_leftFromOurTab = false;   // B on our tab: it stays selected through the exit fade

void ReportScreenFade()
{
    const uint32_t fade = Read32(GameAddr(GA::ScreenFadePtr));
    const uint32_t top = fade >> 28;
    GameMenu_SetScreenFade((top == 0x8 || top == 0x9) ? Read8(fade + 0x64) / 255.0f : 0.0f);
}
}   // namespace

// Options menu (title screen). The game's tabs run as before; our tab comes after its last one.
PPC_OVERRIDE(OptionMenuUpdate)
{
    const uint32_t self = ctx.r[3], dtPtr = ctx.r[4];
    if (!GameMenu_Enabled())
    {
        PPC_ORIGINAL(OptionMenuUpdate);
        return;
    }
    GameMenu_AdvanceClock(ReadF32(dtPtr));
    if (self != s_optionsSelf)
    {
        s_optionsSelf = self;
        s_onOurTab = false;
        s_leftFromOurTab = false;
    }
    ReportScreenFade();
    const uint32_t state = Read32(self + 0x8C);
    const int tabs = Read8(self + 0x188) ? 4 : 2;
    GameMenu_SetGameTabs(tabs);

    if (s_onOurTab && state == 3)
    {
        const float dt = ReadF32(dtPtr);
        StepPadAndScene(ctx, base, self + 0x178, Read32(self + 0x50), dt);
        const uint32_t b = Buttons(ctx, base, self + 0x178);
        if (GameMenu_Where() == GameMenuWhere::OptionsPage)
        {
            GameMenu_PushButtons(b);
            if (GameMenu_TakeClosed()) GameMenu_SetWhere(GameMenuWhere::OptionsTab);
            else GameMenu_SetWhere(GameMenuWhere::OptionsPage);
        }
        else if (b & kGameMenuB)
        {
            s_onOurTab = false;
            s_leftFromOurTab = true;
            GameMenu_SetWhere(GameMenuWhere::OptionsTab);
            OptionsBackOut(ctx, base, self);
        }
        else if (b & kGameMenuLeft)
        {
            s_onOurTab = false;
            GameMenu_SetWhere(GameMenuWhere::OptionsIcons);
            OptionsTabGlow(ctx, base, self, true);
            PlaySe(ctx, base, self, GA::OptionMenuSeTable, 1, GA::OptionMenuSeVolume);
        }
        else if (b & kGameMenuA)
        {
            GameMenu_SetWhere(GameMenuWhere::OptionsPage);
            PlaySe(ctx, base, self, GA::OptionMenuSeTable, 0, GA::OptionMenuSeVolume);
        }
        else
            GameMenu_SetWhere(GameMenuWhere::OptionsTab);
        PlayOptionSounds(ctx, base, self, GameMenu_TakeSounds());
        return;
    }

    s_onOurTab = false;
    const uint32_t tabBefore = Read32(self + 0xFC);
    PPC_ORIGINAL(OptionMenuUpdate);
    const uint32_t stateAfter = Read32(self + 0x8C);
    // Right on the game's last tab (which the game ignores) moves onto ours
    if (state == 3 && stateAfter == 3 && tabBefore == (uint32_t)(tabs - 1) && Read32(self + 0xFC) == tabBefore &&
        Pressed(ctx, base, self + 0x178, kPadRight))
    {
        s_onOurTab = true;
        GameMenu_SetWhere(GameMenuWhere::OptionsTab);
        OptionsTabGlow(ctx, base, self, false);
        PlaySe(ctx, base, self, GA::OptionMenuSeTable, 1, GA::OptionMenuSeVolume);
        return;
    }
    if (state == 0 && stateAfter == 1) GameMenu_OptionsIntroStarted();
    // our icon stays through the exit (state 4: the game fades the screen out, then frees the menu)
    if (stateAfter >= 1 && stateAfter <= 4)
        GameMenu_SetWhere(stateAfter == 4 && s_leftFromOurTab ? GameMenuWhere::OptionsTab : GameMenuWhere::OptionsIcons);
    else
        GameMenu_SetWhere(GameMenuWhere::None);
}

// Pause menu (in a stage). View / Back while it takes input opens our page over it.
PPC_OVERRIDE(PauseMenuUpdate)
{
    const uint32_t self = ctx.r[3], dtPtr = ctx.r[4];
    if (!GameMenu_Enabled())
    {
        PPC_ORIGINAL(PauseMenuUpdate);
        return;
    }
    GameMenu_AdvanceClock(ReadF32(dtPtr));
    const uint32_t state = Read32(self + 0xA8);
    if (GameMenu_Where() == GameMenuWhere::PausePage)
    {
        const float dt = ReadF32(dtPtr);
        StepPadAndScene(ctx, base, self + 0xB8, Read32(self + 0x50), dt);
        GameMenu_PushButtons(Buttons(ctx, base, self + 0xB8));
        PlayPauseSounds(ctx, base, self, GameMenu_TakeSounds());
        GameMenu_SetWhere(GameMenu_TakeClosed() ? GameMenuWhere::PausePrompt : GameMenuWhere::PausePage);
        return;
    }
    if (state == 2 && GameMenu_TakePausePageRequest())
    {
        const float dt = ReadF32(dtPtr);
        StepPadAndScene(ctx, base, self + 0xB8, Read32(self + 0x50), dt);
        GameMenu_SetWhere(GameMenuWhere::PausePage);
        PlaySe(ctx, base, self, GA::PauseMenuSeTable, 2, GA::PauseMenuSeVolume);
        return;
    }
    PPC_ORIGINAL(PauseMenuUpdate);
    // Our prompt follows the menu's intro (states 0-1) and its decide blink / outro (3-4).
    // Read the state after the original only below 3: in state 4 it may already have removed
    // itself.
    GameMenuWhere where = GameMenuWhere::PauseClosing;
    if (state <= 2)
    {
        const uint32_t after = Read32(self + 0xA8);
        where = after == 2 ? GameMenuWhere::PausePrompt : after <= 1 ? GameMenuWhere::PauseOpening : GameMenuWhere::PauseClosing;
    }
    GameMenu_SetWhere(where);
}
