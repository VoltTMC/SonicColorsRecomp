#pragma once
#include <vector>

struct Config;

// Shared setting descriptors: one description per on/off or fixed-choice setting, used by
// both the ImGui settings panel (settings_ui.cpp) and the controller-driven in-game options
// menu. A descriptor carries the label, help text, choices, get/set on g_config, whether a
// change needs a game restart, when the row is shown, and an optional live-apply callback.
// No ImGui in here: the model only reads and writes g_config.
//
// Not descriptors (they need a free-form editor and stay inline in the ImGui panel only):
//   Video    - Video profiles (name field, save/load), Graphics device (adapter list probed
//              at run time).
//   Audio    - Master volume, Remote speaker level (sliders), Output device (device list).
//   Controls - Stick / trigger dead zones (sliders), controller button bindings (12 actions),
//              keyboard and mouse bindings (key capture), input profiles.
//   System   - the whole System tab (language, overlays, backups, hotkeys, paths, updates,
//              diagnostics, save data) is not part of the model yet; only "Show FPS overlay"
//              is, on the Video page, so the in-game menu can offer it.
//
// Controller-menu use:
//   for (const SettingDesc* d : SettingsModel_PageItems(SettingPage::Video)) {
//       draw d->label, SettingsModel_ChoiceLabel(*d, SettingsModel_GetIndex(*d)), and
//       d->needsRestart ? " (restart)" : "";  help text for the selected row is d->help.
//   }
//   on left/right:  SettingsModel_Step(*d, -1 / +1, /*inGame*/ true);   // sets, applies, saves
//   on closing:     if (SettingsModel_RestartNeeded()) { ask to restart; SettingsModel_ClearRestartNeeded(); }
// Re-fetch the page items after a change: a change can show or hide other rows.
// The ImGui panel draws every descriptor whatever visible() says (as it always has); only the
// menu hides rows.

enum class SettingPage
{
    Video,
    Audio,
    Controls,
    Count,
};

enum class SettingKind
{
    Toggle,   // bool: index 0 = Off, 1 = On
    Choice,   // one of a fixed list of choices
};

struct SettingChoice
{
    const char* label;
    int value;   // stored in the int field (ignored when the descriptor has its own get/set)
};

struct SettingDesc
{
    const char* key = nullptr;    // stable id, e.g. "vsync" (SettingsModel_Find)
    SettingPage page = SettingPage::Video;
    SettingKind kind = SettingKind::Toggle;
    const char* label = nullptr;
    const char* help = nullptr;

    // Choice: the list. pickableCount = how many leading choices the user can pick (0 = all);
    // the rest are display-only (Graphics preset "Custom").
    const SettingChoice* choices = nullptr;
    int choiceCount = 0;
    int pickableCount = 0;

    // Storage, one of: a bool field (Toggle), an int field holding choices[].value (Choice),
    // or getIndex/setIndex working on choice indices directly.
    bool Config::* boolField = nullptr;
    int Config::* intField = nullptr;
    int (*getIndex)() = nullptr;
    void (*setIndex)(int index) = nullptr;
    // Optional run-time label for a choice (nullptr = use choices[index].label).
    const char* (*choiceLabel)(int index) = nullptr;

    bool needsRestart = false;   // in game, a change asks to restart
    bool restartTag = true;      // show " (restart)" after the label when needsRestart (in game)
    bool (*visible)() = nullptr; // nullptr = always shown
    void (*apply)() = nullptr;   // called right after every change (launcher too), e.g. Perf_SetHostFpsCap
};

const char* SettingsModel_PageName(SettingPage page);   // "Video", "Audio", "Controls"

// All descriptors, in page order then display order.
const std::vector<SettingDesc>& SettingsModel_All();
// The descriptor with this key, or nullptr.
const SettingDesc* SettingsModel_Find(const char* key);
// A page's descriptors in display order; visibleOnly drops rows whose visible() is false.
std::vector<const SettingDesc*> SettingsModel_PageItems(SettingPage page, bool visibleOnly = true);
bool SettingsModel_IsVisible(const SettingDesc& d);

// Choices: Toggle has two ("Off", "On").
int SettingsModel_ChoiceCount(const SettingDesc& d);
int SettingsModel_PickableCount(const SettingDesc& d);
const char* SettingsModel_ChoiceLabel(const SettingDesc& d, int index);
// Current choice index (0 when the stored value matches none of the choices).
int SettingsModel_GetIndex(const SettingDesc& d);
// Writes choice `index` to g_config and runs d.apply. Does not save. Returns true if the
// value changed (false for the current index or a display-only/out-of-range index).
bool SettingsModel_SetIndex(const SettingDesc& d, int index);

// Moves the choice by dir (-1 left, +1 right) over the pickable choices, wrapping around,
// then commits it (SettingsModel_Commit). Returns true if the value changed.
bool SettingsModel_Step(const SettingDesc& d, int dir, bool inGame);

// After any setting change (descriptor or not): saves config.ini, then in game either applies
// the live settings at once or, when needsRestart, records that a restart is needed.
void SettingsModel_Commit(bool inGame, bool needsRestart);
// Re-applies every live-changeable setting from g_config (render thread).
void SettingsModel_ApplyLive();

// A restart-needing setting changed in game since the last clear.
bool SettingsModel_RestartNeeded();
void SettingsModel_ClearRestartNeeded();
