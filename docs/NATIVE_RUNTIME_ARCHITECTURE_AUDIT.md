# A6a — Native Runtime Architecture Audit

**Milestone:** A6a (audit only — no runtime behaviour change)  
**Branch tip audited:** `b10809c` (`a5q-vulkan-rendering-correctness`)  
**Audit branch:** `a6a-native-runtime-architecture`  
**Date:** 2026-12-01  

**Related open work (do not claim complete):** PR #11 A5q Vulkan TR1 outdoor character/HUD correctness remains unsigned-off. A6a does not implement renderer fixes.

## 1. Executive summary

Sonic Colors Recomp is a **static PPC→x86-64 recompilation** of SNCP8P with a **Wii HLE runtime**. Gameplay DOL code already executes as native host functions. Remaining “emulation” is almost entirely **compatibility services** (OS fibers, IOS/FS/DI, AX DSP HLE, PAD/WPAD ABI, VI/XFB pacing, GX FIFO→canonical state→Vulkan).

Long-term target: keep recompiled gameplay; shrink HLE to a thin guest-facing boundary; make **Vulkan** the sole GPU backend; replace **replaceable transport** (FIFO encoding, redundant copies, host-side resource churn) without removing **essential guest semantics**.

D3D11 is **legacy reference** during migration — not a target architecture.

## 2. Git / PR context (verified locally 2026-12-01)

| Ref | Tip / state |
|---|---|
| `origin/main` | `048efca` — PR #8 merged (`feat/recomplauncher-linux-data`) |
| PR #9 A5o | branch `a5o-vulkan-shader-geometry-opt` @ `7e257ca` (open; untouched by A6a) |
| PR #10 A5p | branch `a5p-vulkan-shader-pipeline-cache` @ `6a03f73` (open; untouched) |
| PR #11 A5q | branch `a5q-vulkan-rendering-correctness` @ `b10809c` (open; A6a base; untouched) |
| A6a | `a6a-native-runtime-architecture` branched from `b10809c` |

GitHub GraphQL/REST from this environment returned Forbidden; branch tips confirmed via `git fetch` + local remotes.

## 3. Current architecture map

```
┌─────────────────────────────────────────────────────────────────┐
│ Host app (native)                                                │
│  runtime/main.cpp → Memory_Init → Cpu_Init → Sched/Threads →     │
│  HW_Init → Renderer_Init → AudioOut_Init → Disc/IOS → Boot →     │
│  Threads_RunMain(entry)                                          │
└───────────────────────────────┬─────────────────────────────────┘
                                │
        ┌───────────────────────▼───────────────────────┐
        │ Native gameplay (recompiled)                  │
        │ generated/ppc_recomp.*.cpp via ppc_lookup()   │
        │ Guest RAM: g_base 4GiB map (MEM1/MEM2 mirrors)│
        └───────────┬─────────────────┬─────────────────┘
                    │                 │
     GX SDK / FIFO  │                 │ OS / IOS / AX / PAD / VI APIs
                    ▼                 ▼
        ┌──────────────────┐   ┌──────────────────────────┐
        │ GX compatibility │   │ Wii service HLE          │
        │ gx_fifo → RunCmds│   │ fibers, IOS FS/DI, AX,   │
        │ g_gx → DrawBatch │   │ PAD/WPAD, VI/alarms      │
        └────────┬─────────┘   └────────────┬─────────────┘
                 │                          │
                 ▼                          ▼
        ┌──────────────────┐   ┌──────────────────────────┐
        │ Vulkan (target)  │   │ Host platform            │
        │ runtime/gx/vk    │   │ SDL window/input/audio,  │
        │ VkGx_Draw/Present│   │ host FS / NAND tree      │
        └──────────────────┘   └──────────────────────────┘
```

Canonical prior GX layering: `docs/A5A_NATIVE_GRAPHICS_ARCHITECTURE_AUDIT.md`.

### 3.1 Native gameplay execution

| Item | Evidence |
|---|---|
| Generate | `tools/recomp.py` / `tools/build_generated.py` → `generated/ppc_recomp.*.cpp` + `ppc_func_mapping.cpp` |
| Register | `Cpu_Init()` in `runtime/cpu/cpu.cpp` fills `s_table` from `Region_Code().funcs` |
| Dispatch | `ppc_lookup(addr)`; `Threads_RunMain` → entry function; indirect `ppc_call_indirect` |
| RAM | `Memory_Init()` (`runtime/platform/*/memory.cpp`): 4 GiB reserve; MEM1/MEM2 + mirrors; `g_base` |
| Interpreter | `Interp_Run` (`runtime/cpu/interpreter.cpp`) **only** for unrecompiled / unmatched targets — **not** DOL hot path |
| Binary mass | ~313 TUs / ~84 MiB generated C++ — size ≠ runtime overhead |

**Finding:** Normal gameplay is native x86-64. No PPC interpreter in the steady-state DOL path.

### 3.2 Host runtime (already native vs still Wii-shaped)

| Component | Path | Classification |
|---|---|---|
| Process entry / config / launcher | `runtime/main.cpp`, `runtime/config.*`, install UI | **Native host** |
| Window / GL-less present surface | `runtime/platform/*/window.cpp`, SDL3 | **Native host** |
| Memory reservation | platform `memory.cpp` | **Native host** implementing guest map |
| Fibers | `runtime/kernel/threads.cpp`, `platform/*/fiber.cpp` | **Native host** implementing **guest OSThread semantics** |
| Scheduler / TB | `runtime/kernel/scheduler.*`, `runtime/hw/*` | Mixed: host timers drive **guest** VI/AI/DI |
| Renderer init | `Renderer_Init` → D3D11 or `VkGx_Init` | Host; Vulkan = target |

### 3.3 Vulkan graphics path

```
Recomp GX SDK → (optional PPC_OVERRIDE direct) → GPFifo / typed cmds
  → Gather / ProcessFifo / RunCommands → g_gx
  → Render_Draw / Render_Flush → GfxDrawBatch
  → VkGx_Draw → (EFB/XFB) VkGx_PresentXfb
```

| Layer | Paths | Role |
|---|---|---|
| FIFO / GPU thread | `runtime/gx/gx_fifo.cpp` | Transport + ordered decode |
| Canonical state | `runtime/gx/gx_state.h` (`g_gx`) | Guest-visible GX state |
| Direct adapters | `runtime/gx/gfx_direct.cpp`, `gfx_native.h` | Opt-in SDK→typed cmds |
| Defer / shadow | `gx_defer.*`, `gx_shadow.*` | Opt-in BP/key coalescing |
| Draw prep | `runtime/gx/renderer.cpp` | Batch build, tex decode, present counter |
| Vulkan | `runtime/gx/vk/vk_gx.{h,cpp}` | Pipelines, XF SSBO, textures, present |

A5a–A5p flags default **off**; A5q harness forces them off for correctness baseline (`tools/a5q_vulkan_visual_regression.sh`). A5q itself adds texture content-hash + deferred retirement diagnostics — **correctness**, not a transport bypass.

## 4. Native vs Wii-compatibility classification

| Subsystem | Native today? | Guest semantics required? | Notes |
|---|---|---|---|
| DOL gameplay | **Yes** (recomp) | Game behaviour | Preserve; never re-introduce interpreter for DOL |
| HOME RSO | Partial / interp fallback | Menu optional | Still gap (`ARCHITECTURE.md`) |
| GX FIFO transport | Host C++ | Order/content of cmds | **B — replaceable** where direct adapters proven |
| `g_gx` / TEV/XF/EFB rules | Host C++ | **Yes — A** | Observable rendering |
| Vulkan GPU | **Yes** | No (host) | Target sole backend |
| OS threads/MQ/alarms | Fibers + recomp OS | **Yes — A** | Do not free-thread gameplay |
| IOS/FS/DI | Host FS HLE | Paths/errors/async DI | **A** ABI; **B** backing I/O |
| AX | DSP HLE → `AudioOut` | PB/mailbox timing | **A** contract; **B** mixer/device |
| PAD/WPAD | SDL → HLE structs | Status layouts | **A** ABI; **B** sampling |
| VI/XFB | HW model + present | Retrace / `g_framesPresented` | **A** when paced; **B** swapchain |

Legend (GX-focused A–D used in §5): **A** essential semantics · **B** replaceable transport · **C** already efficient host · **D** unverified / unsafe without more evidence.

## 5. GX frontend findings (A–D)

| Piece | Class | Evidence / rationale |
|---|---|---|
| Recompiled `gx.a` SDK call sites | **A** | Game expects SDK side effects + ordering |
| Write-gather → ring → FIFO bytes | **B** | A5a/A5c–A5e/A5g typed cmds already bypass packets |
| `RunCommands` BP/CP/XF decode | **A** (+ **B** hot skips) | A5b: BP ~76% decode ms (`docs/A5B_GX_DECODE_PROFILE.md`) |
| Display lists in guest RAM | **A** / **D** | Encoded semantics; do not assume DL decode can vanish |
| `g_gx` shadow + PE/IRQ | **A** | Shared across all draws |
| Indexed XF apply + mandatory flush | **A** (barrier) / **B** (flush body opts) | A5k: tex-decode skip on cache hit |
| `GfxDrawBatch` construction | **B**/**D** | Host structure; changing fields needs draw parity tests |
| `VkGx_Draw` / uploads / pipes | **C** (+ opt **B**) | A5l–A5p host CPU opts; A5q correctness still open |
| D3D11 backend | Legacy | Keep as reference until Vulkan signed off; not target |

**Migration opportunities (post-A5q):** expand measured direct SDK coverage; keep DL decoder; continue host-only Vulkan CPU opts only after outdoor visual acceptance.

## 6. OS scheduler / threading

- Guest `OSThread`/`OSContext` multiplexed on **host fibers** (`threads.cpp`), not 1:1 OS threads.
- Alarms / message queues: largely **recompiled guest OS**, not full HLE replacements.
- Host `Sched_*` services HW timers (VI, AI DMA, DI).
- Idle: `VIGetRetraceCount` spin → `Sched_IdleWait()` (`hle_os.cpp`).

**Safe native candidates (async):** FS/read-ahead, CPK inflate, music decode — only if completion still posts through existing DI/IOS/MQ ordering.

**Unsafe without proof:** replacing cooperative fiber scheduling with unrestricted OS threads for gameplay.

## 7. IOS / FS / DI / NAND

- Disc: `Disc_Open` (`runtime/ios/disc.cpp`) — extracted DATA / ISO + FST.
- NAND: `IOS_Init` → `dev_fs.cpp` host tree; userdata paths via `nand_paths.h`.
- Overrides: `Disc_RegisterHostOverride` (music/movies).

**Target:** host-native buffered/async reads; keep guest path/error/handle semantics; **never** delete user NAND / `out/a1b_nand` / music library.

## 8. AX audio

- `runtime/audio/ax.cpp` — AXWii-style DSP HLE via `runtime/hw/dsp.cpp`.
- Host: `AudioOut_PushDSP` → SDL/WASAPI (`platform/*/audio_out.cpp`).

**Keep:** guest AX/PB/DSP mailbox contract and timing coupling.  
**Replaceable:** host mix/resample/device path copies.

## 9. PAD / WPAD

```
SDL → Pad_Read / Gamepad_Poll → PPC_OVERRIDE(PADRead|WPADRead|…)
```

Files: `sdl_gamepad.cpp`, `pad_hle.cpp`, `wpad_hle.cpp`, `gamepad.cpp` (scripts / `SCR_A5Q_SCRIPT_BY_XFB`).

**Keep:** `PADStatus` / WPAD layouts and poll semantics.  
**Replaceable:** redundant polling layers once a single host event→status path is proven.

## 10. VI / timing / presentation

- VI: `runtime/hw/vi.cpp` half-line TB model, retrace IRQs.
- Present: XFB path increments `g_framesPresented` (`renderer.cpp`) — scripts/shots/perf depend on it.
- Uncapped mode can skip some waits (`Perf_UncappedFrameWaitActive`).

**Target:** correct guest simulation timing; native Vulkan present/refresh; retain VI/XFB **only** where recompiled code or tooling requires them. **Do not** retune guest Hz in A6a.

## 11. Work blocked until A5q visual acceptance

- Any change to texture identity, XF upload equality, descriptor binding, EFB copy ordering, or resource lifetime.
- Enabling A5l–A5p opts as defaults.
- Claiming outdoor TR1 character/HUD parity.
- Broad GX semantic removals that could mask A5q defects.

See `docs/A5Q_*` and open PR #11.

## 12. Acceptance criteria (long-term — not A6a exit)

See roadmap §Acceptance. A6a exit = docs + reviewed dependency graph only.
