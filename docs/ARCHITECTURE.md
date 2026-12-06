# Architecture decision — Sonic Colors static recompilation

Decision date: 2026-11-19.

## Candidates

| Foundation | What it is | License | Linux | REL/RSO | Runtime nature |
|---|---|---|---|---|---|
| **BlackKnightRecomp** | Complete static recomp of Sonic and the Black Knight (Wii): Python PPC→C++ tools + full Wii runtime (OS fibers, GX/D3D11+dxvk, AX HLE, IOS, SDL3) | GPL-2.0-only | Yes (native) | RSO (HOME menu) | Native HLE runtime (Dolphin as reference only) |
| **DolRecomp** | Generic GC/Wii/Wii U static recompiler (C + optional LLVM backends) | See `external/DolRecomp/LICENSE` | Yes | REL folders, DOL, RPX | CPU translation only |
| **ModernGekko-Template** | Glue: DolRecomp + ModernGekko runtime | Template; ModernGekko GPL-3.0+ (Dolphin-derived) | Yes | Via DolRecomp | Dolphin-derived core hosts recompiled modules |

## Sonic Colors executable facts (SNCP8P)

- Disc: PAL `SNCP8P`, IOS 56, ~53 files (small FST; content mostly in `.cpk`).
- **Main DOL only for gameplay code** — no REL modules on disc.
- HOME menu module: `files/sonic2010/hbm_moduleD.rso` (same pattern as Black Knight’s `hbm_part.rso`).
- Symbol SELs: `files/sonic2010.sel` (+ RVL_Default*.sel variants).
- DOL SHA-1: `8b606ee1ff822bf8288e492646cf94af374a078e`
- Entry `0x80004050` (`__start`); text ≈ 7.0 MiB at `0x800113C0`; BSS `0x807C6500`+`0x137720`.
- Compiler: CodeWarrior Wii/1.0 (same family as Black Knight).

## Decision

**Primary foundation: BlackKnightRecomp architecture** (tools + Wii runtime), adapted for SNCP8P.

Reasons:

1. **Same product shape** — Sonic Team Wii title, CW-built DOL, SEL exports, HOME-menu RSO, no RELs. Relocatable-module complexity that favours DolRecomp is not required for the main path.
2. **Proven end-to-end Wii runtime** — guest 4 GiB mapping, OS context→host fibers, GX TEV, AX HLE, IOS/DI/FS, Linux SDL3/dxvk already exist and have reached gameplay on a sibling title.
3. **Matches the project goal** — native static recompilation, not “Dolphin with a recompiled CPU module” (ModernGekko’s model).
4. **Licensing** — GPL-2.0-only is compatible with retaining BKR-derived runtime pieces and Dolphin-inspired behaviour under GPL-2.0-or-later attribution (see `docs/dolphin-dependency.md`).

**Secondary tool: DolRecomp** stays under `external/` for:

- Independent instruction-coverage cross-checks (SNCP8P: 0 unknown opcodes in DolRecomp’s decode pass).
- Future REL experiments / alternate backends.
- Not used as the game runtime host.

**Not selected as primary: ModernGekko-Template** — convenient bootstrap, but the runtime is Dolphin-derived (conflicts with “do not substitute Dolphin as the runtime”) and pulls GPL-3.0+.

## How this repo is organised

- `external/BlackKnightRecomp` — pinned upstream reference (not the build root).
- `tools/` — adapted PPC analysis/recomp pipeline (SEL bases for Colors, decomp `symbols.txt` seeding).
- `runtime/` — Wii runtime seeded from BKR; SNCP8P release tables and address map; Black Knight–specific probes stripped or disabled.
- `generated/` — SNCP8P PPC→C++ (gitignored; regenerate with `python tools/build_generated.py`).
- `game/SNCP8P/` — extracted disc (gitignored).
- `out/dolrecomp_sncp8p/` — optional DolRecomp C output for comparison (gitignored).

## Runtime layout (current)

- Executable: `out/SonicColorsRecomp` (SDL3 + DXVK on Linux).
- User data: exe dir when writable; else `$XDG_DATA_HOME/SonicColorsRecomp` (AppImage).
- NAND saves: host FS under the user dir (`runtime/ios/dev_fs.cpp`, atomic write-then-rename).
- Music mods: file-based CPK host overrides (`Disc_RegisterHostOverride`); launcher Music Library + `tools/music_asset`. No host MixInto / AX mute overlay.
- Packaging: `tools/package_linux.sh` → AppImage **without** game data.

## Graphics layers (A5a)

Distinguish three layers (see `docs/A5A_NATIVE_GRAPHICS_ARCHITECTURE_AUDIT.md`):

1. **Native CPU recompilation** — DOL gameplay + GX SDK as host x86-64 (not a PPC interpreter).
2. **GX compatibility processing** — write-gather FIFO / display lists → `g_gx` → `GfxDrawBatch` (default path).
3. **Native GPU execution** — Vulkan only (A7v) consumes `GfxDrawBatch` (A7a seals XF on the Vulkan path).

A101 default-on (`!= '0'`) `SCR_A5A_DIRECT` replaces selected GX SDK matrix loads (`Pos/Nrm/TexMtxImm`, SNCP8P `8036EE10`/`EE90`/`EF50`) with typed GX-thread commands (still ordered vs FIFO). A5b profiles `RunCommands` (BP-dominated) and skips identical non-special BP writes. A5c adds a coherent BP shadow (`gx_shadow`) plus default-on `SCR_A5C_DIRECT_BP` for SNCP8P TEV/blend/Z/PE setters. A5d default-on `SCR_A5D_DIRECT_HOT` (IND_IMASK flush/skip when shadow matches guest word, SU `0x30`/`0x31`, TX_INVAL `0x66` as BP words `0x66001000`/`0x66001100` — A105) and `SCR_A5D_DIRECT_KSEL` (`GXSetTevSwapMode` → KSEL `0xF6`). A5e default-on `SCR_A5E_DIRECT_TEXOBJ` for `GXLoadTexObj` / `PreLoaded` / `GXLoadTlut` (SNCP8P `8036C730`/`C5C0`/`C7C0`) — TX unit BP only; decode/upload stays in the renderer. Set any of these to `0` for legacy FIFO. A5f remains opt-in `SCR_A5F_DEFERRED_BP` (`gx_defer`): canonical BP/`NativeBP::CommitReg` updates stay ordered and immediate; empty `Render_Flush`/`Render_OnBP` may coalesce when enabled. Special/trigger regs remain immediate. **A102** default-on `SCR_A102_MAT_REUSE` reuses a sealed `MaterialSnapshot` when `NativeBP::MaterialGeneration()`, `NativeTransform::RegGeneration()`, and batch components match (value-copied into each draw; set `=0` to force rebuilds). **A103** default-on `SCR_A103_BP_FASTPATH` keeps immediate BP storage/mirror ownership but skips NativeBP semantic decode + generation work when the effective material/pipeline meaning of a changed BP word is unchanged; `NativeBP` now tracks `generation`, `materialGeneration`, and `pipelineGeneration` separately, and mixed/side-effect regs (`E0–E7`, EFB/TLUT/PE/TX_INVAL) keep their immediate side effects. See `docs/A102_POST_A101_STATE_REUSE.md` and `docs/A103_NATIVE_BP_HOT_PATH.md`. **A104** default-on `SCR_A104_XF_IMM_FLUSH_SKIP` skips empty `Render_Flush` on ordinary FIFO/DL `0x10` XF loads when `!Render_HasPendingDraw()` (pending geometry still flushes first); see `docs/A104_XF_FLUSH_OPTIMISATION.md`. **A122** default-on `SCR_A122_BP_EMPTY_FLUSH_SKIP` applies the same empty-flush gate inside `GX_ApplyBpWord` (Commit/OnBP remain immediate; A5f OnBP defer stays opt-in); see `docs/A122_BP_EMPTY_FLUSH_SKIP.md`. **A123** default-on `SCR_A123_XF_RING` grows the Vulkan XF SSBO ring from 16 MiB to 64 MiB to absorb Tropical Resort outdoor XF churn (`flushXf` fence waits); see `docs/A123_XF_RING_CAPACITY.md`. **A135** default-on `SCR_A135_PRESENT_WAIT_DEFER` moves `Vk_WaitLastSubmit` from Present end to the next Present entry (present CB reset / A7y / GPU_TS still require a wait); same-queue order keeps EFB vs blit safe; see `docs/A135_TROPICAL_RESORT_XFB_THROUGHPUT_OPTIMISATION.md`. **A136** default-on `SCR_A136_EARLY_DRAW_SUBMIT` non-blocking mid-frame draw submit + frame-slot rotate (chunk 512) so the GPU overlaps nestDecode/CPU record; A124 still waits the final draw fence before present; shared XF/desc stay live across early submits; see `docs/A136_TROPICAL_RESORT_XFB_CRITICAL_PATH_OPTIMISATION.md`. **A106** default-on `SCR_A106_EFB_DEST_HASH_SKIP` skips dest-RAM `Hash64` at EFB→tex BP `0x52` seal (cross-frame EFB lookup without fingerprint misses safely; same-frame/bind hits unchanged; `=0` restores A7m hashing); see `docs/A106_EFB_XFB_BP_HOT_PATH.md`. DoEFBCopy’s second `Render_Flush` remains (prior skip experiment stays reverted). **A107** default-on `SCR_A107_XF_IMM_IDENTICAL_SKIP` early-outs Imm XF (FIFO `0x10` + typed `ApplyXf` via `GX_ApplyXfImmHost`) when the payload already matches `NativeTransform` (no Flush / WriteWords / OnXF; typed empty-flush aligned with A104); see `docs/A107_NATIVE_GX_COMMAND_INGRESS.md`. **A108** default-on `SCR_A108_XF_IMM_FIFO_BE_FUSE` fuses FIFO/DL `0x10` BE convert (`memcpy`+`bswap32`) with `NativeTransform::WriteWordsForced` for non-identical payloads after the A107 identity probe (typed mutate uses Forced write too; DL wire encoding unchanged); see `docs/A108_NATIVE_XF_INGRESS.md`. **A109** audited seal/Execute separation for Imm XF Flush: deferred Vulkan Execute is **unsafe** under A7r Sync (packets borrow shared `s_xfSnap` + 2-slot geom). Default-on `SCR_A109_XF_SEAL_REUSE` skips XF snap `memcpy` when source pointer + `xfGeneration` match the last sealed snap; Record→Execute remains immediate; see `docs/A109_NATIVE_DRAW_SEALING_BATCHING.md`. **A110** default-on `SCR_A110_MAT_SEAL_REUSE` lets `MaterialIsSealed` match Flush-style batches that omit pre-filled `shaderParams` (derived params are a pure function of vs/ps); reuse applies the sealed material slot (params + IR) and skips redundant FromLegacyConstants/IR; see `docs/A110_NATIVE_DRAW_SUBMISSION_CPU_OPTIMISATION.md`. **A111** default-on `SCR_A111_PIPE_SEAL_REUSE` sticky-reuses the last interned `NativePipeline::Description` when StateSnapshot + shader + layout + topology + RT formats match (skips FromSealedBatch+Intern); Flush also reuses the last StateSnapshot copy when `NativeBP::PipelineGeneration()` is unchanged; see `docs/A111_NATIVE_PIPELINE_SNAPSHOT_REUSE.md`. **A112** default-on `SCR_A112_MAT_MISS_REUSE` caches interned Program on HostShaderIdentity and sticky-memoizes FromLegacyConstants on SealMaterial misses (A110 matAlready path unchanged); see `docs/A112_NATIVE_DRAW_PREPARATION_OPTIMISATION.md`. **A113** default-on `SCR_A113_ASM_REUSE` sticky-reuses AssembleDrawPacket resource Layout (by Program*) and primary render Target (by generation + pipeline); SubmitDraw assembles into LastDrawPacket; see `docs/A113_NATIVE_DRAW_ASSEMBLY_OPTIMISATION.md`. **A114** default-on `SCR_A114_MAT_SLOT_FAST` sticky-reuses HostShaderIdentity when MaterialSnapshot matches the previous miss, applies params/Program only after slot match or fill (Flush already owns snap/vs/ps/raster), and prefers vs/ps-first ParamsMatchSlot; see `docs/A114_NATIVE_MATERIAL_SLOT_REUSE.md`. **A115** default-on `SCR_A115_SEAL_OPT` reuses Flush-interned vertex `Layout*` in SealGeom, skips `ValidateU32Indices` for ExpandGx-trusted arena indices, sticky-reuses `NativeDraw::Command` on matching topo/counts/layout, skips hot-path `NativeDrawPacket` memset, and short-circuits StickyPipe layout Hash/eq on matching interned `Layout*`; see `docs/A115_NATIVE_DRAW_SEALING_OPTIMISATION.md`. **A116** default-on `SCR_A116_RETAIN_REUSE` sticky-reuses the sealed `NativeLifetime::RetainTable` when layout/draw/pipeline/shader/bindings/RT identity match (Bindings memcmp) and patches only geom/XF retain slots under A7r Sync arena flip; see `docs/A116_NATIVE_DRAW_PACKET_ASSEMBLY_OPTIMISATION.md`. **A117** default-on `SCR_A117_PACKET_COPY_OPT` skips LastDrawPacket `GfxTexBind[8]` payload copy when A115 memset-skip left matching tex identity, and patches sticky retain tables in place (no 776 B table memcpy) when stable slots already match; params/keys always assigned (memcmp was net-negative on TR1); see `docs/A117_NATIVE_DRAW_PACKET_ASSEMBLY_OPTIMISATION.md`. A5g–A5k indexed XF (`GXLoadPosMtxIndx` / `GXLoadNrmMtxIndx3x3`, SNCP8P `8036EE60`/`EEF0`) is **default-on** as of **A83** (`SCR_A5G_DIRECT_INDEXED_XF`, `SCR_A5H_INDEXED_XF_PLAYBACK`, `SCR_A5I_INDEXED_XF_APPLY`, `SCR_A5J_INDEXED_XF_DISPATCH`, `SCR_A5K_INDEXED_XF_FLUSH_OPT`; set `=0` to disable). Direct and FIFO/`0x20`/`0x28` paths share `GfxNativeIndexedXfCmd` → `GX_ApplyIndexedXf`. DL recording still `PPC_ORIGINAL`. `0x30`/`0x38` and `SCR_A5H_DIRECT_INDEXED_XF_EXT` remain FIFO/opt-in. See `docs/A83_NATIVE_GX_FRONTEND.md`. A5l profiles exclusive `VkGx_Draw` stages and adds opt-in `SCR_A5L_VULKAN_DRAW_OPT` (sticky in-CB descriptor reuse + bind skip; not the hung A4n desc-map cache). A5m instruments VB/IB streaming and mid-frame flush reasons and adds opt-in `SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT` (larger host-visible rings + geom-only soft reclaim after fence wait). A5n instruments exclusive XF hash/memcmp/memcpy stages and adds opt-in `SCR_A5N_VULKAN_XF_UPLOAD_OPT` (dirty-range fast-reject + full exact confirm vs CPU shadow; A4n `0x680` full-slot bind unchanged; never hash-only equality). A5o adds exclusive shader/pipeline and VB/IB copy counters plus opt-in `SCR_A5O_VULKAN_SHADER_PIPE_OPT` (single key-hash + sticky in-CB module/pipeline reuse) and `SCR_A5O_VULKAN_GEOMETRY_COPY_OPT` (word-oriented large ring copies). A5p adds opt-in `SCR_A5P_VULKAN_SHADER_LOOKUP_OPT` (last-key memcmp skip-hash + 4-slot last-N before map) and `SCR_A5P_VULKAN_PIPELINE_CACHE_OPT` (persistent `VkPipelineCache` with device UUID validation); both default off and fall back to A5o/base; A5q adds Vulkan RAM texture content-hash cache validation and deferred tex/EFB destroy after all frame-slot fences (see `docs/A5Q_*`; visual sign-off incomplete). A5q is a **correctness** milestone: Vulkan RAM textures use D3D-style content-hash invalidation (`contentHash` + `isCI` key bit); see `docs/A5Q_VULKAN_TEXTURE_AND_DESCRIPTOR_CORRECTNESS.md`. Linux RecompLauncher installs may set `RECOMPLAUNCHER_DATA` so user data lives under the launcher data folder (PR #8). It does **not** mean “the GPU is fully native” — DLs/BP/CP/draws remain compatibility work. See `docs/A5O_VULKAN_SHADER_PIPELINE_PROFILE.md`, `docs/A5O_VULKAN_GEOMETRY_COPY_PROFILE.md`, `docs/A5O_VULKAN_DRAW_PERFORMANCE.md`, `docs/A5N_VULKAN_XF_UPLOAD_PROFILE.md`, `docs/A5N_XF_STATE_INVALIDATION_AND_SLOT_LIFETIME.md`, `docs/A5N_VULKAN_XF_UPLOAD_PERFORMANCE.md`, `docs/A5M_VULKAN_GEOMETRY_STREAM_PROFILE.md`, `docs/A5M_VULKAN_BUFFER_LIFETIME_AND_RECLAMATION.md`, `docs/A5M_VULKAN_GEOMETRY_STREAM_PERFORMANCE.md`, `docs/A5L_VULKAN_DRAW_PROFILE.md`, `docs/A5L_VULKAN_DRAW_OPTIMISATION.md`, `docs/A5L_VULKAN_DRAW_PERFORMANCE.md`, `docs/A5K_INDEXED_XF_FLUSH_AUDIT.md`, `docs/A5K_ORDERING_PRESERVATION.md`, `docs/A5K_INDEXED_XF_FLUSH_PERFORMANCE.md`, `docs/A5J_INDEXED_XF_DISPATCH_PROFILE.md`, `docs/A5J_DISPLAY_LIST_PLAYBACK_OPTIMISATION.md`, `docs/A5I_INDEXED_XF_GUEST_READ_PROFILE.md`, `docs/A5I_XF_RENDERER_UPLOAD_OPTIMISATION.md`, `docs/A5H_INDEXED_XF_OPCODE_COVERAGE.md`, `docs/A5H_DISPLAY_LIST_INDEXED_XF_PLAYBACK.md`, `docs/A5G_NATIVE_INDEXED_XF_ADAPTERS.md`, `docs/A5F_DEFERRED_BP_STATE_PROPAGATION.md`, `docs/A5E_NATIVE_TEXTURE_OBJECT_ADAPTERS.md`, `docs/A5D_NATIVE_BP_HOT_PATH_OPTIMISATION.md`.

## Native runtime direction (A6a)

A6a is a **docs-only** architecture audit and migration roadmap (no runtime behaviour change). It classifies remaining Wii-shaped HLE vs already-native host paths and prioritises post-A5q migrations (Vulkan sole GPU backend; thin GX/OS/IOS/AX/PAD/VI boundaries). See:

- `docs/NATIVE_RUNTIME_ARCHITECTURE_AUDIT.md`
- `docs/NATIVE_RUNTIME_MIGRATION_ROADMAP.md`
- `docs/NATIVE_RUNTIME_DEPENDENCY_GRAPH.md`
- `docs/NATIVE_RUNTIME_PERFORMANCE_PRIORITIES.md`

A5q outdoor visual correctness remains unsigned-off (merged for integration only) and is the gate before graphics transport/default-opt promotions.

A6b (host FS/disc I/O): `docs/A6B_HOST_FILESYSTEM_AND_DISC_IO.md` — `runtime/ios/host_io.*` under disc/NAND HLE; guest ABI unchanged.

A6c (AX host audio buffers): `docs/A6C_AX_AUDIO_ARCHITECTURE.md`, `docs/A6C_NATIVE_AUDIO_BUFFER_PIPELINE.md`, `docs/A6C_AX_AUDIO_PERFORMANCE.md` — shared `audio_convert` + staging/pool; AI/AX timing unchanged.

A6d (async asset I/O): `docs/A6D_ASYNC_ASSET_IO_ARCHITECTURE.md`, `docs/A6D_WORKER_OWNERSHIP_AND_COMPLETION.md`, `docs/A6D_ASSET_LOADING_PERFORMANCE.md` — bounded DI workers + seq-ordered MQ completion; host staging; CPK/AAX guest decompress unchanged.

A6e (historical Vulkan-default step): superseded by **A7v** (Vulkan-only). See `docs/A7V_VULKAN_ONLY_RENDERER.md`. A5q TR1 outdoor visual sign-off still open.

A6f (Vulkan launcher settings): `docs/A6F_VULKAN_LAUNCHER_SETTINGS.md` — resolution/letterbox, anisotropy, ImGui overlay, vsync, and related launcher options wired into the Vulkan path.

A7a–A7t (native rendering boundary): `docs/A7A_*`…`docs/A7T_*` — seal XF, geom, textures/samplers, material keys, native shader IR + parameters, resource layout/bindings, packet retains + fence-aware retirement, ordered frame commands, and **explicit render-target attachment resources** (`NativeRenderTarget::Target` + AttachmentRefs; Vulkan resolves exact id+generation, no primary-EFB singleton); complete `NativeDrawPacket`; EFB freshness; native texture upload; clear/EFB/XFB; Sync submit and A5q/A5o/A5p caches unchanged; FIFO/TEV/VI orchestration remain compatibility front-end.

## Known gaps (post-boot)

1. HOME menu RSO still not recompiled (optional polish).
2. Full-game stage/ability matrix incomplete — see `docs/GAME_COMPATIBILITY.md`.
3. Intermittent black-world after stomp (TR acts) — **known deferred** (H7); Phase 20 experiments reverted. Optional diag: `SCR_GX_XFB_DIAG=1`.
4. Some legacy `BKR_*` debug env names remain (UI/test aids also accept `SCR_*`).
5. Cursor AppImage can break stock `CMAKE_ROOT`; use `./scripts/cmake.sh`.

Quality inventory: `docs/QUALITY_AUDIT.md`.

## A7u native Vulkan backend

Vulkan execution is under `runtime/render/vulkan/`, separated from GX protocol interpretation in `runtime/gx/`. See `docs/A7U_NATIVE_VULKAN_BACKEND.md`.

## A7v Vulkan-only / D3D11 retirement

D3D11/DXGI/DXVK/vkd3d are removed from the app. Launcher UI uses SDL3 Renderer ImGui. See `docs/A7V_VULKAN_ONLY_RENDERER.md`, `docs/A7V_D3D11_RETIREMENT.md`, `docs/A7V_LAUNCHER_SDL_RENDERER.md`, `docs/A7V_SETTINGS_TO_VULKAN.md`, `docs/A7V_DEFAULT_VULKAN_OPTS.md`.
