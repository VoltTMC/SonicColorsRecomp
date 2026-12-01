#pragma once
#include <cstdint>

// In-game settings overlay (Dear ImGui), opened with the controller's View button or F1.
// The game keeps running underneath; while the overlay is open the game sees no input.
// The window's input reaches it through the platform (platform/*/ui.cpp).
// A7v: in-game overlay is Vulkan-only (Overlay_InitVulkan / overlay_vk).
void Overlay_InitVulkan(void* window);
bool Overlay_Ready();   // initialised (never during TAS runs)
// Shared ImGui frame build (FPS / settings / toast). Used by Vulkan submit.
void Overlay_BuildFrame(float w, float h);
// Test aid: a SCR_UI_SHOT_OVERLAY (legacy BKR_*) screenshot is due (may draw off screen).
bool Overlay_ShotPending();
void Overlay_Toggle();
bool Overlay_IsOpen();
// Brief on-screen notice (screenshot saved, controller unplug, …). No-op until Overlay_InitVulkan.
void Overlay_Toast(const char* msg, uint32_t durationMs = 2500);
// Asks for a Wii HOME button press (overlay button); read by the gamepad code.
bool Overlay_TakeHomePress();
void Overlay_Shutdown();
