#pragma once
// The recomp's settings inside the game's own menus (docs/INGAME_OPTIONS_RE.md):
//  - a fifth tab after the four round icons of the title-screen Options menu;
//  - a "Settings" prompt in the pause menu (View / Back opens it).
// Both open the same page: the Video, Audio and Controls settings of settings_model.h in one
// list, drawn with the game's own art (game_ui_assets_gpu.h).
//
// Two threads take part. The guest thread runs the menu hooks (game_menu_hooks.cpp): it reads
// the game's controller state with the game's own pad helper and plays the game's sounds. The
// render thread draws (GameMenu_Draw, from the overlay's ImGui frame) and owns the page's cursor
// and every settings change. They talk only through the functions below.
#include <cstdint>

enum class GameMenuWhere : uint32_t
{
    None,          // nothing of ours on screen
    OptionsIcons,  // the Options menu is up: draw our fifth icon (not selected)
    OptionsTab,    // our icon is selected at the Options top level
    OptionsPage,   // our page is open from the Options menu
    PausePrompt,   // the pause menu takes input: draw the "Settings" prompt
    PausePage,     // our page is open from the pause menu
    PauseOpening,  // the pause menu's intro: the prompt comes in with it (no input yet)
    PauseClosing,  // the pause menu's decide blink / outro: the prompt goes out with it
};

// Buttons, from the game's pad helper (guest thread → render thread)
enum : uint32_t
{
    kGameMenuUp = 1u << 0,
    kGameMenuDown = 1u << 1,
    kGameMenuLeft = 1u << 2,
    kGameMenuRight = 1u << 3,
    kGameMenuA = 1u << 4,
    kGameMenuB = 1u << 5,
};

// Sounds the render thread asks for (played by the guest thread with the game's own sounds)
enum : uint32_t
{
    kGameMenuSeCursor = 1u << 0,
    kGameMenuSeDecide = 1u << 1,
    kGameMenuSeCancel = 1u << 2,
};

// Off with SCR_GAME_MENU=0: the hooks call the game's code only.
bool GameMenu_Enabled();

// ---- guest thread ----
void GameMenu_SetWhere(GameMenuWhere where);
GameMenuWhere GameMenu_Where();
// The number of game tabs the Options menu shows (2 or 4): our icon goes after the last one.
void GameMenu_SetGameTabs(int tabs);
void GameMenu_PushButtons(uint32_t pressed);
uint32_t GameMenu_TakeSounds();
// The page was closed (B, or the restart prompt answered): the hook returns to where it was.
bool GameMenu_TakeClosed();
// The Options menu's setup has run and its icons' intro starts (option_icon Intro_Anim_<n>)
void GameMenu_OptionsIntroStarted();
// The dt (seconds) a menu update got: our animations run on this clock, as the game's do.
void GameMenu_AdvanceClock(float dt);
// The game's screen fade over everything it draws (0 clear .. 1 black). Our things draw over
// the game's picture, so they take it on themselves.
void GameMenu_SetScreenFade(float black);

// ---- any thread ----
// View / Back was pressed while the pause menu takes input: open our page (true = taken; the
// overlay is not toggled).
bool GameMenu_RequestPausePage();
bool GameMenu_TakePausePageRequest();

// ---- render thread ----
// Something of ours is on screen this frame (the overlay must build a frame for it).
bool GameMenu_WantsDraw();
// Draws into the current ImGui frame (window size w x h).
void GameMenu_Draw(float w, float h);
// The big menu font (set by the overlay at init; nullptr = the default font).
struct ImFont;
void GameMenu_SetFont(ImFont* font);
