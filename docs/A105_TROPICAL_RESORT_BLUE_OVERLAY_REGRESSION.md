# A105 — Tropical Resort blue overlay regression

**Branch:** `main`  
**Fixes:** A5d `GXInvalidateTexAll` typed BP word packing; IND_IMASK flush-skip value match.

## 1. Observed defect

During Tropical Resort Act 1 outdoor gameplay, a translucent cyan/blue wash covered the 3D scene (HUD largely spared). Center-crop metric `b−rg = B−0.5(R+G)` routinely exceeded 25 (means ~+15…+30, peaks ~50–70) on the A104 tip.

## 2. Reproduction

- RTX 3080 Linux Vulkan, `--fps 0`, `tools/a5q_tr1_enter.txt`, shots from XFB ~1800.
- Evidence: `out/a105_repro/current/`, `out/a105_repro/bisect/iso_baseline/` (bad), `out/a105_repro/after/` (fixed).

## 3. Bisect / first clean vs first bad

| Role | Commit | Notes |
|---|---|---|
| Typo introduced | `caf7a96` (A5d) | `EnqueueBpWord(0x661000/0x661100)` — opt-in HOT |
| Last clean (defaults) | `8fe34b5` (A100) | HOT not default-on |
| First bad (defaults) | `82047a6` (A101) | A5a–A5e default-on; typo becomes live |
| Not causal | A102–A104 | Env isolation: `SCR_A5D_DIRECT_HOT=0` clears wash on A104 tip |

Historical outdoor captures at A101–A103 can look clean by camera chance; env isolation on the A104 binary is definitive: **HOT off → clean; HOT TX_INVAL off → clean; SU/flush-skip alone → still bad**.

## 4. Offending operation

`PPC_OVERRIDE(GXInvalidateTexAll)` typed path:

- Intended: BP `0x66` (TX_INVALTAGS) values `0x1000` then `0x1100` → words **`0x66001000` / `0x66001100`** (SNCP8P `0x66000000+0x1000/0x1100`).
- Bug: **`0x661000` / `0x661100`** → `(word>>24)==0` → `GX_ApplyBpWord` committed **GEN_MODE (reg 0)** with value `0x661000` / `0x661100`, then still ran the `0x66` side-effect switch only when `reg` decoded as `0x66` (it did not). Net: **GEN_MODE corruption** (tev/texgen/cull counts) without TX_INVAL — full-frame TEV/material wash.

Classification: guest/native BP translation bug in the A5d HOT adapter (wrong immediate), not EFB/XFB, not A104 XF skip, not A102 reuse alone.

## 5. Fix

1. **Correct TX_INVAL words** to `0x66001000` / `0x66001100` in `runtime/gx/gfx_direct.cpp`.
2. **IND_IMASK flush-skip** only when shadow valid **and** `NativeBP::Reg(0x0F) == (guestWord & 0xFFFFFF)` (`IndImaskFlushCanSkip`). Pre-A105 skipped on `IsValid` alone (comment claimed “identical”).

Preserves: A97 NativeBP, A102 mat reuse, A103 BP fast path, A104 XF flush skip, A5d HOT for Flush/SU/mask, A81 sticky, Vulkan-only.

## 6. Tests

- `scr_a105_tx_inval_fifo_test` — packing regression (bad `0x661000` vs good `0x66001000`).
- `scr_a105_imask_flush_skip_test` — skip requires value match.

## 7. Validation (RTX 3080)

Three TR1 outdoor runs after fix (`out/a105_repro/after/r{1,2,3}/`):

| Run | late20 cyan>25 | late mean b−rg | Notes |
|---|---:|---:|---|
| r1 | 0 | ~1.6 | `unsup=0` `a7tAttMiss=0` `a87GxFb=0` |
| r2 | 0 | ~1.7 | same |
| r3 | 0 | ~−0.4 | same |

`compatApply=0`. Intermittent A100 VI/XFB softlock unchanged. Native Windows Vulkan / iGPU **UNVERIFIED**.

## 8. Evidence layout

- `out/a105_repro/bisect/` — HOT / sticky / historical comparisons  
- `out/a105_repro/after/MEASURE.md` — counters  
- Screenshots: `worst_preview.png` / `late_preview.png` per run  
