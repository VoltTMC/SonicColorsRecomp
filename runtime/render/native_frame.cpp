#include "native_frame.h"
#include "gx/native_render.h"

#include <cstring>

namespace NativeRender
{
namespace
{
FrameStats s_stats{};
Frame s_current{};
Frame s_lastSealed{};
uint64_t s_nextFrameId = 1;

bool EnsureOpen(std::string* error)
{
    if (s_current.open) return true;
    if (!BeginFrame(0))
    {
        if (error) *error = "NativeRender frame: begin failed";
        return false;
    }
    return true;
}

bool MergeRetains(NativeLifetime::RetainTable& dst, const NativeLifetime::RetainTable& src,
                  std::string* error)
{
    if (!src.sealed) return true;
    for (uint8_t i = 0; i < src.count; i++)
    {
        if (dst.count >= NativeLifetime::kMaxRetains)
        {
            // Frame-level merge is best-effort beyond capacity; command retains remain.
            break;
        }
        bool found = false;
        for (uint8_t j = 0; j < dst.count; j++)
        {
            if (dst.items[j].kind == src.items[i].kind && dst.items[j].id == src.items[i].id)
            {
                found = true;
                break;
            }
        }
        if (found) continue;
        dst.items[dst.count++] = src.items[i];
    }
    dst.schemaVersion = 1;
    dst.sealed = 1;
    (void)error;
    return true;
}

bool Append(FrameCommand&& cmd, FrameCommand& out, std::string* error)
{
    if (!EnsureOpen(error))
    {
        s_stats.recordFails++;
        return false;
    }
    if (s_current.cmds.size() >= kFrameCmdCap)
    {
        s_stats.overflowFails++;
        s_stats.recordFails++;
        if (error) *error = "NativeRender frame: command capacity exceeded";
        return false;
    }
    cmd.ordinal = s_current.nextOrdinal++;
    cmd.frameId = s_current.frameId;
    cmd.sealed = 1;
    if (!ValidateCommand(cmd, error))
    {
        s_stats.recordFails++;
        return false;
    }
    if (!MergeRetains(s_current.retains, cmd.retains, error))
    {
        s_stats.recordFails++;
        return false;
    }
    s_current.cmds.push_back(cmd);
    switch (cmd.kind)
    {
    case CmdKind::Draw: s_current.drawCount++; s_stats.cmdsDraw++; break;
    case CmdKind::Clear: s_current.clearCount++; s_stats.cmdsClear++; break;
    case CmdKind::EfbCopy: s_current.efbCount++; s_stats.cmdsEfb++; break;
    case CmdKind::XfbPresent: s_current.xfbCount++; s_stats.cmdsXfb++; break;
    }
    s_stats.cmdsRecorded++;
    out = s_current.cmds.back();
    return true;
}
} // namespace

bool ReleaseExecutedCommand(uint32_t ordinal)
{
    if (!s_current.open || s_current.cmds.empty()) return false;
    FrameCommand& back = s_current.cmds.back();
    if (back.ordinal != ordinal) return false;
    back.draw = nullptr;
    back.executed = 1;
    s_current.cmds.pop_back();
    return true;
}

const FrameStats& GetFrameStats() { return s_stats; }

void ResetFrameStats()
{
    s_stats = {};
    s_current = {};
    s_lastSealed = {};
    s_nextFrameId = 1;
}

Frame& CurrentFrame() { return s_current; }
const Frame& LastSealedFrame() { return s_lastSealed; }
bool FrameIsOpen() { return s_current.open != 0; }
uint64_t CurrentFrameId() { return s_current.open ? s_current.frameId : 0; }

bool BeginFrame(uint64_t frameId)
{
    if (s_current.open)
    {
        // End previous without present (tests) — cancel-style close preserving counts.
        s_current.sealed = 1;
        s_lastSealed = s_current;
        s_stats.framesEnded++;
    }
    s_current = {};
    s_current.schemaVersion = 1;
    s_current.open = 1;
    s_current.frameId = frameId ? frameId : s_nextFrameId++;
    if (frameId && frameId >= s_nextFrameId) s_nextFrameId = frameId + 1;
    s_stats.framesBegun++;
    return true;
}

bool EndFrame(std::string* error)
{
    if (!s_current.open)
    {
        if (error) *error = "NativeRender frame: no open frame";
        return false;
    }
    s_current.open = 0;
    s_current.sealed = 1;
    // Keep sealed summary + retains; drop per-cmd payload storage (draw ptrs already
    // ephemeral after Sync execute). Counts remain for diagnostics.
    s_lastSealed = s_current;
    s_lastSealed.cmds.clear();
    s_lastSealed.cmds.shrink_to_fit();
    s_stats.framesEnded++;
    s_current = {};
    NativeLifetime::PruneGenerations(); // keep the generation registry bounded
    return true;
}

bool CancelFrame(std::string* error)
{
    if (!s_current.open)
    {
        if (error) *error = "NativeRender frame: no open frame";
        return false;
    }
    s_current = {};
    s_stats.framesCancelled++;
    return true;
}

bool ValidateCommand(const FrameCommand& cmd, std::string* error)
{
    if (cmd.schemaVersion != 1 || !cmd.sealed)
    {
        if (error) *error = "frame command not sealed";
        return false;
    }
    if (!cmd.retains.sealed || !NativeLifetime::ValidateRetains(cmd.retains, error))
    {
        if (error && error->empty()) *error = "frame command retains invalid";
        return false;
    }
    switch (cmd.kind)
    {
    case CmdKind::Draw:
        // draw pointer required only at execute time.
        return true;
    case CmdKind::Clear:
        if (!cmd.clear.target || !cmd.clear.target->sealed)
        {
            if (error) *error = "clear missing sealed target";
            return false;
        }
        return true;
    case CmdKind::EfbCopy:
        if (!cmd.efb.sourceTarget || !cmd.efb.sourceTarget->sealed)
        {
            if (error) *error = "efb copy missing sealed source target";
            return false;
        }
        return true;
    case CmdKind::XfbPresent:
        return true;
    default:
        if (error) *error = "unknown frame command kind";
        return false;
    }
}

bool RecordDraw(const NativeDrawPacket& packet, FrameCommand& out, std::string* error)
{
    out = {};
    if (!packet.sealed || !NativeRender_DrawPacketIsComplete(packet))
    {
        s_stats.recordFails++;
        if (error) *error = "RecordDraw: incomplete packet";
        return false;
    }
    if (!EnsureOpen(error))
    {
        s_stats.recordFails++;
        return false;
    }
    // Merge full packet retains into the frame; command stores a compact marker.
    if (!MergeRetains(s_current.retains, packet.resourceRetains, error))
    {
        s_stats.recordFails++;
        return false;
    }
    FrameCommand cmd{};
    cmd.schemaVersion = 1;
    cmd.kind = CmdKind::Draw;
    cmd.draw = &packet;
    cmd.retains.schemaVersion = 1;
    cmd.retains.sealed = 1;
    const uint64_t id = NativeLifetime::MixId((uint64_t)(uintptr_t)packet.draw, packet.indexCount);
    uint64_t gen = NativeLifetime::CurrentGeneration(NativeLifetime::Kind::DrawCommand, id);
    if (gen == 0) gen = NativeLifetime::NextGeneration(NativeLifetime::Kind::DrawCommand, id);
    cmd.retains.items[0] = {NativeLifetime::Kind::DrawCommand, {}, id, gen};
    cmd.retains.count = 1;
    cmd.sealed = 1;
    return Append(std::move(cmd), out, error);
}

bool RecordClear(const NativeClearRequest& req, FrameCommand& out, std::string* error)
{
    out = {};
    if (!req.target || !req.target->sealed)
    {
        s_stats.recordFails++;
        if (error) *error = "RecordClear: missing sealed render target";
        return false;
    }
    if (!EnsureOpen(error))
    {
        s_stats.recordFails++;
        return false;
    }
    FrameCommand cmd{};
    cmd.schemaVersion = 1;
    cmd.kind = CmdKind::Clear;
    cmd.clear = req;
    cmd.retains.schemaVersion = 1;
    cmd.retains.sealed = 1;
    // A7t: retain exact colour/depth attachments + target + frame-op marker.
    uint8_t n = 0;
    const uint64_t rtId = NativeLifetime::MixId(req.target->targetId, req.target->generation);
    uint64_t rtGen = NativeLifetime::CurrentGeneration(NativeLifetime::Kind::RenderTarget, rtId);
    if (rtGen == 0) rtGen = NativeLifetime::NextGeneration(NativeLifetime::Kind::RenderTarget, rtId);
    cmd.retains.items[n++] = {NativeLifetime::Kind::RenderTarget, {}, rtId, rtGen};
    if (req.target->color.acquired)
        cmd.retains.items[n++] = {NativeLifetime::Kind::ColorAttachment, {}, req.target->color.imageId,
                                  req.target->color.generation};
    if (req.target->depth.acquired)
        cmd.retains.items[n++] = {NativeLifetime::Kind::DepthAttachment, {}, req.target->depth.imageId,
                                  req.target->depth.generation};
    const uint64_t id = NativeLifetime::MixId((uint64_t)req.x0 << 32 | (uint32_t)req.y0,
                                              (uint64_t)req.x1 << 32 | (uint32_t)req.y1);
    uint64_t gen = NativeLifetime::CurrentGeneration(NativeLifetime::Kind::FrameOp, id);
    if (gen == 0) gen = NativeLifetime::NextGeneration(NativeLifetime::Kind::FrameOp, id);
    cmd.retains.items[n++] = {NativeLifetime::Kind::FrameOp, {}, id, gen};
    cmd.retains.count = n;
    cmd.sealed = 1;
    if (!MergeRetains(s_current.retains, cmd.retains, error))
    {
        s_stats.recordFails++;
        return false;
    }
    return Append(std::move(cmd), out, error);
}

bool RecordEfbCopy(const NativeEfbCopyRequest& req, FrameCommand& out, std::string* error)
{
    out = {};
    if (!req.sourceTarget || !req.sourceTarget->sealed)
    {
        s_stats.recordFails++;
        if (error) *error = "RecordEfbCopy: missing sealed source target";
        return false;
    }
    if (!EnsureOpen(error))
    {
        s_stats.recordFails++;
        return false;
    }
    FrameCommand cmd{};
    cmd.schemaVersion = 1;
    cmd.kind = CmdKind::EfbCopy;
    cmd.efb = req;
    cmd.retains.schemaVersion = 1;
    cmd.retains.sealed = 1;
    uint8_t n = 0;
    const uint64_t rtId =
        NativeLifetime::MixId(req.sourceTarget->targetId, req.sourceTarget->generation);
    uint64_t rtGen = NativeLifetime::CurrentGeneration(NativeLifetime::Kind::RenderTarget, rtId);
    if (rtGen == 0) rtGen = NativeLifetime::NextGeneration(NativeLifetime::Kind::RenderTarget, rtId);
    cmd.retains.items[n++] = {NativeLifetime::Kind::RenderTarget, {}, rtId, rtGen};
    if (req.sourceTarget->color.acquired)
        cmd.retains.items[n++] = {NativeLifetime::Kind::ColorAttachment, {},
                                  req.sourceTarget->color.imageId,
                                  req.sourceTarget->color.generation};
    if (req.sourceTarget->depth.acquired)
        cmd.retains.items[n++] = {NativeLifetime::Kind::DepthAttachment, {},
                                  req.sourceTarget->depth.imageId,
                                  req.sourceTarget->depth.generation};
    const uint64_t id = NativeLifetime::MixId(req.destKey, req.ramHash);
    uint64_t gen = NativeLifetime::CurrentGeneration(NativeLifetime::Kind::TexImage, id);
    if (gen == 0) gen = NativeLifetime::NextGeneration(NativeLifetime::Kind::TexImage, id);
    cmd.retains.items[n++] = {NativeLifetime::Kind::TexImage, {}, id, gen};
    cmd.retains.count = n;
    cmd.sealed = 1;
    if (!MergeRetains(s_current.retains, cmd.retains, error))
    {
        s_stats.recordFails++;
        return false;
    }
    return Append(std::move(cmd), out, error);
}

bool RecordXfbPresent(const NativeXfbPresentRequest& req, FrameCommand& out, std::string* error)
{
    out = {};
    FrameCommand cmd{};
    cmd.schemaVersion = 1;
    cmd.kind = CmdKind::XfbPresent;
    cmd.xfb = req;
    cmd.retains.schemaVersion = 1;
    cmd.retains.sealed = 1;
    const uint64_t id = NativeLifetime::MixId((uint64_t)req.sx << 32 | (uint32_t)req.sy,
                                              (uint64_t)req.sw << 32 | (uint32_t)req.sh);
    uint64_t gen = NativeLifetime::CurrentGeneration(NativeLifetime::Kind::FrameOp, id);
    if (gen == 0) gen = NativeLifetime::NextGeneration(NativeLifetime::Kind::FrameOp, id);
    cmd.retains.items[0] = {NativeLifetime::Kind::FrameOp, {}, id, gen};
    cmd.retains.count = 1;
    cmd.sealed = 1;
    return Append(std::move(cmd), out, error);
}

} // namespace NativeRender
