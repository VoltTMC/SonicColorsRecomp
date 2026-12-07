#pragma once
// A7r — Host-native ordered frame command stream.
//
// Records sealed NativeRender operations in guest-visible order. Production path
// still executes each command synchronously (Record → Execute) so VI/XFB timing
// and Sync submission are unchanged. Vulkan consumes FrameCommand payloads —
// never mutable GX / guest memory.
#include "native_operations.h"
#include "native_resource_lifetime.h"

#include <cstdint>
#include <string>
#include <vector>

struct NativeDrawPacket;

namespace NativeRender
{

enum class CmdKind : uint8_t
{
    Draw = 1,
    Clear = 2,
    EfbCopy = 3,
    XfbPresent = 4,
};

// Immutable after successful Record*. Draw payload is referenced only for the
// synchronous Execute call (Sync copies geom during VkGx_DrawPacket); the
// command keeps A7q retains for frame-level identity.
struct FrameCommand
{
    uint8_t schemaVersion = 1;
    uint8_t sealed = 0;
    CmdKind kind = CmdKind::Draw;
    uint8_t executed = 0;
    uint32_t ordinal = 0;
    uint64_t frameId = 0;
    NativeLifetime::RetainTable retains{};

    // Small ops: sealed values owned by the command / frame storage.
    NativeClearRequest clear{};
    NativeEfbCopyRequest efb{};
    NativeXfbPresentRequest xfb{};

    // Draw: non-owning during Execute only; null after sync execute returns.
    const NativeDrawPacket* draw = nullptr;
};

// Soft cap for diagnostics / runaway protection (heap-backed vector).
constexpr uint32_t kFrameCmdCap = 262144;

struct Frame
{
    uint8_t schemaVersion = 1;
    uint8_t open = 0;
    uint8_t sealed = 0; // 1 after EndFrame (typically XFB present)
    uint8_t _pad0 = 0;
    uint64_t frameId = 0;
    uint32_t drawCount = 0;
    uint32_t clearCount = 0;
    uint32_t efbCount = 0;
    uint32_t xfbCount = 0;
    uint32_t nextOrdinal = 0;
    NativeLifetime::RetainTable retains{}; // merged identities for the open frame
    std::vector<FrameCommand> cmds{};

    uint32_t cmdCount() const { return (uint32_t)cmds.size(); }
};

struct FrameStats
{
    uint64_t framesBegun = 0;
    uint64_t framesEnded = 0;
    uint64_t framesCancelled = 0;
    uint64_t cmdsRecorded = 0;
    uint64_t cmdsExecuted = 0;
    uint64_t cmdsDraw = 0;
    uint64_t cmdsClear = 0;
    uint64_t cmdsEfb = 0;
    uint64_t cmdsXfb = 0;
    uint64_t recordFails = 0;
    uint64_t execFails = 0;
    uint64_t overflowFails = 0;
};

const FrameStats& GetFrameStats();
void ResetFrameStats();

Frame& CurrentFrame();
const Frame& LastSealedFrame();

bool BeginFrame(uint64_t frameId = 0); // 0 → auto-increment
bool EndFrame(std::string* error = nullptr);
bool CancelFrame(std::string* error = nullptr);

bool FrameIsOpen();
uint64_t CurrentFrameId();

// Record sealed ops into the open frame (creates frame if needed).
bool RecordDraw(const NativeDrawPacket& packet, FrameCommand& out, std::string* error = nullptr);
bool RecordClear(const NativeClearRequest& req, FrameCommand& out, std::string* error = nullptr);
bool RecordEfbCopy(const NativeEfbCopyRequest& req, FrameCommand& out, std::string* error = nullptr);
bool RecordXfbPresent(const NativeXfbPresentRequest& req, FrameCommand& out, std::string* error = nullptr);

// Sync path: GPU execute already consumed this command. Drop its slot.
// Frame counters and merged retains stay until EndFrame. Unexecuted commands stay.
bool ReleaseExecutedCommand(uint32_t ordinal);

bool ValidateCommand(const FrameCommand& cmd, std::string* error = nullptr);

} // namespace NativeRender

// Vulkan entry: execute one sealed command (immediate Sync path).
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string& error);
// Execute all commands in a sealed frame in order (tests / shutdown helpers).
bool VkGx_ExecuteFrame(const NativeRender::Frame& frame, std::string& error);
