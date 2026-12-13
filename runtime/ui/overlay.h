#pragma once
#include <cstdint>
#include <d3d11.h>

// In-game settings overlay (Dear ImGui), opened with the controller's View button or F1.
// The game keeps running underneath; while the overlay is open the game sees no input.
// The window's input reaches it through the platform (platform/*/ui.cpp).
void Overlay_Init(void* window, ID3D11Device* device, ID3D11DeviceContext* ctx);
// A6f: Vulkan path (ImGui_ImplVulkan). Call after Vk_Init / VkGx_Init.
void Overlay_InitVulkan(void* window);
bool Overlay_Ready();   // initialised (never during TAS runs)
// Render thread, once per presented frame, with the target (w x h) bound (D3D11).
void Overlay_Render(float w, float h);
// Shared ImGui frame build (FPS / settings / toast). Used by D3D11 and Vulkan submits.
void Overlay_BuildFrame(float w, float h);
// Test aid: a SCR_UI_SHOT_OVERLAY (legacy BKR_*) screenshot is due (may draw off screen).
bool Overlay_ShotPending();
void Overlay_Toggle();
bool Overlay_IsOpen();
// Brief on-screen notice (screenshot saved, controller unplug, …). No-op until Overlay_Init.
void Overlay_Toast(const char* msg, uint32_t durationMs = 2500);
// Asks for a Wii HOME button press (overlay button); read by the gamepad code.
bool Overlay_TakeHomePress();
void Overlay_Shutdown();
