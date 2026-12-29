#pragma once
// The game window. gx/video.cpp renders into it with Direct3D 11; the platform owns the
// window itself, its events and its thread (Windows: a window thread; Linux: the main
// thread, see Platform_RunGame).

// Creates and shows the window (client area width x height, or fullscreen on the
// desktop's resolution). Called once, from the game thread.
bool Window_Create(int width, int height, bool fullscreen);
// What DXGI takes as the HWND (Windows: the HWND; dxvk-native: the SDL_Window*).
void* Window_Handle();
// Size of the area the swap chain covers, in pixels.
void Window_ClientSize(int& width, int& height);
// A7x: log every live SDL window in-process (for compositor cross-check).
void Window_AuditLog(const char* tag);
// The client area changed size since the last call (the swap chain needs resizing).
bool Window_TakeResized();
// Settings changed while the game runs; safe from any thread.
void Window_SetFullscreen(bool on);
void Window_SetSize(int width, int height);
// Writes the last windowed client size + maximized flag into config.ini (no-op while fullscreen).
// Called on the window thread when the window closes. While the overlay exists the save is
// handed to the render thread (Window_ServicePersist), which owns the settings UI and so
// cannot be editing g_config at the same time.
void Window_PersistSize();
// Render thread, once per overlay frame before the UI is built: performs a pending
// Window_PersistSize request.
void Window_ServicePersist();
// Maximize / restore the windowed game window (ignored while fullscreen).
void Window_SetMaximized(bool on);
// The window has the keyboard focus (keyboard/mouse input and rumble are only used then).
bool Window_Focused();
// Mouse cursor in some fixed coordinate space (it changes only when the mouse moves).
bool Window_Cursor(int& x, int& y);
// The cursor position (from Window_Cursor) in the client area: 0..1 each; false outside.
bool Window_CursorInClient(int x, int y, float& u, float& v);
// Host display mode refresh rate for the window's monitor (Hz). 0 if unknown.
float Window_DisplayRefreshHz();
