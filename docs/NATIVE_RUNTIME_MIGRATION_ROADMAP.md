# A6a — Native Runtime Migration Roadmap

**Depends on:** `docs/NATIVE_RUNTIME_ARCHITECTURE_AUDIT.md`  
**Base tip:** `b10809c` (A5q)  
**Rule:** No speculative rewrites in A6a. Implement only after review + after A5q gates where noted.

## Target architecture (intended end state)

1. **Gameplay:** recompiled x86-64 DOL only — no PPC interpreter on hot paths.  
2. **Services:** thin guest ABI adapters over host FS, audio device, input, threads-for-independent-work.  
3. **Graphics:** Vulkan sole GPU backend; GX state canonical; FIFO/DL only where encoded semantics are required; direct SDK→state where measured safe.  
4. **Timing:** guest-correct simulation; host-owned present; VI/XFB retained only as needed.  
5. **No** duplicate host/guest state, no intermediate graphics API, no gameplay engine rewrite.

## Recommended migration order

Phases are **sequential where dependent**; items marked ∥ may proceed in parallel after their gate.

| Phase | Name | Gate | Goal | Risk |
|---|---|---|---|---|
| **0** | A5q correctness | Open PR #11 outdoor visual acceptance | Stable Vulkan truth for draws/textures/XF/EFB | — |
| **1** | Vulkan-as-default | Phase 0 outdoor still open | **Done A6e:** Vulkan default; D3D11 explicit only; no silent fallback | Low |
| **2** | Host I/O efficiency ∥ | None (isolated) | **Done A6b/A6d:** buffered `host_io` + bounded async DI workers; ordered MQ; CPK override unchanged | Low–med |
| **3** | Audio host path ∥ | Timing regression tests | **Done A6c:** Reduce AX→device copies; keep DSP HLE contract | Med |
| **4** | Input path cleanup ∥ | Pad ABI tests | Single SDL→PAD/WPAD status pipeline | Low |
| **5a** | Native draw boundary | A7a docs + seal | **Done A7a:** host XF seal + `NativeRender_SubmitDraw`; DL/FIFO kept | Low |
| **5b** | Geom ownership | A7a | **Done A7b:** vert/index ping-pong seal; Sync unchanged | Low |
| **5c** | Tex/sampler ownership | A7b | **Done A7c:** host pixel cache + sealed sampler values; A5q preserved | Low–med |
| **5d** | Material/shader-key ownership | A7c | **Done A7d:** canonical VSKey/PSKey cache + per-draw params; Sync unchanged | Low |
| **5** | GX transport expansion | Phase 0 + decode profiles | More measured `PPC_OVERRIDE` direct adapters; **keep DL decoder** | Med–high |
| **6** | Vulkan host CPU (post-correctness) | Phase 0 + A5l–A5p matrix | Opt-in→default only after outdoor parity + isolation matrix | Med |
| **7** | Present/VI decoupling study | Frame-rate docs + TR1/physics | Formalise what `g_framesPresented` must mean vs swapchain | High |
| **8** | Independent OS-thread offload | Proven non-ordering work only | FS inflate / music decode on OS threads; results via existing MQ/DI | High |
| **9** | HOME RSO recomp (optional) | Tooling | Remove interp fallback for HOME menu | Med |

**Do not** start Phase 5–7 implementation that changes draw/XF/tex behaviour before Phase 0.

## Per-migration templates

### M2 — Host filesystem / disc I/O

| Field | Content |
|---|---|
| Existing | `runtime/ios/disc.cpp`, `dev_di.cpp`, `dev_fs.cpp` |
| Proposed | Larger read buffers; optional async DI completion already modelled — extend host readahead |
| Interfaces | IOS FS/DI ioctl semantics unchanged |
| Game deps | FST paths, CPK reads, save paths |
| Shared state | NAND tree, disc handle |
| Threading | Completions must remain ordered vs guest DI/MQ |
| Tests | Boot→title; save load/store; music override still wins; `out/a1b_nand` smoke |
| Rollback | Feature flag / revert I/O layer only |
| Complexity | S | Risk: L | Benefit: steady load stutter ↓ |

### M3 — Audio device path

| Field | Content |
|---|---|
| Existing | `ax.cpp` → `AudioOut_PushDSP` |
| Proposed | Fewer intermediate buffers; plan size aligned to device |
| Interfaces | DSP mailbox / AI DMA HLE unchanged |
| Tests | Underrun counters; music mods; no guest Hz change |
| Complexity | S–M | Risk: M | Benefit: CPU + latency |

### M5 — GX direct transport (incremental)

| Field | Content |
|---|---|
| Existing | `gfx_direct.cpp` A5a/A5c–A5e/A5g |
| Proposed | Profile-guided additional SDK sites **only** with FIFO-equivalent tests |
| Must retain | DL playback; `g_gx`; draw/EFB order |
| Tests | A5q visual harness; decode counters; TR1 entry |
| Complexity | M | Risk: H without Phase 0 | Benefit: less FIFO copy/decode |

### M6 — Vulkan host opts promotion

| Field | Content |
|---|---|
| Existing | A5l–A5p env flags (default off) |
| Proposed | Promote individually after A5q + isolation matrix |
| Forbidden until Phase 0 | Changing XF equality, tex identity, retire fences |
| Tests | `scr_a5q_*`; visual pair-index; matrix-run |
| Complexity | M | Risk: M | Benefit: outdoor XFB/s ↑ |

### M8 — Async offload

| Field | Content |
|---|---|
| Existing | Guest fibers only for game |
| Proposed | OS threads for inflate/decode; publish results through DI/IOS |
| Forbidden | Gameplay threads as raw `std::thread` without ordering proof |
| Tests | Deterministic load markers; race stress |
| Complexity | H | Risk: H | Benefit: hitch ↓ |

## Explicitly deferred / out of scope for early phases

- Replacing the guest scheduler wholesale.  
- Rewriting generated `ppc_recomp.*.cpp`.  
- Introducing a PPC interpreter for DOL.  
- Changing physics/scripts/stages.  
- Changing guest VI Hz or audio clock to “feel more native”.  
- Deleting CPK/AAX or user NAND (`out/a1b_nand` protected).  
- New D3D11 investment.  
- A5r and A5q renderer behaviour changes under the A6a banner.

## Rollback strategy (global)

1. Every migration behind env flag or compile switch until proven.  
2. Keep dual path (old HLE vs new) for one release cycle where feasible.  
3. Never force-push; never amend published A5o/A5p/A5q history.  
4. Visual: A5q pair-index + `verify-outdoor` before claiming graphics-related wins.

## Regression tests (minimum set)

| Area | Tests / harness |
|---|---|
| A5q correctness units | `scr_a5q_texture_identity_test`, `scr_a5q_texture_retirement_test`, `scr_a5q_xf_state_correctness_test`, `scr_a5q_tev_hud_state_test`, `scr_a5q_efb_copy_correctness_test`, `scr_a5q_vulkan_render_state_test` |
| Visual | `tools/a5q_vulkan_visual_regression.sh` (unopt / compare / pair-index) — after Phase 0 |
| Boot smoke | Title → world map → stage entry (`stg110` with known NAND) |
| Audio | Underrun/drop counters in status log |
| Input | `--list-gamepads`; scripted `PADRead` smoke |
| FS | Save round-trip; music override path |

## Acceptance (long-term)

Matches audit §12 / brief §11: native gameplay dispatch; no hot interpreter; GX transport thin; Vulkan owns GPU; OS/IOS/AX/PAD reduced to ABI; guest timing correct; no duplicate state; behaviour preserved.
