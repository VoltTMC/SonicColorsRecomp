#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Online player-state sync (proof of concept, SMOO-style: each player runs their own game
// and only player state is exchanged; nothing is written back into the game).
//
// One game hosts (UDP, relays every client's state to the others), the rest join it.
// Experimental: off until the player turns it on (config.ini [Netplay] enabled). In a build
// without it (CMake SCR_ONLINE=OFF) netplay_off.cpp replaces the rest and the calls below do nothing.
//
// Settings: config.ini [Netplay] (enabled, mode = off | host | join, address, port, name);
// setting SCR_NET_MODE counts as turning it on. All but enabled are overridable for a second copy on the same PC with SCR_NET_MODE / SCR_NET_ADDR /
// SCR_NET_PORT / SCR_NET_NAME.

// Guest thread: a verified player-shell pointer was seen this frame (PlayerGetPos etc.).
enum class NetShellSource { GetPosPtr, GetPos, GetWorldMtx, BoostTick, BoostEnter, Count };

#ifdef SCR_ONLINE
void Netplay_NotePlayerShell(uint32_t shellEa, NetShellSource src);
// Guest thread, once per sim frame (Perf_OnGuestFrameEnd): reads the local player state.
void Netplay_OnSimFrameEnd();

// Guest thread, after ScnMdlSimple::CalcWorld: picks Sonic's model (the big skinned model
// whose root bone is nearest the local player) to derive the camera view matrix from.
void Netplay_OnCalcWorld(uint32_t scnMdlEa);
// GX thread: an XF write landed at addr..addr+count (keeps the last perspective projection).
void Netplay_OnXfWrite(uint32_t addr, uint32_t count);

bool Netplay_Enabled();

// This PC's address on the local network (the one its default route uses), for players on
// the same network to join; empty when there is no network. Sends nothing.
std::string Netplay_LanAddress();

// World markers for other players, projected into the presented game image
// (rx, ry, rw, rh = its rectangle in window pixels). Render thread.
struct NetScreenMarker
{
    float x = 0, y = 0;       // window pixels (clamped to the image edge when off screen)
    bool onScreen = false;    // false: behind the camera or outside the image
    bool self = false;        // SCR_NET_MARK_SELF=1 test marker on the local player
    uint32_t color = 0;       // 0xAABBGGRR (ImGui)
    std::string name;
    float distance = 0;
};
std::vector<NetScreenMarker> Netplay_ScreenMarkers(float rx, float ry, float rw, float rh);
// Text for the on-screen netplay panel (render thread).
std::vector<std::string> Netplay_OverlayLines();

#else
inline void Netplay_NotePlayerShell(uint32_t, NetShellSource) {}
inline void Netplay_OnSimFrameEnd() {}
inline void Netplay_OnCalcWorld(uint32_t) {}
inline void Netplay_OnXfWrite(uint32_t, uint32_t) {}
#endif
