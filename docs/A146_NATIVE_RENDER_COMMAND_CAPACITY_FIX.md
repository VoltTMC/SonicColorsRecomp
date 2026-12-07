# A146 — NativeRender command capacity

The repeated error is `NativeRender frame: command capacity exceeded` from `Append` in `runtime/render/native_frame.cpp`.

## Owner

`NativeRender::Frame::cmds` is one `std::vector<FrameCommand>` for the open frame. The cap is `kFrameCmdCap` (262144). Each draw, clear, EFB copy, and XFB present takes one slot. The slot is not bytes of GPU command buffer. Vulkan records the command immediately in `VkGx_ExecuteFrameCommand`. The vector is only the not-yet-finished record.

`EndFrame` runs only after a successful `NativeRender_PresentXfb`. Until then the vector keeps every command since the previous present.

## Why it froze

A present that does not succeed never calls `EndFrame`. Draws keep appending. After 262144 records, `Append` rejects every later command, including the next present, so the frame can never close. `renderer.cpp` logs that failure on every draw. The screen stops updating because no present is recorded.

`out/SonicColorsRecomp.log` shows the same sequence: EFB copies and the XFB present fail with `vulkan device previously lost`, then the capacity error repeats. A gap with successful draws and no XFB (the VI softlock path) fills the same vector. Average outdoor frames are a few hundred to a few thousand commands, far under 262144. The cap is hit because the log is not retired, not because one frame needs 262144 GPU commands.

## Fix

After `VkGx_ExecuteFrameCommand` returns, success or failure, `ReleaseExecutedCommand` drops that slot. The caller still gets the execute error. Frame counters and the merged retain table stay until the XFB `EndFrame`. Commands that have not been executed stay in order. A136 early submission and the A124 present fence are unchanged: they run inside the existing execute path, not off this vector.

Invariant: the open vector holds only commands whose execute has not returned. In the sync path that depth is one. A failed present no longer pins every later draw.

## Tests

`scr_a146_native_frame_capacity_test`: tail-only release, order of unreleased commands, 4000 executed clears with the frame still open and `overflowFails == 0`, a failed execute does not keep the slot, the next clear and the XFB present still run. Linux and Wine OK. Regression count **266**.

## Soak

`out/a146_repro/soak_30m.log` — a2g scale 1. The window was closed because the picture froze. That run has **zero** `command capacity exceeded` lines. The freeze starts at:

`vulkan gx present xfb failed: vkQueueSubmit failed (-4) serial=4768`

`-4` is `VK_ERROR_DEVICE_LOST`. The backend latches that and every later draw, EFB copy, and present returns `vulkan device previously lost`. Before that, ~1000 draws were about 56–60 unique XFB/s and heavy views about 27–39. `unsup=0`, `a7tAttMiss=0`, `a87GxFb=0`, `a87IrSkip=0`.

The capacity log no longer wedges the frame after a failed present. This run still froze because the device was lost on present submit. That latch is separate from the command-capacity bug. Win Vulkan / iGPU **UNVERIFIED**.
