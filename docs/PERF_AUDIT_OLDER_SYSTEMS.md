# Performance audit for older systems — 18 December 2026

Each finding gives the code it is in, the reason it costs more on an older machine, a fix, and how to check the fix. Where an effect was not measured, the finding says so.

**Status, 18 December 2026:** findings 1, 2 and 5 are implemented. EFB copies sample the live EFB, the matrix bank is a dynamic buffer, and the GX-thread timers run only with `--perf` or `SCR_GX_TIMING=1`. Two A/B pairs of `tools/a2g_tr1_enter.txt` were run on the development machine (D3D11, scale 3). In windows with at least 1,000 draws, guest frame wall time (`gap`) fell from 6.95 and 6.68 ms to 6.17 and 6.20 ms. Both builds already held about 60 unique frames a second. Screenshots matched, including bloom and shadows. The GPU bandwidth saved by finding 1 does not show on an RTX 3080, and it has not been measured on an integrated GPU.

## Where the frame goes today

Measured on the development machine (Ryzen 5 7600X, RTX 3080, scale 3, guest 60 Hz) from `out/SonicColorsRecomp.log`:

| | Heavy Tropical Resort windows (1,300–2,000 draws) |
|---|---|
| Unique frames | 49–56 per second |
| Guest frame (`gap`, wall / CPU) | 14–16 ms / 9–12 ms |
| GX-thread `Flush` | 3.3–4.2 ms per frame |
| Display-list cache, averaged over the session's 23,100 frames | hash 0.39 ms, replay 1.78 ms, stamp 1.06 ms per frame |
| Recompiled code size | `.text` 56.5 MB (7 MB of PowerPC) |

There are three budgets, and an older machine runs out of each one sooner:

1. **The guest thread.** All guest threads run as fibers on one host thread, so this budget depends on single-thread speed. A CPU with 40–50% of Zen 4's single-thread speed (a 2015–2017 quad core, or a Steam Deck) needs about 19–24 ms for the 9–12 ms of guest CPU above. In 60 FPS mode, any frame over 16.7 ms waits for the next retrace and is shown for 33.3 ms, so heavy scenes alternate between 16.7 ms and 33.3 ms frames.
2. **The GX thread.** It runs `Flush`, display-list replay, and DXVK's own command thread. These take about 7–8 ms per frame on the development machine, which becomes about 15 ms on an older CPU. On 4-thread CPUs these threads also compete with the guest thread for cores.
3. **The GPU.** A4a measured a Radeon 610M at about 37 unique frames per second at scale 3, limited by fill rate. Older dedicated cards and iGPUs on DDR4 have less memory bandwidth than that.

## Tier 1: small changes, likely large effect

### 1. Every EFB-to-texture copy first duplicates the whole EFB, color and depth

`DoEFBCopy` runs `CopyResource(s_efbColorCopy, srcColor)` and `CopyResource(s_efbDepthCopy, srcDepth)` before every copy to a texture (`runtime/gx/renderer.cpp:5444-5445`). It does this whatever the size of the copy region, and copies depth even when the copy reads only color (`pscopy` reads depth only when `iparams.z` is set). At scale 3, each surface is 12.2 MB (1920×1584×4), so each EFB copy moves about 49 MB of memory traffic before it draws anything. At scale 2 that is about 22 MB. The bloom pyramid alone makes several copies per frame.

The duplicates are not needed. `s_efbColor` and `s_efbDepth` already have SRVs (`renderer.cpp:644`, `660`), and the copy draw binds only the destination RTV (`OMSetRenderTargets(1, &rtv, nullptr)` at `renderer.cpp:5426`), which unbinds the EFB. The copy shader can therefore sample `s_efbSRV` and `s_efbDepthSRV` directly. Bind only the one it reads. The SRVs are already cleared after the draw (`renderer.cpp:5451-5452`). Keep the duplicate copies only for the replay-isolation path if its scratch textures have no SRVs.

Also in this path, `CreateRenderTargetView` is called and released on every copy (`renderer.cpp:5425`). Store the RTV in the `TexEntry` next to `tex` and `srv`.

**Check:** count EFB copies per frame, compare the GPU frame time (A4a `present_split`, or `DXVK_HUD=gpuload`), and compare screenshots of bloom, shadows, and the pause-menu blur.

### 2. The matrix bank is a DEFAULT buffer updated with `UpdateSubresource`

`s_xfBuf` is `D3D11_USAGE_DEFAULT` (`renderer.cpp:706-710`). `Flush` uploads the whole 6,656-byte bank with `UpdateSubresource` whenever its seqlock has moved and the bytes differ (`renderer.cpp:3902`). In scenes where each object loads its own matrices, that happens between many draws in a frame. A DEFAULT buffer that is still in use by queued draws has to be versioned by the driver on each update. Under DXVK, a buffer update recorded between draws can also force the render pass to end and restart. Dynamic per-draw data is meant for `D3D11_USAGE_DYNAMIC` with `Map(WRITE_DISCARD)`, which is what the VS and PS constant buffers already use (`renderer.cpp:1993-2012`).

**Fix:** create `s_xfBuf` as `DYNAMIC` with `D3D11_CPU_ACCESS_WRITE`, and replace the `UpdateSubresource` with `Map(WRITE_DISCARD)` plus a `memcpy` of `snap`. The SRV description stays the same. A later step is to upload only the rows a draw uses into a ring buffer.

**Check:** `SCR_D3D11_SUBMIT_PROFILE=1` counts `updateSubN` per window. `DXVK_HUD=drawcalls` shows render passes per frame. If render passes track the upload count before the change and drop after it, the split was real.

### 3. Offer 30 FPS (the original pacing) on slow CPUs

The table above means that on a CPU with half the single-thread speed, heavy scenes cannot fit in 16.7 ms whatever the GPU is. In 60 FPS mode those frames judder between one and two retraces. `frame_rate=30` gives the same CPU a fixed 33.3 ms budget. It is the original pacing in `docs/FRAME_RATE.md`, and it avoids the physics issues the README lists for higher frame rates. The launcher could suggest it after a heavy window misses 60 repeatedly (the `gap` counter already measures this). It could also pick it on first launch from a short CPU benchmark.

### 4. Older CPUs and GPUs cannot start the Linux build at all

- The AppImage is built with `-march=x86-64-v3` (`tools/build_linux_v3.sh`, preset `linux-v3`). Any CPU without AVX2 fails at start: Intel before Haswell (2013), most Pentium and Celeron parts before about 2020, and AMD before Excavator. Fix: ship an `x86-64-v2` binary alongside it in the AppImage, and have `AppRun` choose between them from the `avx2` flag in `/proc/cpuinfo`.
- DXVK 3.1.1 needs a Vulkan 1.3 driver, which rules out older GPUs on Linux (for example NVIDIA Kepler). On Windows the device is created at feature level 11_0 only (`runtime/gx/video.cpp:215`), which rules out DX10-class GPUs. These are compatibility limits, not speed problems. The release notes should state them.

### 5. Clock reads that always run on GX-thread hot paths

`Flush` always times itself (`FlushClock`, `renderer.cpp:3803-3813`): two clock reads and an atomic add per flush. The display-list hit path reads the clock four to six times per list (`runtime/gx/gx_dl_replay.cpp:1428-1450`). The session above made about 21 million list calls, roughly 900 per frame, so a heavy frame does about 9,000 clock reads. With the TSC as clock source, that is about 0.2 ms. On a machine whose kernel or Windows falls back to HPET or the ACPI PM timer (unstable TSC: some older laptops, older AMD chips, some VMs), each read costs 0.5–1 µs. That adds about 4–9 ms per frame to the GX thread.

**Fix:** gate these timers behind the same flags as the other profilers (`SubmitProfOn()` / `FrameProfOn()`), or count with `__rdtsc()`. **Check:** `cat /sys/devices/system/clocksource/clocksource0/current_clocksource` on the test machine.

## Tier 2: build and recompiler changes for CPU-bound machines

### 6. Profile-guided optimisation and code layout

The guest profile is flat. The CODEBASE_AUDIT samples found no guest function above 6 hits. With 56.5 MB of `.text`, much of the time goes to instruction fetch: i-cache, uop cache, iTLB, and branch-predictor capacity. Those caches are much smaller on older CPUs than on Zen 4, which has 1 MB L2 per core and 32 MB L3. A typical 2015 quad core has 256 KB L2 and 6 MB L3. Profile-guided builds are the general fix for this kind of code:

- clang `-fprofile-instr-generate` / `-fprofile-instr-use` (profile from the TR1 TAS script in `tools/a2g_tr1_enter.txt`) on both `ppcrecomp` and the runtime, plus ThinLTO.
- Hot/cold function ordering: `-ffunction-sections` with a symbol ordering file from the profile, or BOLT on Linux.
- On Linux, map the hot part of `.text` on 2 MB pages at start (remap and `madvise(MADV_HUGEPAGE)`).
- The Windows release is built with MinGW GCC at `-O2` (`.github/workflows/windows-release.yml`), and Linux with clang. llvm-mingw would give Windows the same compiler and the same profile.

None of this was measured here. Measure on a frequency-capped CPU, as was done for the 2.5 GHz Tropical Resort work.

### 7. Shrink the generated code (`tools/recomp.py`, `runtime/cpu/ppc_context.h`)

Counts are from `generated/ppc_recomp.*.cpp`:

- **Paired-single loads and stores.** `ppc_psq_load` and `ppc_psq_store` inline a switch on the GQR type, and each case contains MMIO-checked accesses (`ppc_context.h:388-435`). Of 17,030 sites, 16,871 use GQR 0, most of them saving and restoring f14–f31 in prologues and epilogues. In `fn_80245ED4` one prologue `psq_st` compiles to about 400 bytes (objdump of `ppc_recomp.101.cpp.o`). Emit a likely check `if (ctx.gqr[i] == 0)` with two plain float accesses, keep the full switch out of line, and use unchecked accesses when the base register is r1.
- **Stack accesses.** The recompiler already emits `ld32n` and `st32n` for r1. `ld64`, `st64`, `ldf32`, and `stf32` from r1 still go through the MMIO check (for example the `st64` of f31 in `fn_80245ED4`). Extend the r1 rule to all widths.
- **Float loads.** `ldf32` (65,683 sites) and `ld64` (11,781) check for MMIO. SDK code does not read hardware registers with `lfs` or `lfd`. Dropping that check removes about 77,000 compare-and-stub pairs. Stores still need the check because of the gather pipe.
- **Indirect calls.** All 13,508 `bctrl` sites (C++ virtual calls) go through out-of-line `ppc_call_indirect` and `ppc_lookup` (`runtime/cpu/cpu.cpp:88-99`). Inline the table hit into `PPC_CALL_INDIRECT` and keep the unresolved path out of line.
- **Condition register.** 114,804 compares each store four bytes into `ctx.cr`. When the only reader is the next branch and no call comes between them, the recompiler can keep the result in a local, as XenonRecomp's CR-as-locals option does.

These changes touch every generated function. The TAS and replay tools already in `tools/` are the way to confirm identical behaviour.

### 8. Native versions of hot library routines

None of the 103 overrides in `runtime/game_addrs.inc` is `memcpy`, `memset`, `strlen`, or the paired-single matrix library (`PSMTXConcat`, `PSMTXMultVec`, `PSVEC*`). A host `memcpy` needs no byte swapping, and the matrix functions map onto SSE. Use the call-count build (`windows-clang-counts`, `BKR_CALL_COUNTS`) to see which of them are hot before writing any.

## Tier 3: GX thread

### 9. Every immediate vertex is 132 bytes on the D3D11 path

`HostVertex` always carries position, normal, binormal, tangent, two colors, eight UV pairs, and matrix indices (`runtime/gx/vertex_loader.h:7-16`), which is 132 bytes. Immediate geometry is decoded into it, copied into the dynamic VB (`renderer.cpp:4140-4141`), and fetched by the GPU at a 132-byte stride. A position, normal, and one-UV vertex needs about 32 bytes. The Vulkan path already has packed layouts (`NativeVertex::Layout`, `VertexLoader_DecodePacked`). Using them on D3D11, with one input layout per component set, cuts decode writes, upload copies, and GPU vertex fetch by about 3–4× for such vertices.

### 10. Seven D3D11 calls per immediate draw

Each flush does a `Map`/`Unmap` of the VB, a `Map`/`Unmap` of the IB, `IASetVertexBuffers`, `IASetIndexBuffer`, and `DrawIndexed` (`renderer.cpp:4131-4192`). Under DXVK every call is recorded on the GX thread and replayed on DXVK's command thread. Instead, use one buffer with `VERTEX | INDEX` bind flags, a single `NO_OVERWRITE` map per flush, buffers bound once per wrap, and `DrawIndexed(count, startIndex, baseVertex)`. The indices can then also be 16-bit.

### 11. GX thread spins before sleeping

The GX thread spins 2,000 `PAUSE` iterations before it sleeps (`runtime/gx/gx_fifo.cpp:1178-1181`). On Intel Skylake through Comet Lake, `PAUSE` takes about 140 cycles, so that is about 70 µs per idle transition. On SMT CPUs the spin also takes issue slots from the sibling thread, which may be the guest thread. Limit the spin by time (10–20 µs) instead of by iteration count.

### 12. Possible lost wakeup between the guest and the GX thread

`Publish` stores `ringW` with release ordering and then loads `s_gpuSleeping` with acquire ordering (`gx_fifo.cpp:1223-1233`). x86 may perform that load before the store becomes visible. Meanwhile the GX thread stores `s_gpuSleeping` and then loads `ringW`. Both threads can read the old value, and the GX thread then sleeps for its full 2 ms timeout with work queued. This needs a narrow timing window and has not been observed. If it happens at the end of a frame, though, 2 ms is enough to push a 15 ms frame past a retrace.

**Fix:** a sequentially consistent fence only on the paths where the guest is about to block (idle wait, sleep-thread HLE), not on every 32-byte commit. **Check:** count `Wait(2)` returns that find `ringW != r`.

## Tier 4: GPU memory and bandwidth

### 13. The automatic internal scale ignores the GPU

Auto mode picks the scale from the display size, up to 2× (`runtime/config.cpp:793-807`). The dynamic drop is opt-in (`SCR_DYNSCALE`) and triggers on low unique frames with many draws. As the comment at `renderer.cpp:5578` notes, that also fires in CPU-bound windows. Instead, pick the default from the adapter (integrated, or dedicated VRAM from `DXGI_ADAPTER_DESC`), and drop the scale only when a GPU timestamp around the EFB work exceeds the budget.

### 14. Every texture is stored as RGBA8

`CreateTexture` always uses `R8G8B8A8_UNORM` (`renderer.cpp:521`). CMPR, the most common Wii texture format and close to DXT1, grows 8× that way, and the I4, I8, and IA formats grow too. Upload CMPR as BC1 (reorder the blocks and swap endianness) and I8 as R8 with a shader swizzle. This cuts VRAM, texture bandwidth, and decode time. Compare screenshots afterwards, because three-color-mode rounding can differ slightly.

### 15. The EFB peek snapshot copies the full scaled EFB

While the game is peeking, `EFBPeek_FrameEnd` copies the full scaled EFB color and depth to staging every frame, then reads 640×528 point samples from them (`renderer.cpp:5639-5668`). Downsample to 640×528 on the GPU first, which is 9× less traffic at scale 3. This matters only if the game peeks during play: check whether `s_peekIdleFrames` stays low in a stage.

## Tier 5: small or unmeasured

- **Audio mixing on the guest thread.** AX command lists are mixed on the guest thread as soon as the DSP mail arrives (`runtime/hw/dsp.cpp:186`). The resampler calls a `std::function` for every input sample (`runtime/audio/ax.cpp:315`, `471`). The real DSP runs in parallel with the CPU. Moving this to a worker that finishes before the next AI DMA takes it off the guest thread. At minimum, template the resampler on its reader.
- **Texture cache cap.** The cache is capped at 4,096 entries rather than by bytes (`renderer.cpp:5377-5380`). At RGBA8 that can exceed the VRAM of a 1–2 GB card, although the longest log here peaked at 519 entries. `evictCap` rescans the whole map for each eviction, which is quadratic when far over the cap.

## Suggested order

1. EFB copies without whole-EFB duplicates (finding 1).
2. Dynamic XF buffer (2).
3. Gate the always-on clock reads (5).
4. 30 FPS suggestion and the AVX2 fallback binary (3, 4).
5. PGO build (6).
6. Recompiler size changes, re-verified with the TAS tools (7).
7. Packed D3D11 vertices and single-buffer draws (9, 10).
8. CMPR as BC1 (14).

To approximate an older machine on this one, cap the clock (`cpupower frequency-set -u 2.0GHz`), restrict the process to four cores with SMT off (`taskset`), and test at scale 2 with `--perf` and `SCR_FRAME_PROFILE=1`.
