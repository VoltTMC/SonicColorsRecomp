#pragma once

struct SDL_Renderer;

// Test aid: saves the current SDL renderer target as a BMP (UI screenshots for
// automated checks, see SCR_UI_SHOT / BKR_UI_SHOT in launcher.cpp).
bool UI_SaveRendererTarget(SDL_Renderer* renderer, const char* path);
