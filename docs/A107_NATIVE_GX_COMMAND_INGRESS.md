# A107 — Native GX command ingress: Imm XF identical early-out

## Summary

Post-A106 TR1 profiling (exclusive CPU, XFB-present waits separated from BP) showed **immediate XF (`opcode=10` / cat `xfImm`)** as the next measured FIFO decode/dispatch cost that still pays full mutate work on payloads that already match `NativeTransform`.

A107 default-on `SCR_A107_XF_IMM_IDENTICAL_SKIP` short-circuits Imm XF when a host-endian memcmp against `NativeTransform::WordMem()` / `RegWordMem()` shows an identical payload:

- no `Render_Flush`
- no `WriteWords` / `WriteRegWords` walk
- no `Render_OnXF`

Both FIFO `0x10` (`LoadXF`) and typed `ApplyXf` share `GX_ApplyXfImmHost`. When A107 is on, typed Imm XF also uses the A104 empty-flush skip gate (previously typed always flushed).

`SCR_A107_XF_IMM_IDENTICAL_SKIP=0` restores always-mutate Imm XF (and typed always-flush).

## Starting point

- Parent: A106 (`27b9131`) on `main` (EFB dest-RAM Hash64 skip).
- A104 already skips empty Flush on FIFO Imm XF; typed ApplyXf still flushed every time.
- A5i already skips dirty/OnXF for **indexed** XF when identical; Imm XF lacked that parity.
- Aggregate `bpOnBpMs` remains dominated by XFB/presentation GPU waits — not selected.

## Post-A106 profile methodology

Same warmed RTX 3080 Tropical Resort 1 script as A106 (`tools/a107_tr1_bench.sh`, 90 s, match ~80 Mi `fifoIn`). Three baseline runs with A107 off; three matched after runs with A107 on. See `out/a107_repro/MEASURE.md`.

### CPU vs wait distinction

| Signal | Treat as |
|---|---|
| `xfImmMs` / `opcode=10` excl | Imm XF CPU (selected) |
| `bpDispatchMs` / NativeBP prepare | BP CPU |
| `bpOnBpMs` / `xfbMs` / present waits | GPU/presentation — **not** A107 target |
| `topDecodeMs` | Inclusive FIFO+typed decode wall |

## Selected command family

**Immediate XF loads** (FIFO `0x10` + typed `EnqueueXf` / A5a `GXLoad*MtxImm`).

Justification at matched ~80 Mi baseline means:

- `xfImmMs` ≈ **634 ms** exclusive
- ~**52.5%** of Imm XF payloads already identical to NativeTransform
- Existing typed path (`GfxNative_EnqueueXfImm` / A5a direct) already bypasses FIFO for SDK Imm XF; FIFO/DL `0x10` and mutate work remained

Not selected: BP/XFB wait trimming; DL record encode (guest-visible bytes).

## Previous vs new route

### Previous (identical payload)

```
FIFO 0x10 / typed ApplyXf
  → (optional empty Flush skip on FIFO only)
  → WriteWords walk (mirror + compare)
  → Render_OnXF (even when unchanged)
```

### A107 (identical payload)

```
FIFO 0x10 / typed ApplyXf
  → memcmp(NativeTransform, hostWords)
  → early return (note identical + OnXF skip)
```

Changed payloads still Flush (A104/A107 pending rules) → WriteWords → OnXF.

Display-list **recording** still emits guest FIFO bytes via `PPC_ORIGINAL` when `GX_FifoRecordingToRAM()`.

## Ordering / semantics

- Shared `GX_ApplyXfImmHost` — no second semantic handler.
- A84 `s_fifoDecodedW` watermark / typed readiness unchanged.
- A99 GPU wakeup / drain unchanged; synchronous Record→Execute unchanged.
- Identical-while-pending skips Flush safely: XF contents do not change, so sealed pending draws still observe the same `FloatMem()`.
- Guest-memory observation for Imm XF remains at apply time (typed words already host-copied at enqueue; FIFO BE→host before apply).

## Tests

- `scr_a107_xf_imm_identical_skip_test` — default-on; early exit; less work than mutate; typed/FIFO flush gates.
- `scr_a107_fifo_typed_xf_ordering_test` — A84-style ordering; identical pending must not flush; A107-off always OnXF.
- `scr_a107_defaults_on_test` — A107 default on.

Linux regression (A107 + A106–A101 + A99/A98/A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p): **198/198 OK**.  
MinGW: app + A107/A106/A105/A104 focused tests link OK. Wine: six focused exes OK.

## Matched RTX 3080 results

See `out/a107_repro/MEASURE.md`.

- **xfImmMs −12.5%** (633.7 → 554.3 ms)
- Imm XF **flushCall −54.8%** (173 281 → 78 314)
- `op10 avgUs` **−12.6%**; ~245 k OnXF skips / window (~52.5% identical)
- `topDecodeMs` **−6.9%** (includes Imm XF; no whole-game FPS claim)
- Visual: late20 cyan wash gt25=0; `unsup=0` `a7tAttMiss=0` `a87GxFb=0` `compatApply=0`; A106 `hashSkipPct=100%`
- `--vk-smoke` OK

## Remaining bottlenecks

- XFB `PresentXfb` GPU/presentation waits still dominate inclusive BP/`bpOnBpMs`.
- FIFO Imm XF still pays BE convert + ring decode for DL/`0x10` traffic that is not identical.
- Further native ingress candidates: remaining non-direct SDK ops still FIFO-encoding; BP exclusive CPU after wait separation.
- Intermittent guest VI/XFB softlock unresolved (A98/A99 preserved; not claimed fixed).
- Native Windows Vulkan and iGPU **UNVERIFIED**.
