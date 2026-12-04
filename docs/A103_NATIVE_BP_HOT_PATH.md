# A103 — NativeBP hot-path optimisation

## Objective

Reduce CPU spent in BP processing after A102 by removing semantic and generation work for BP writes whose **effective material/pipeline meaning does not change**, while preserving immediate NativeBP ownership and all BP side effects.

## Baseline

Post-A102 (`out/a102_repro/`), matched TR1 RTX showed:

| Cost | ms |
|---|---:|
| topDecode | 9669 |
| BP | 8176 |
| draw | 490.8 |
| Material rebuild | 13.6 |

A103 re-profiled BP itself with `SCR_A103_BP_PROFILE=1` and split it into:

- mask / prepare (`bpPrepareMs`)
- commit (`bpCommitMs`)
- compatibility mirror (`bpMirrorMs`)
- semantic dispatch (`bpSemanticMs`)
- generation bump work (`bpGenMs`)

See `out/a103_repro/{baseline,after}/MEASURE.md`.

## BP role classification

`NativeBP::Classify(reg)`:

| Role | Meaning | Registers |
|---|---|---|
| `Persistent` | continuing semantic state | `00`, `10–1F`, `27–2F`, `40–43`, `E8`, `F1`, `F3`, `F5`, `F6–FD`, `C0–DF` |
| `SideEffect` | externally observable action | `45`, `47`, `48`, `52`, `65`, `66` |
| `Mixed` | write-triggered side effect plus stateful interpretation | `E0–E7` |
| `None` | stored / compatibility-only for current native snapshots | everything else |

### Side-effect rules

- `45/47/48`: PE finish/token remain immediate.
- `52`: EFB copy remains immediate.
- `65`: TLUT upload remains immediate.
- `66`: texture invalidation remains immediate.
- `E0–E7`: konst / TEV color latch side effects remain immediate via `Render_OnBP`; konst writes still revert the stored BP word with `NativeBP::ForceReg(oldValue)`.

## Selected optimisation

A103 adds a default-on `SCR_A103_BP_FASTPATH` (`!= '0'`).

For each changed BP word:

1. Apply exact mask semantics in `PrepareWord`.
2. Store the authoritative 24-bit BP word and update `g_gx.bp` mirror immediately.
3. Compute whether the **effective** material and/or pipeline semantics changed.
4. Skip semantic decode + generation work when neither changed.
5. Preserve all side effects outside NativeBP as before.

### Effective semantic checks

Examples:

- `0x42`: only bit 8 matters (`dstAlphaEnable`).
- `0x43`: only low 3 bits matter (`pixelFormat`).
- `0x41`: only low 16 bits matter (`CMODE0`).
- `0x40`: only low 5 bits matter (`ZMODE`).
- `0xF1`: only fog control bits 20–23 matter.
- `0xF3`: only alpha-test bits 16–23 matter.
- `0xF5`: only low 4 bits matter (`zTexType`).
- `0x27` / `0x28–0x2F`: only active stages matter.
- `0xE0–0xE7`, `0x20/21`, `0x30/31`, many texture-image / viewport-ish regs: no NativeBP semantic state, so NativeBP generation work is skipped entirely.

## Generations and invalidation

A102 used a single `NativeBP::Generation()` for material reuse. A103 keeps immediate BP ownership but refines invalidation:

- `generation`: any semantic BP change.
- `materialGeneration`: only `MaterialSnapshot` dependencies.
- `pipelineGeneration`: only pipeline dependencies.

`CaptureMaterialSnapshot` now keys off `MaterialGeneration()`, preserving A102 reuse correctness while avoiding invalidation from pipeline-only or non-semantic BP traffic.

### Guarantees

- BP word storage remains authoritative and immediate.
- `PrepareWord → Flush → CommitReg` ordering (A98) is unchanged.
- `g_gx.bp` / `bpMaskValue` compatibility mirrors remain correct.
- Side-effect regs still execute even when the written value repeats.
- Material and pipeline caches cannot see stale state: only relevant generations drive reuse.
- Reset / `SyncFromMirror` still invalidate by bumping semantic generations.

## Matched RTX 3080 results (~80 Mi fifo)

| Metric | Baseline mean | After mean | Change |
|---|---:|---:|---:|
| topDecodeMs | 9031.4 | 8663.6 | **-4.1%** |
| bpMs | 7578.7 | 7235.9 | **-4.5%** |
| drawMs | 487.6 | 469.4 | **-3.7%** |
| bpPrepareMs | 48.5 | 47.7 | -1.7% |
| bpCommitMs | 145.3 | 94.3 | **-35.1%** |
| bpMirrorMs | 25.47 | 25.43 | flat |
| bpSemanticMs | 19.54 | 4.84 | **-75.2%** |
| bpGenMs | 15.58 | 2.69 | **-82.8%** |
| semanticNoops | 0 | 32,030 | new |

Interpretation:

- The heavy win is **not** from parsing or mirroring.
- It is from not running semantic decode / generation churn when the effective BP semantic state is unchanged.
- FIFO/BP remains a large cost center overall, but A103 removes a real chunk of redundant NativeBP work.

## Per-register profile highlights

Raw tables:

- `out/a103_repro/baseline_r4_bp_regs.tsv`
- `out/a103_repro/after_r2_bp_regs.tsv`

Notable `after_r2` rows:

| Reg | Why it matters | Result |
|---|---|---|
| `00` | GEN_MODE affects both material and pipeline | 58,314 semantic no-ops skipped; split into 116,672 material vs 35,805 pipeline generation bumps |
| `43` | pixel format | 33,168 semantic no-ops skipped |
| `27` | indirect order only when ind stages active | 8,042 semantic no-ops skipped |
| `29` | TEV order slot | 8,904 semantic no-ops skipped |
| `2A` | TEV order slot | 2,238 semantic no-ops skipped |
| `20/21/30/31` | not NativeBP semantic inputs | semantic/gen work dropped to zero |
| `E0–E7` | mixed side-effect regs | side effects preserved; NativeBP semantic churn removed |

## Tests and builds

New:

- `scr_a103_semantic_fastpath_test`
- `scr_a103_masked_write_fastpath_test`
- `scr_a103_bp_role_classification_test`

Regression:

- Linux: 162 relevant bins OK (`A103`, `A102`, `A101`, `A99`, `A98`, `A97`, `A94–A87`, `A81`, `A5g–A5p` and related snapshot/indexed-XF suites)
- MinGW build: A103 tests OK
- Wine: all three `scr_a103_*` OK

## Runtime / visual validation

- `--vk-smoke` OK
- Three matched after runs: `after_r1`, `after_r2`, `after_r3`
- Canonical after evidence: `out/a103_repro/after/`
- `unsup=0` `a7tAttMiss=0` `a87GxFb=0`
- No device-lost observed
- Screenshots saved in `out/a103_repro/after/*.bmp`

A81 black-rectangle behaviour was preserved (no regression observed during TR1 runtime validation).

## Remaining bottlenecks

Still dominant after A103:

1. top-level decode / `RunCommands`
2. BP command volume itself
3. draw/flush work

The next optimisation should stay inside the measured BP/FIFO path rather than revisiting snapshot reuse.

## Limitations

- Guest VI/XFB softlock remains intermittent (A100/A99/A98 line of work); A103 does **not** fix it.
- Native Windows Vulkan remains **UNVERIFIED**.
- iGPU performance remains **UNVERIFIED**.
