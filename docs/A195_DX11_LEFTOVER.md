# A195 — Remove Vulkan-only leftover tax vs DX11

## What was still “extra”

After A190–A194 (same A4A draw shape), mid unique ~58 vs DX11 ~60. PROF mid
window showed:

| Tax | DX11 shape | Vulkan leftover |
|-----|------------|-----------------|
| Flush prep sticky | change-detect mat/pipe | **xfRegGen gate** forced full CaptureMaterialSnapshot when only XF ambient/material regs churned (FillVS already refreshes those) |
| EFB→tex | direct blit | Seal/Record/FrameCommand wrap (tried direct; **raised** bpOnBp — reverted) |
| nest bpOnBp | EFB copies | Same guest 0x52 volume — real GPU copies, not removable ceremony |

## Landed

- **A140**: under A160, do **not** require `xfRegGen` match (`SCR_A195_DX11_LEFTOVER`, default on). Mid-window prepPct **37% → ~64%**.
- Direct EFB→tex bypass: first try measured worse bpOnBp (mid gate) — reverted here;
  re-landed as **A197** with EndFrame + fingerprint kept, gated on heavy unique.

## Matched evidence (RTX 3080, scale 3, noprof)

`out/a154_phase/s3_a195*`. Mid still **~56–59** (best 59.0); heavy **~19.8**. Remaining
~1–2 unique vs DX11 mid-60 is nest EFB/BP volume shared with the guest FIFO, not
a second architecture.
