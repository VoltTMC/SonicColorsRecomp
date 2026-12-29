#pragma once
// Between netplay.cpp (state sync) and netplay_puppet.cpp (second Sonic draws). Guest thread.
#include <cstdint>
#include <string>

struct PoseMtx3x4;

struct NetPose
{
    float pos[3]{};
    float rot[9]{};   // rows of the body +0x74 rotation (columns = local axes in world)
};

constexpr int kNetMaxBones = 128;   // Sonic's body: 78
constexpr int kNetMaxDrawn = 6;

// Animation: the body model's bone world matrices relative to the player transform
// (W_player⁻¹ · World[bone mtxID]), in ResMdl node-dictionary order, plus which player
// models were drawn (body, spin ball, eyes, …) with their root relative to the player.
// Models are keyed by ResMdl name hash + instance (same-name models ordered by their
// player-relative X), which is the same on every machine.
struct NetBonePose
{
    uint32_t seq = 0;                 // send sequence of the bones (interpolation)
    uint32_t modelKey = 0;            // key of the model the bones belong to (the body)
    uint16_t count = 0;               // 0: no bone data
    float local[kNetMaxBones][12]{};
    uint8_t drawnCount = 0;
    uint32_t drawnKeys[kNetMaxDrawn]{};
    float drawnRel[kNetMaxDrawn][12]{};   // W_player⁻¹ · World[root] of each drawn model
    // Node visibility (ResNode flags 0x100) of each drawn model, bit per node in node-dict
    // order. The game hides the body during the spin ball this way, and the flags live in the
    // shared ResMdl, so each puppet draw applies its own.
    uint8_t drawnVis[kNetMaxDrawn][kNetMaxBones / 8]{};
};

struct NetPuppetTarget
{
    uint32_t id = 0;
    uint32_t color = 0;    // the player's colour, ImGui ABGR (markers and fur)
    NetPose pose;
    NetBonePose bones;
};

// Once per sim frame, after the local state is read. sonicScn: Sonic's ScnMdlSimple (0 if
// unknown); bodyEa: local player body (0 when not in a stage); targets: other players in
// the same stage.
void NetPuppet_OnFrame(uint32_t sonicScn, uint32_t bodyEa, const NetPuppetTarget* targets, int count);
// The local bones and drawn models from the frame NetPuppet_OnFrame just closed.
bool NetPuppet_LocalBones(NetBonePose& out);
std::string NetPuppet_DebugLine();
// True for a ScnMdl whose model is a character model (chr_*: Sonic, his wisp forms).
bool NetPuppet_IsCharacterModel(uint32_t scnMdlEa);
uint32_t Netplay_LocalColor();   // this player's colour as others see it, ImGui ABGR
uint32_t Netplay_LocalChosenColor();   // the same, only if chosen in settings; 0: automatic
// Every ScnMdlSimple after CalcWorld (to find the models attached to the player).
void NetPuppet_OnCalcWorld(uint32_t scnMdlEa);
// Camera view matrix from this frame's first player-model draw, if there was one.
bool NetPuppet_TakeView(PoseMtx3x4& view);
