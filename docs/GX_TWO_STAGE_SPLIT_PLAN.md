# Plan — split the GX thread into two stages

**Date:** 2026-12-20
**Status:** step 0 measured 2026-12-20 — **gate failed, split not worth building** (see Result)
**Starting commit:** `2cb1361`

## Result (step 0, 2026-12-20)

`SCR_GX_STAGE_PROFILE=1` run on stg110, D3D11/DXVK, `host_fps_cap = 240`. Heaviest tenth of frames per interval:

| Frames | GX busy | Stage A | of which decode/DL/other | of which Flush translate | Stage B | B share |
|---|---|---|---|---|---|---|
| ~2,300 draws | 6.0–6.2 ms | 4.7–4.8 ms | 3.4–3.5 ms | 1.3 ms | 1.3–1.4 ms | 22–23% |
| ~700–1,100 draws | 4.0–5.3 ms | 3.2–4.3 ms | 2.4–3.3 ms | 0.7–1.0 ms | 0.7–0.9 ms | 16–19% |

- Stage B (all D3D11 context work, DXVK included) is only 16–23% of GX time. A perfect split would take heavy frames from about 6.2 ms to about 4.8 ms, about 1.3×, and the per-packet overhead would eat part of that. That's below the gate.
- The biggest bucket is **decode / display-list / other**: about 55% of GX time on heavy frames, at about 1.5 µs per draw. It's bigger than all of Flush.
- From the `dl-mesh` totals in the same run (up to its last line: 29.8 s of GX busy time), display-list stamp + hash took 4.5 s (about 15% of GX time) and DL replay 7.0 s. Replay includes nested Flushes, so not all of it is decode. About 6.9 GB of guest memory was hashed to validate display lists, roughly 0.5 MB a frame.

**Next:** stop the split and go after the decode/DL bucket. Time its parts first (FIFO decode, DL stamp/hash, DL replay excluding nested Flush, vertex loading, BP/XF apply). The likely structural fix is to stop re-validating unchanged display lists every frame by hashing their memory, for example by tracking writes to guest pages instead.

## Stage A breakdown (2026-12-20, second run)

The second line of each `gx-stage` interval splits stage A. Heaviest tenth of frames, stg110:

| Part | ~2,400 draws (6.7 ms busy) | ~600 draws (4.0 ms busy) |
|---|---|---|
| `dl-check` (lookup, hash, vertex-source stamp) | 1.5 ms (22%) | 1.3 ms (33%) |
| `flush-translate` | 1.5 ms (22%) | 0.75 ms |
| `dl-replay` (excluding nested work) | 1.3 ms (19%) | 0.85 ms |
| Stage B (all D3D11) | 1.25 ms (19%) | 0.6 ms |
| typed / rest / bp / vtx / xf | 0.38 / 0.37 / 0.2 / 0.16 / 0.09 ms | small |

- No single part dominates. Getting a 2,400-draw frame to 2.5 ms means cutting all of the top four by about 60%.
- `dl-check` hardly shrinks with draw count. There are about 1,270 display-list calls per frame and about 1.1 MB of display-list bytes hashed per frame. In light scenes it's a third of all GX time, which makes it the best lever where 400 fps is closest.
- `dl-mesh` deltas over 1,557 heavy frames: list hash ≈ 0.31 ms/frame (about 3.5 GB/s), vertex-source stamp ≈ 0.27 ms/frame, and the remaining ~0.7 ms is lookup, structure checks and bookkeeping (plus the dl-mesh timers' own clock reads).

**Lead:** the game must flush the CPU cache (`dcbf`/`dcbst`, via `DCFlushRange`/`DCStoreRange`) before the Wii's GPU can read a display list it wrote. `tools/recomp.py` currently emits those instructions as `PPC_NOP()`. Marking flushed 32-byte lines in a dirty bitmap would let an unchanged list skip its hash and stamp. Data that arrives by DVD/DMA is written by the host and can be marked there. The first step is a check-only mode: keep hashing, and count lists whose bytes changed without a flush. Writes through the uncached mirror would show up there.

## Flush check result (2026-12-20, third run)

`SCR_DL_FLUSH_CHECK=1`, a long run (168,000 frames, stages, menus and cutscenes): 208 million display-list hashes, **0 misses**. 98.8% were skippable (no flush, no change), 1.2% were flushed but unchanged, and changed lists rounded to 0.0%. Display lists here are written once (from disc or by the CPU with a flush) and then replayed unchanged. Skipping the hash of unflushed lists is backed by the data. The race noted in `flush_track.cpp` (a flush that overlaps an epoch advance can store the older epoch) has to be closed before the skip ships, for example by having the reader re-check after hashing.

## Hash skip (2026-12-20)

`SCR_DL_HASH_SKIP` is on by default (`=0` turns it off; `SCR_DL_FLUSH_CHECK=1` also turns it off, because the check needs every hash). A Ready list keeps its stored hash while no line of it was flushed or device-written since the epoch taken before that hash. Epochs are 64-bit, and writers re-read the epoch with a read-modify-write until it matches what they stored; the ordering argument is in `runtime/gx/flush_track.cpp`. The `dl-mesh` line shows `hashSkip N (MB)`.

Measured (stg110, `host_fps_cap = 480`, about 20,000 frames): 15.6 M hashes skipped against 13 MB still hashed, so essentially every call skips. `dl-check` on heavy frames went from 1.3–1.5 ms to 1.0–1.25 ms, about the 0.3 ms predicted. It is still about 1 ms a frame even in light scenes: the vertex-source stamp is ~0.14 ms a frame on average, and the remaining ~0.8 ms is per-call bookkeeping across ~1,270 calls (lookup, base and format stamps, span handling, mesh lookup, and the dl-mesh timers' own clock reads under `--perf`). The game-thread `gap` did not grow. Light areas now reach 418–458 fps.

## Display-list check breakdown (2026-12-20, after the hash skip)

| Heaviest tenth | calls/frame | lookup | hash | prep | stamp | post | other | per call |
|---|---|---|---|---|---|---|---|---|
| ~2,400 draws | 4,100–4,600 | 0.21 | 0.10 | 0.06 | 0.22 | 0.07 | 0.61–0.66 ms | 0.3 µs |
| ~600 draws | 1,850–2,100 | 0.09 | 0.06 | 0.02 | 0.49–0.67 | 0.04 | 0.27–0.30 ms | 0.5–0.6 µs |

- There are 2,000–4,600 display-list calls a frame, several times the earlier 1,270 estimate (that came from mesh-path counts only).
- `other` is inflated by `--perf`. With it on, the older `dl-mesh` timers (`DlClock`/`DlAddNs`) read the system clock about four times per mesh-path call and do a 64-bit divide each time: roughly 0.1 µs a call, so about 0.4 ms of a heavy frame. Normal play has them off, so the real check is cheaper than these numbers.
- In light scenes the vertex-source `stamp` is the biggest part (0.5–0.67 ms). Meshes are reused for about 98.7% of calls, so most stamps re-read bytes that did not change.

## Stamp reasons (2026-12-20)

With the older `--perf` clocks off under the stage profile, heavy-frame `dl-check` is about 0.85 ms (`other` fell from ~0.65 to ~0.3 ms). Stamp counts per frame: `fast` 200–1,400 (about 0.01 ms in total), `skipBytes`/`baseMoved`/`noVert` 1–9 (nearly free), and **`walk` 2–4 at 0.08–0.57 ms**. So the stamp cost is a few large lists whose span tape overflowed `kTapeCap` (8192) and that walk every vertex index every frame. Lists drawn at changing array addresses are rare.

Change: `kTapeCap` is raised to 65536, the tape scratch is on the heap (it was a fixed TLS array), and tape replay keeps a running span offset instead of re-summing all earlier draws for each draw, which was quadratic.

Measured: `walk` stamps now cost about 0.00 ms, `spanOverflow` is 0 and the largest list is 5,187 spans. On the heaviest tenth of light frames `dl-check` fell from 0.74–1.04 to 0.35–0.48 ms (busy 3.07–3.82 → 2.84–3.50 ms), and on ~2,000-draw frames from about 1.1 to 0.6 ms. Heavy-frame time is now led by `flush-translate` (1.2–1.4 ms) and `dl-replay` (1.0–1.5 ms).

## Why

On stg110 with the frame rate unlocked, heavy frames have about 2,300–2,500 draws. The GX thread is busy about 97% of each frame, and those frames take 5.6–6.6 ms (about 150–180 fps). The guest runs alongside it for about 3.6 ms and then waits for draws to finish (`gx_finish`, twice a frame). So frame time is GX-thread time.

To reach 400 fps (2.5 ms per frame), each draw has to cost about 1 µs instead of about 2.5 µs. The remaining hot spots (DL replay ~13%, Flush ~12%, EnsureFlags ~4.5%, Hash64 ~4.3%) add up to about a third of GX time. Removing all of them would still leave heavy frames around 4 ms. Tuning one thread can't get there; the work has to run on two cores.

## The split

Today one thread, `GpuThread` (`runtime/gx/gx_fifo.cpp`), does all of this for each draw:

1. Decode: `RunCommands`, BP/CP/XF loads, DL replay, vertex loading.
2. Translate: in `Flush()` (`runtime/gx/renderer.cpp`), build the VS/PS keys from live BP/XF state, take the XF seqlock snapshot, hash and decode textures, and work out blend, depth, cull, viewport and scissor.
3. Submit: D3D11 immediate-context work, that is `Map` VB/IB/XF, the bind cache, `*SetShader`, SRVs and samplers, and `DrawIndexed`, all through DXVK.

**Stage A (the current GX thread)** keeps steps 1 and 2. It ends each draw by writing a *draw packet*: a fixed-size value record with no pointers into `g_gx`, BP, XF or guest RAM.

**Stage B (a new `GX-Submit` thread)** is the only thread that touches `g_ctx`. It reads packets in order and issues D3D11 calls.

A single-producer, single-consumer (SPSC) ring connects the two stages. It spins and then sleeps, like the current `GpuThread` and `s_ringW` pattern.

Frame time then becomes about max(A, B) plus the cost of syncing between them. It's no longer A + B.

### What crosses the ring

| Item | How it crosses | Note |
|---|---|---|
| VS/PS | `ID3D11VertexShader*` / `ID3D11PixelShader*` from `GetVS`/`GetPS` | D3D11 device object creation is thread-safe, so the shader cache can stay in A. Only the context is single-threaded. |
| Shader constants, blend/depth/cull/viewport/scissor | Copied by value into the packet | Small values. |
| XF matrices | Index into a ring of XF banks (for example 64 × 6.6 KB) | A copies a bank only when `NativeTransform::WriteSeq()` changes, as it already does with its two-bank swap. B uploads only when the bank index changes. Copying the bank into every packet would be about 12 MB/frame, so don't. |
| Vertices / indices | Host staging ring written by A; B `memcpy`s into the mapped D3D11 VB/IB | One extra copy. Measure it (step 0). |
| Textures | A hashes guest RAM **and decodes** to RGBA (or makes the `ID3D11Texture2D` with initial data, which is thread-safe); the packet holds an SRV pointer or texture ID | Must not decode in B: by then the guest may have rewritten that RAM. |
| EFB copy (to texture) | An ordered command in the ring | The ring order keeps copy-then-sample correct. |
| Clear, XFB present | Ordered commands in the ring | |

The bind cache (`InvalidateHostBindCache` and friends) moves entirely to B.

### Points where A must wait for B

These need B (and sometimes the GPU) to have caught up. A puts a fence command in the ring and waits for it:

- EFB copy **to guest RAM** and anything that reads back (`Map(..., D3D11_MAP_READ)`, renderer.cpp lines ~2277, 2660, 2738, 2869).
- Refreshing the EFB-peek snapshot (1871165 serves peeks from the mapped snapshot).
- Replay isolation (`Render_ReplayIsolationActive`, the A3s mid path), device reset/resize, F5–F9 diagnostic toggles, `SCR_DL_VERIFY`.

Reading the code since: on the D3D11 path, `DoEFBCopy` never writes guest RAM (it only hashes the destination and keeps the copy as a host texture), and `EFBPeek_FrameEnd` reads back one frame late into double-buffered staging. So neither needs a fence: both can live entirely in stage B. The `Map(..., D3D11_MAP_READ)` sites are compare/scratch diagnostic paths, not normal play.

Step 0 counts these per frame. If any happens many times a frame, it erases the gain and has to be redesigned first.

### Draw-done (PE finish / token)

`GX_PE_Finish` and `GX_PE_Token` are raised when the GX thread *decodes* them, not when the GPU finishes. Keep that: raise them in stage A. Then the guest's two `gx_finish` waits per frame only wait for A, and B overlaps the guest's next stretch of work. This is a big part of the gain. Confirm the guest never reads results that only B produces between finish and its next readback (EFB-to-RAM goes through a fence anyway).

## Steps

### 0. Measure before writing code (you run this)

The timers do this directly: run with `--perf` and `SCR_GX_STAGE_PROFILE=1`. Each status interval logs two `gx-stage` lines, one averaging every frame and one (`heavy10`) averaging the heaviest tenth by GX busy time. Read `B share` on the `heavy10` line. The timers read the clock about 4–6 times per draw, which adds roughly 0.2–0.4 ms to a heavy frame, so compare shares between runs rather than fps. `perf` is the fallback:

1. Profile the GX thread on a heavy stg110 section with `perf record -e cycles:u --call-graph=fp -t <GX tid>`. The overlap probe is `SCR_OVERLAP_PROBE=1` with `--perf`.
2. Put every symbol into A (decode, vertex loader, DL replay, key building, EnsureFlags, hashing, texture decode) or B (D3D11 wrapper calls, Map/memcpy into VB/IB/XF, bind cache, DXVK, the driver). From the earlier profile, DXVK alone is ~7% and libc ~9%, but B also includes our own wrapper code in `Flush()`.
3. Count the step-wait points (above) per frame.

**Decision gate:** the split pays off only as much as B's share. If B is about 40–50% of GX time, continue. If B is under about 25%, stop: the best case would be about 1.3×. In that case put the work into making A cheaper (for example, cache whole translated draws per DL), not into a second thread.

### 1. Draw packets with inline drain (no new thread)

Add the packet type and ring. Make `Flush()` write a packet, then drain it *immediately on the same thread*. Behaviour is the same as today, but every D3D11 call now goes through packets only.

- Add a debug check that B-side code never reads `g_gx`/BP/XF/guest RAM. The Vulkan contract (`native_render.h`, "Vulkan must not read g_gx during VkGx_Draw") is the model, but the Vulkan sealing path is heavier (A141), so don't reuse it for D3D11.
- Measure the packet overhead. If it adds more than about 5–10% GX time, slim the packet before going further.
- Gate: identical screenshots split-off vs. inline-packet on a fixed input script, and the existing `scr_*` tests pass.

### 2. Move the drain to `GX-Submit`

Turn on the thread behind `SCR_GX_SPLIT=1`, default off. Add the fences, move the bind cache, and add backpressure when the ring or XF bank ring is full.

- Gate: same screenshot check, no `DEVICE_LOST`, no hangs over long runs. EFB copy effects, the Cyan Laser, and pause/menu transitions are the risky spots.
- Measure heavy-frame time and the overlap probe. Add a `GX-Submit` busy share to the probe.

### 3. Balance the stages

If A is still much bigger than B, move work across: for example, texture creation or vertex `memcpy` into B, or pre-built packets per replayed display list so DL replay emits cached packets.

### 4. Default on

Once your runs are clean, make it the default and keep `SCR_GX_SPLIT=0` as a fallback.

## Expected result, honestly

- If A and B end up roughly equal, heavy frames go from about 6 ms to about 3–3.5 ms, which is about 280–330 fps.
- That's still not 400. At that point the guest (about 3.6 ms of work a frame) becomes the limit, and getting past 400 also needs guest-side cuts. That's separate work that only pays off once this lands.
- Cost: one more busy core. On 4-core / older CPUs (`PERF_AUDIT_OLDER_SYSTEMS.md`), the guest, GX-A, GX-B and audio threads compete, so keep the single-thread path available.

## Risks

- Reading guest RAM late: texture data and the XF seqlock must be captured in A. This is the most likely source of corruption bugs, and it would look like the old torn-matrix "triangle explosions".
- More fences than expected per frame, which would kill the overlap. Step 0 catches it.
- Bugs that only show up with the extra thread (ordering, a lost wakeup on sleep). Copy the existing sleep/recheck barrier pattern from `GpuThread` exactly.
