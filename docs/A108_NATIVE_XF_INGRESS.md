# A108 — Native Imm XF ingress: fused FIFO BE decode + Forced write

## Summary

Post-A107 TR1 profiling of Imm XF origins and stages showed:

1. **~81%** of Imm XF applies are FIFO opcode `0x10` (mostly top-level; ~7% nested DL).
2. **~19%** are typed `ApplyXf` (A5a `GXLoad*MtxImm` already bypasses FIFO encode).
3. Of Imm XF exclusive staged time, **`Render_Flush` ≈ 90%** when non-identical XF precedes pending geometry; BE convert + identity + write are single-digit percentages.

A108 therefore selects **Option B** (more efficient FIFO big-endian payload path), not Option A (typed bypass): remaining `0x10` traffic is guest FIFO/DL and must retain encoded transport.

Default-on `SCR_A108_XF_IMM_FIFO_BE_FUSE`:

- FIFO/DL `LoadXF`: `memcpy`+`bswap32` convert (safe on misaligned `opcode+5` payloads).
- Single A107 identity probe.
- Non-identical: `NativeTransform::WriteWordsForced` / `WriteRegWordsForced` (no second per-word compare).
- Typed non-identical `GX_ApplyXfImmHost` also uses Forced write when A107 is on.

`SCR_A108_XF_IMM_FIFO_BE_FUSE=0` restores A107 staging (`BE32` + compare `WriteWords`).

## Starting point

- Parent: A107 (`598c85a`) — identical Imm XF early-out.
- A5a/A101 already typed-route Pos/Nrm/Tex Imm SDK loads.
- A104 empty-flush skip; A107 identical skip retained.

## Why not Option A

Matched ~80 Mi after A107:

| Origin | Approx count | Notes |
|---|---:|---|
| FIFO top `0x10` | ~343 k | Guest FIFO — no SDK adapter to redirect |
| FIFO DL `0x10` | ~33 k | Encoded DL must keep wire bytes |
| Typed ApplyXf | ~90 k | Already native ingress |

Display-list recording still uses `PPC_ORIGINAL` / FIFO bytes. Playback must decode BE payloads. Option A cannot remove that work.

## Previous vs new FIFO route

### Previous (non-identical `0x10`)

```
BE32 byte loop → hostWords[16]
  → memcmp (A107)
  → Flush? → WriteWords (per-word compare again) → OnXF
```

### A108

```
memcpy+bswap → hostWords[16]
  → memcmp (A107)
  → Flush? → WriteWordsForced → OnXF
```

Identical path unchanged (A107 early-out). Ordering still through `GX_ApplyXfImmHost` / fused `LoadXF` sharing NativeTransform ownership.

## Ordering / semantics

- A84 watermark / typed readiness unchanged.
- A99 wakeup/drain unchanged.
- Forced write only after identity rejection (or A107 off → compare WriteWords).
- Pending geometry still flushes before mutate (A104 empty skip retained).
- DL recording/playback wire format unchanged.
- Vulkan still consumes `NativeTransform::FloatMem()`.

## Tests

- `scr_a108_xf_imm_fifo_be_fuse_test` — default-on; fused fewer compares; equivalent mem; wire opcode preserved.
- `scr_a108_fifo_typed_xf_ordering_test` — A84 watermark; A107 identical; Forced on mutate.
- `scr_a108_defaults_on_test` — A108 default on.

Linux regression (A108 + A107–A101 + A99/A98/A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p): **201/201 OK**.  
MinGW + Wine: A108/A107/A106/A105 focused exes OK.

## Matched RTX 3080 results

See `out/a108_repro/MEASURE.md`.

- Origin instrumentation proves FIFO dominance; Flush dominates non-identical wall time.
- Matched `xfImmMs` **within noise** (−0.1%) — expected while Flush remains.
- Stage-level: end-of-run `writeMs` **−9.6%**; all FIFO Imm XF `fused`; `forcedWrite ≈ changed`.
- No whole-game FPS claim.
- Visual: late20 cyan gt25=0; `unsup=0`; A106 hash skip 100%; `--vk-smoke` OK.

## Remaining bottlenecks

- Imm XF **`Render_Flush`** when pending geometry must seal before XF mutate (~90% of Imm XF staged time).
- Inclusive BP/`bpOnBpMs` still XFB/presentation-wait dominated.
- VI/XFB softlock intermittent (A98/A99 preserved; not claimed fixed).
- Native Windows Vulkan / iGPU **UNVERIFIED**.
