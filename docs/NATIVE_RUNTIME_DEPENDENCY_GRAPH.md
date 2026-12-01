# A6a — Native Runtime Dependency Graph

**Companion to:** `NATIVE_RUNTIME_ARCHITECTURE_AUDIT.md`, `NATIVE_RUNTIME_MIGRATION_ROADMAP.md`

## High-level dependency (Mermaid)

```mermaid
flowchart TB
  subgraph Game["Gameplay (native x86)"]
    DOL["ppc_recomp.*.cpp\nPPCFunc_*/__imp_*"]
    HOME["HOME RSO\n(interp fallback)"]
  end

  subgraph OS["OS HLE"]
    SCH["Fiber scheduler\nos_thread / os_mutex / os_message"]
    MEM["Heaps / MEM"]
    ALM["Alarms / interrupts"]
  end

  subgraph IOS["IOS / media"]
    FS["dev_fs / NAND"]
    DI["dev_di / disc / CPK"]
  end

  subgraph IN["Input"]
    PAD["PAD / WPAD HLE"]
    SDLI["SDL gamepad/keyboard"]
  end

  subgraph AX["Audio"]
    AXH["AX DSP HLE"]
    AO["AudioOut / SDL"]
  end

  subgraph GX["GX frontend"]
    SDK["GX SDK + PPC_OVERRIDE"]
    FIFO["FIFO / DL decode"]
    ST["g_gx state"]
    DB["GfxDrawBatch"]
  end

  subgraph GPU["GPU backends"]
    VK["Vulkan runtime/gx/vk"]
    D3D["D3D11 legacy"]
  end

  subgraph VI["Timing / present"]
    VIH["VI HLE / XFB"]
    HOSTP["Host present / pacing"]
  end

  DOL --> SCH
  DOL --> SDK
  DOL --> FS
  DOL --> DI
  DOL --> PAD
  DOL --> AXH
  DOL --> VIH
  HOME -.-> SCH

  SDK --> ST
  SDK --> FIFO
  FIFO --> ST
  ST --> DB
  DB --> VK
  DB --> D3D

  PAD --> SDLI
  AXH --> AO
  VIH --> HOSTP
  VK --> HOSTP

  FS --> SCH
  DI --> SCH
  ALM --> SCH
  MEM --> DOL
```

**Edges mean “depends on / calls into”.** Dashed = optional / fallback.

## Migration independence matrix

| Migration | Needs A5q (Phase 0) | Needs GX changes | Needs OS scheduler change | Needs FS | Needs AX | Needs VI |
|---|---|---|---|---|---|---|
| M2 Host I/O buffers/async | No | No | Soft (completion order) | **Yes** | No | No |
| M3 Audio device path | No | No | No | No | **Yes** | Soft (sync clocks) |
| M4 Input cleanup | No | No | No | No | No | Soft (poll cadence) |
| M5 GX direct adapters | **Yes** | **Yes** | No | No | No | Soft (draw/frame) |
| M6 Vulkan opt promotion | **Yes** | Soft (state equality) | No | No | No | Soft |
| M7 Present/VI study | **Yes** (for visual proof) | Soft | Soft (alarms) | No | Soft | **Yes** |
| M8 Offload inflate/decode | No for pure FS | No | **Yes** (ordering) | **Yes** | Maybe | No |
| M9 HOME recomp | No | No | Soft | Soft | Soft | Soft |

**Rule of thumb:** FS ↔ GX ↔ scheduler are pairwise independent for *implementation*, but **ordering/timing** edges still exist at runtime.

## Shared-state inventory (do not duplicate casually)

| State | Owners | Consumers | Migration note |
|---|---|---|---|
| Guest RAM | `runtime/memory` | Recomp, GX DMA, IOS | Keep; reduce guest↔host copies |
| `g_gx` | GX frontend | Draw batch, Vulkan/D3D | Canonical graphics state |
| BP/CP/XF shadows | A5 GX work | Direct adapters + FIFO | Must stay coherent |
| Fiber run queue | `os_thread` | All HLE | Do not replace wholesale |
| Message queues | OS | DI/FS/audio/game | Preserve order |
| Disc FST / CPK | IOS DI | Asset loads | Host paths OK; format stay |
| NAND tree | `dev_fs` | Saves | Never delete `out/a1b_nand` |
| Swapchain / EFB | Vulkan | Present, EFB copy | A5q-sensitive |
| Audio ring | AudioOut | AX | Host device ownership |
| Pad status | PAD/WPAD | Game | Single writer preferred |

## Critical path for “native graphics”

```
A5q visual sign-off
  → measured GX decode hotspots
    → expand direct SDK adapters (FIFO-equivalent)
      → promote Vulkan host opts (A5l–A5p) one flag at a time
        → optional present/VI decoupling study
```

## Critical path for “native services” (parallel)

```
Host I/O buffering (M2)
  ∥ Audio device copies (M3)
  ∥ Input pipeline dedupe (M4)
  → optional OS-thread offload with MQ completion (M8)
```

## Risk coupling

- **M5 + M6 together without A5q** → high chance of silent visual regressions.  
- **M7 without timing docs** → physics/script desync.  
- **M8 without MQ/DI order tests** → rare load races.  
- **M2 alone** → safest first architectural win.
