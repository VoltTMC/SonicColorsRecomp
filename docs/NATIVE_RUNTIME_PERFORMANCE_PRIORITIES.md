# A6a — Native Runtime Performance Priorities

**Sources:** A5 profiling reports / env counters (`SCR_A5*_PROFILE`, `VkGx_Draw` notes), GX decode counters, existing benchmark scripts — **not** new long GPU runs during A5q.  
**Rule:** Name ≠ cost. Prefer measured call frequency and CPU samples.

## Evidence classes used

| Class | Examples | Confidence |
|---|---|---|
| Existing A5 CPU / GX counters | BP write volume, XF hash churn, shader compile/cache miss, FIFO decode counts | High for relative rank |
| Static call-graph / override map | `PPC_OVERRIDE` sites, remaining `__imp_GX*` | Medium |
| Visual harness XFB/s | A5q short captures (~3 XFB/s outdoor softlock path) | High for *correctness* bottleneck, not transport |
| Speculation without profile | “Large cpp = slow” | Rejected |

## Priority ranking (post–A5q correctness)

Ranked by **expected benefit × evidence ÷ (risk × complexity)**.

| Rank | Candidate | Cost type | Freq | Risk | Complexity | Benefit | Notes |
|---|---|---|---|---|---|---|---|
| 1 | A5q outdoor visual fix | Correctness | Hot | — | — | Unblocks all GPU opts | Not a “native” mig; **gate** |
| 2 | Reduce FIFO encode/decode on measured SDK hot sites | Transport CPU + mem | High | Med–high | Med | Remove copy/decode | Expand A5 direct adapters only with tests |
| 3 | Promote proven Vulkan host opts (A5l–A5p) | GPU/CPU submit | High outdoor | Med | Med | XFB/s / hitch ↓ | After Phase 0 + isolation matrix |
| 4 | Host disc/NAND readahead | I/O wait | Load spikes | Low | S | Hitch ↓ | Independent of GX |
| 5 | AX→device buffer copies | Audio CPU | Continuous | Med | S–M | Latency/CPU | Keep DSP semantics |
| 6 | XF hash / state equality churn | CPU before draw | High | High if wrong | Med | Submit CPU ↓ | Tied to A5q XF correctness |
| 7 | Shader cache / pipeline churn | Compile stalls | Scene change | Med | Med | Hitch ↓ | After visual truth |
| 8 | Input poll dedupe | Tiny CPU | Per frame | Low | S | Clarity > speed | Low ROI |
| 9 | OS-thread inflate/decode | Wait on fiber | Load | High | H | Hitch ↓ | Ordering-sensitive |
| 10 | HOME RSO recomp | Interp on menu | Menu only | Med | M | Menu CPU | Optional |

## Classification of work types

### Inherently required CPU
- Recompiled gameplay (physics, scripts, AI).  
- Guest-visible OS sync (mutex, MQ, alarms).  
- Correct GX state application and draw ordering.  
- AX command processing that drives audible output.

### Compatibility that can be simplified (B — transport)
- FIFO packet encode then immediate host decode for SDK calls already shadowed.  
- Redundant guest mem copies when host already holds equivalent bytes (FS/audio).  
- Dual graphics backend maintenance cost (D3D11) — leave as legacy, do not invest.

### Host resource management
- Vulkan buffer/texture/pipeline lifetimes (A5q-sensitive).  
- Descriptor and sync waits — profile after correctness.  
- Swapchain present vs guest VI.

### GPU work
- Actual fragment/vertex cost — **do not** chase with lengthy outdoor GPU benches until A5q outdoor character/HUD defects are resolved.

## What not to prioritise

- Binary size of `ppc_recomp.*.cpp` as a runtime signal.  
- Renaming Wii APIs without measured cost.  
- Replacing fiber scheduler “because native threads are faster”.  
- Sample-player audio or dropping DSP HLE.  
- VI Hz changes for “smoother” feel.  
- D3D11 feature parity work.

## Suggested measurement plan (cheap)

1. **CPU:** sample while title→world map→TR1 entry with existing profile env vars; dump top HLE / GX counters.  
2. **GX:** log remaining non-overridden `__imp_GX*` call counts over 30s of gameplay (short, not 700s).  
3. **I/O:** time DI reads during CPK open/stage load.  
4. **Audio:** underrun/drop counters under load.  
5. **GPU:** only after A5q outdoor visual acceptance — then re-run VkGx_Draw / XFB/s matrix.

## Mapping to roadmap phases

| Priority row | Roadmap phase |
|---|---|
| 1 | Phase 0 (A5q) |
| 2 | Phase 5 |
| 3 | Phase 6 |
| 4 | Phase 2 |
| 5 | Phase 3 |
| 6–7 | Phase 6 / post-0 Vulkan |
| 8 | Phase 4 |
| 9 | Phase 8 |
| 10 | Phase 9 |

## Bottom line

Highest **architectural** ROI after correctness: **(a)** measured GX transport thinning, **(b)** host I/O, **(c)** audio device path — all without touching guest simulation timing. Highest **player-visible** GPU wins remain blocked on **A5q outdoor rendering correctness**.
