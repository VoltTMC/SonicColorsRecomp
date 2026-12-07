# A147 — Vulkan device loss on Tropical Resort

The first failure is `vkQueueSubmit` inside `Vk_SubmitPresent`, result `-4`
(`VK_ERROR_DEVICE_LOST`). The draw submit immediately before that returns
success. That only means the driver accepted the draw command buffer. The GPU
fault is in work already queued. Later `vulkan device previously lost` lines
are the latch, not a new fault. There is no `command capacity exceeded` in
this failure (that was A146).

## What the GPU reported

`VK_EXT_device_fault` is present on the RTX 3080 and is enabled when the
feature bit is set. `vkGetDeviceFaultInfoEXT` on the lost device returned
success with empty counts and an empty description. The kernel log is the
useful report:

```
NVRM: Xid 13, Graphics Exception: WIDTH CT Violation. Coordinates: (0x140, …)
```

`0x140` is pixel x=320. The same run’s EFB is 640×528 and every recorded
viewport and scissor stayed inside it (`maxRight=640`, `vpOver=0`). The
present command buffer is not the draw that faults. Present submit is the
next `vkQueueSubmit`, which is where the driver surfaces the loss.

Reproduced first-loss submits (draw submit accepted, present submit `-4`):

| Run | Present serial | Sync frame | Xid |
|---|---:|---:|---|
| soak (A146 log) | 4768 | 1 | WIDTH CT |
| after the rejected fence wait | 4783 | 1 | WIDTH CT |
| instrumented | 4822 | 1 | WIDTH CT x=320 |
| instrumented | 4792 | 1 | WIDTH CT x=320 |

Serial `% 3 == 1` because the route is deterministic, not because slot 1 is special.

Waiting every draw-slot fence before rewinding the descriptor pool and XF ring
was tested and did not stop the loss. That wait is not in the tree.

## The command that faults

At present serial 4792 the in-flight EFB copies are the usual 640×480,
160×120 and smaller rects, plus one that is not inside the image:

```
src=290,220 352×196
```

`290+352 = 642`, two pixels past the 640-wide EFB. The same rectangle is then
cleared. `vkCmdBlitImage` / `vkCmdCopyImage` and `vkCmdClearAttachments` with
that span write a color target outside the image. NVIDIA turns that into
Xid 13 and `VK_ERROR_DEVICE_LOST` on a later queue submit. Viewports never
left the EFB, so this is not a scissor bug and not the present blit.

## Fix

`SCR_A147_GPU_FAULT_FIX` defaults on. Set it to `0` to restore the old
unclamped rectangles.

`A147ClampGuestRect` intersects the guest copy with the 640×528 EFB before
the destination image is sized and before the snap blit, depth copy, and
format draw. `A147ClampPixelSpan` does the same for the clear rectangle.
An empty intersection skips the copy or the clear. A124’s draw fence before
present submit, A135’s deferred present wait, A136’s early submit chunk, and
the A146 command-slot release are unchanged.

Invariant: a blit, image copy, or attachment clear recorded by the GX backend
stays inside the color or depth image it names.

## Capture

On the first `-4`, `Vk_NoteDeviceLost` writes
`out/a147_repro/device_fault/first_loss.txt` and, when the extension was
enabled, queries `vkGetDeviceFaultInfoEXT` before the device is destroyed.
The file includes the recent submit ring (early draw, draw flush, present)
and the recent EFB-copy rectangles. A later `-4` does not replace that
record. A failed present is still a failed present.

## Tests

`scr_a147_device_lost_latch_test`: the first `-4` is stored once and later
`-4` results do not replace it; the 290×352 copy clamps to width 350; a
clear span ending at 642 clamps to 640; an in-bounds rect is unchanged.
Linux and Wine. Regression count **267**.

## Gameplay

Unclamped, the a2g scale-1 route loses the device around present serial
4768–4822, during the heavy outdoor section (~2000 draws/XFB).

Clamped, two a2g runs were still presenting at frame 8701 (200s timeout) and
frame 7801 (180s timeout). No `VK_ERROR_DEVICE_LOST`, no Xid 13, no capacity
error. A third run guest-softlocked at frame 3601 with no GPU exception
(the existing VI stall, not device loss). Heavy views stayed about 27–39
unique XFB/s. The 60 FPS guest-gap work is still open. Win Vulkan / iGPU
**UNVERIFIED**.
