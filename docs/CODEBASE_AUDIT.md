# Codebase audit — 16 December 2026, second pass

## Bug re-audit after the fixes

The uncommitted diff was read against `HEAD`, the mismatches below were patched, and the patched functions were read again. The indexed-stamp fast path still does not re-read vertex bytes when the used array bases are unchanged. That re-read was the second of stamp time that the used-slot stamp removed. Static CalcWorld models still skip the bone pass. Music prepare still does not hash the CPK when its stamp matches.

### CalcWorld

The skip now runs the original when the pointer at `+0x10C` is set, because that pointer is what `805B87D0` passes to `fn_805AF500`. It also runs the original when the attribute pointer at `+0xF0`, the scale-class float at `r2+0x1184`, or the resource word at `res+0x4C+*(res+0x70)` changes. Those are inputs of `fn_805B58D0` and the bone pass. After a full run, the skip calls vtable `+0x24` with `r4 = 0x20001` and reuses the bone matrices only while that function writes the same flag word. A model whose flag word changes runs the original. The 4,096-slot cache still aliases by address bits: a collision recalculates, it does not apply the other model's matrices.

The virtual at vtable `+0x30` still is not called on a skip. Its out-parameter is read only when `+0xD4` is set, and that pointer already forces the original. An in-place rewrite of a used vertex array is still drawn from the stored hash until that array's base moves. Closing that requires reading the arrays again on every draw.

Issue #22 (18 December): matching inputs were not enough. A model freed and built again at the same address has the same pointers, resource, and matrices, but its world-matrix array (`+0xEC`) and attribute array (`+0xF0`) hold whatever the heap left there, and the locked-cache bit in `+0x104` is clear. The skip kept all three. CalcView (`805B8A70`) then took `fn_805AE340`, which indexes the seven-entry billboard table at `807476D0` with the low byte of each attribute word. A byte of 182 or 247 reads `3f0e39d6` from the sine table after it: the reported "indirect call to invalid address 3f0e39d6 (lr=805ae53c)". In Tropical Resort Act 1, the second, third, and fourth restarts from the pause menu each rebuilt model `809ae020` with 29 garbage matrices and 18 attribute bytes above 6 (the log stops after eight lines, so later restarts were not seen). That model passed every input check and the vtable `+0x24` check. The skip now also requires the 52 bytes per matrix of both arrays, and bit 0 of `+0x104`, to equal what the last full run left. A model that fails runs the original. On the same twelve-restart script the skip count at 4,096 skips was 5,189 full runs, against 5,191 before.

### Stamp, matrices, music, crash map

The 8-byte position-array sample used by `Render_DlRemember` is copied only when `HostBytesMapped` says the 8 bytes sit in MEM1 or MEM2. An unmapped base no longer faults; the sample stays zero.

`CopyDrawBank` still gives up after 16 spins while a writer holds the odd seqlock value. Flush no longer uploads that copy and no longer clears the dirty flag, so the previous bank stays until a stable copy succeeds.

The crash map's sentinel is 8 bytes after the highest host address when that address is an override trampoline whose body lives elsewhere. A full function that sorts last gets a 16 MB tail, so its own bytes are not reported as guest 0. Samples in that tail that are not the function are still attributed to it. Gameplay does not read this map.

Music prepare stores `ctime` next to size and mtime. A write updates `ctime` even when a copy preserves mtime, so that file is hashed again. An existing four-line stamp does not match and is hashed once. The digest is still the cache key. A byte change that updates neither time nor size still hits the old digest.

Play log: `out/SonicColorsRecomp.log` (19,445 lines, written 08:33). Build string in the log: `v0.5.1-dirty`. Scale 3, fullscreen, vsync off, 120 Hz display, RTX 3080, CachyOS, one PS4 pad, guest 60 Hz.

The shipping runtime was read again after the earlier fixes (graphics, audio, input, platform, saves, CPU, kernel, IOS, hardware, and the hooks that run with no debug variable). Test harnesses under `tools/` and vendored libraries were not line-audited.

## What this play session did

No crash and no device-lost. The session saved `system.sav`, `banner.bin`, and `game_0.sav` (four times) and the renames succeeded. NAND is `/home/volt/Decomp/SonicColorsRecomp/userdata`. Linux audio stayed quiet: across 359 status windows the worst counts were 1 underrun, 2 drops, and 3 repeats. WiiConnect24 failed to open `/dev/net/kd/request` at boot (`-29`). That is the missing network device, and the game continued.

Boot took 12.3 seconds to reach the guest entry. The shader manifest on disk was `scr-shadergen-1`; this build is `scr-shadergen-6`, so 2,992 pixel shaders compiled at startup. One of them failed:

`CreatePixelShader failed 80070057` (4096 bytes, `E_INVALIDARG`).

The rest preloaded (330 vertex, 3,801 pixel) in 381 ms.

Frame rate did not hold in heavy scenes. 359 status samples, median unique frames 59.7, minimum 29.5. 88 samples were under 50 unique. The bad windows are the ones with the most draws: about 2,300–2,600 draws, gap 21–24 ms, unique about 30. That pattern shows up in every stretch of the log, not one load. Memory grew from 777 MiB to 1,210 MiB.

The mesh counters at the end of the log:

| | |
|---|---|
| reuse | 21,867,916 |
| rebuild | 54,444,734 |
| stamp CPU | 233 s |
| hash CPU | 15 s |
| bytes stamped | 41.8 GB |

Rebuilds outnumber reuse by about 2.5 to 1. Where that time goes is in the efficiency section below: the 21 ms gap is guest CPU, and the stamp is a separate GX-thread cost.

The 60 Hz spring gate is on, which the log prints at startup. That is the existing wide-spring hold, not a new fault in this session.

## Fixed after this audit

### Vertex format is part of the mesh stamp

`IndexedSourceStamp` mixes the VAT words for every draw. A new shift or component format no longer reuses floats decoded with the old scale. Lists with no indexed attributes skip the guest-memory gather and only mix those VAT words. The kind of list is remembered until the vertex-descriptor words change.

### Single-index NBT hashes all nine components

The stamp size for one NBT index is nine components, matching the loader. Three-index NBT is still three separate vectors.

### Normal matrix loads use the same 32 slots as the shader

`GXLoadNrmMtxImm` and `GXLoadNrmMtxIndx3x3` mask the id with 31. Index 60 (`GX_IDENTITY`) is stored in slot 28, which is what `(positionIndex & 31)` reads. Indices 0–31 are unchanged. The shader was not edited, so the D3D shader cache id stays `scr-shadergen-6`.

### A failed save flush does not replace the previous file

`Fs_WriteFileAtomic` flushes and closes the temp file and checks both. A failure deletes the temp file and leaves the existing save in place. `scr_a6b_host_io_test` still passes, including its atomic save.

### Windows audio restarts a voice that ran dry

After a submit into an empty XAudio queue, the TV voice and the remote-speaker voice call `Start()`. A voice that still has buffers queued is left alone.

### Vertex fetches do not walk off MEM1 or MEM2

Indexed reads go through a bounds check. An index that would land in the unmapped hole, including a null index times the stride, returns zeros instead of faulting. The stamp uses the same check before it hashes.

### Emboss follows a directional light, and Vulkan clamps NaN

If a colour channel uses the emboss light with attenuation mode 2, the bump offset uses the direction at light+13. Point lights still use position minus vertex. A zero-length vector becomes the normal instead of NaN UVs. The Vulkan vertex shader now has the same NaN and infinite-attenuation clamps as the D3D shader. Those shaders are cached by source hash, so only the variants that changed recompile.

### `SCR_PORTABLE=0` is off on Linux

`Platform_IsPortable` and `Platform_UserDir` use `Platform_ExplicitPortable`, which treats `0` and an empty value as off. An installed tree with that variable set uses the XDG directory.

## Inefficiency

### CalcWorld

The sampler used to call every address past the last recompiled trampoline `805B87D0`. Override bodies are registered at their real addresses, and a sentinel stops that tail from inheriting the trampoline. With that fixed, a 2500-draw Tropical Resort window (scale 1, separate NAND) spent the guest samples in `OSWakeupThread`, not in the world-matrix walk.

That call is the idle thread at `803EBF3C`, which wakes one queue and checks interrupts forever. About 90 million of those calls per second were empty. An empty queue with no reschedule flag now returns immediately, and the idle caller sleeps until the timer or a device completion. Guest CPU in that window fell from about 31 ms to about 11 ms. Wall time stayed about 33 ms and unique frames stayed about 26. A thread snapshot in that window shows the idle thread running, the two render threads waiting on the next retrace, and the workers waiting in `OSWaitCond` (`803414e0`). Skipping those retrace waits (`SCR_A152_RENDER_VI_BURST` and `SCR_A154_RENDER_PHASE_BURST`) left the same window at about 28 unique frames. Retried with the current stamp, the same window stayed at about 30 unique frames and a 22 ms gap. Retried again after the stamp fell to 2.2 s: a 2,400-draw window was about 46 unique frames either way, so those switches stay off. After saved meshes stopped re-reading unchanged array bases, and lists with a stable vertex format skipped the list walk, a 2,490-draw window was about 41 unique frames and a 17 ms gap. A 2,448-draw window was about 49. A 5 ms CPU sample of a 2,516-draw window put 344 of 817 gap hits in the idle wait and the rest across hundreds of guest instructions, with no single function above 6 hits. The same sampler after the stamp work, on a 2,247-draw window, put 220 of 571 gap hits in that wait. The next guest address had 7 hits. On the current build a 2,407-draw window at 44 unique frames put 208 of 337 gap hits in that wait. Vertex gather was 19. No guest function was larger. After the stamp stopped hashing array slots a list never reads, that Tropical Resort run stayed at or above 57 unique frames. A 2,415-draw window was about 59. A 2,375-draw window was about 58. The guest time in those windows was still about 9–10 ms.

Models with no character animation, no visibility animation, and no world callback still skip the bone walk when the parent matrix, local matrix, scale, flags, and previous world matrix are unchanged. Animated models still run it: the frame at `+0x18` advances. A native rewrite of only the world-matrix dispatcher was already slower, so it stays out.

### The indexed stamp

Direct lists do not gather guest vertex memory. The mesh log is every 1,048,576 hits instead of every 4,096. Indexed lists whose indices are consecutive and tightly packed are hashed as one sequential span instead of one random load per vertex. A long span is hashed on two independent chains so the next load is not stuck behind one multiply. A window of 256 bytes or more uses eight chains. The bytes covered are the same ones as before, so a mesh is rebuilt exactly when they change. Scattered indices in a window larger than 4 MB are still read one element at a time. A page tracker that skipped unchanged pages races the graphics thread against the guest and would replay a stale mesh, so it is not enabled.

On a Tropical Resort run before the span cache, the mesh log reached 1,401,456 reuses and 2,784,674 rebuilds. Hashing the indexed bytes took 0.60 s for 1,259 MB (about 2 GB/s). Walking the display lists to find those bytes took 19.7 s. The same point after remembering those byte ranges took 13.4 s. Remembering the index and the array slot, then applying whatever base is current, measured 13.6 s at that same point, so a changed base was not the remaining walk. Skipping the vertex-layout decode on that replay measured 13.7 s, with 2,985,699 replays and 1,200,904 full walks. Almost every full walk overflowed the 32-run memory. Raising that to 128 still left 770,000 of 776,000 walks overflowing at the same point, and the stamp took 13.1 s. Sorting those runs and merging the ones that touch made the same stretch take 23.1 s, so that sort is not in the build. Caching the last checked 4 KB page measured 13.3 s against 13.7 s, inside the run-to-run spread, so that cache is not in the build either. A padded stride was stored as one run per index, so a normal mesh overflowed 32 runs immediately. Consecutive indices are now one run even when the stride is wider than the element, and a list can remember up to 8,192 of those runs. A slot with eight or more scattered runs whose touched window is at most 4 MB is hashed as that window in one sequential read. The window includes the gaps, so a change in a gap rebuilds the mesh, and a change in a vertex still does. Refusing a window unless it was small or mostly vertices measured 8.9 s against 8.4 s, so that check is not in the build. At the same point in the run the stamp took 8.4 s, with 1,427,459 reuses and 2,759,307 rebuilds. Full walks fell from 1,200,904 to 8,961, and 1,425 lists still did not fit. The reuse ratio stayed the same. Hashing those windows on eight chains then took 7.9 s at that point, with 1,427,266 reuses and 2,759,500 rebuilds. Replacing that multiply with four CRC32 streams took 9.5 s, so the eight chains stay. Remembering a wide window's digest for the rest of the guest frame hit 913,000 times and the reuse ratio stayed the same, but the stamp took 9.2 s, so that cache is not in the build. Hashing a padded consecutive run as one read, gaps included, took 8.6 s against 7.9 s with the same reuse ratio, so those runs stay one element at a time. Prefetching the next elements and hashing them in one loop took 8.9 s, so that loop is not in the build. Skipping the copy of the command-processor registers until a list changed them took 8.6 s, so the copy stays. A non-temporal prefetch ahead of those wide reads took 9.1 s and left the heavy scene at about 30 unique frames, so that prefetch is not in the build. Mixing each wide window on four lanes instead of eight took 8.6 s, so the eight chains stay. Timing the vertex hash on its own put 6.6 s of a 10.6 s stamp inside that hash; the timer itself added about 2.7 s over the 7.9 s baseline, and it is not in the build. The bytes are still most of the stamp. The guest did not block on a full 32 MB command ring during that Tropical Resort run, so the graphics thread is not holding the guest up there. Of the rebuilds at that point, 2,754,291 had no saved mesh, 5,001 were a changed default matrix, and none were a changed vertex buffer on a mesh that already existed. Skipping the later uploads of lists that stored no buffers left the stamp at 8.1 s and raised replay from 2.1 s to 2.6 s, so those uploads still run. A saved mesh is not hashed again while the array bases it reads stay the same. Lists that write array registers still watch all twelve, because those writes choose the address. Lists that do not write them watch only the slots in the saved runs. The same point then took 3.8 s, with 1,427,454 reuses and 2,759,376 rebuilds. Lists with no command-processor writes also skip that walk when the vertex-format registers are unchanged. Letting lists that do contain those writes skip as well measured the same 2.7 s, so only lists without those writes skip. That 2.7 s point had 1,425,543 reuses and 2,760,776 rebuilds. Of those, 1,268,940 skipped the walk entirely and 2,914,847 still read vertices, almost all of them lists with no saved mesh. Lists that stored no buffers are not hashed again: the same stretch then took 2.2 s at 1,757,634 reuses and 16,625 rebuilds. A 2,444-draw window was about 54 unique frames and a 13 ms gap. A 2,513-draw window was about 46 unique frames and a 16 ms gap. Heavy windows moved with it: about 2,500 draws went from about 30 unique frames and a 21 ms gap to about 41–49 unique frames and a 14–17 ms gap, and about 2,200 draws reached about 60. A base the list reads is hashed again when it moves. Raising the run memory from 8,192 to 32,768 cleared the remaining overflows and took 8.4 s, so the cap stays 8,192. Skipping that hash on a list whose vertices had just changed, and rebuilding the mesh instead, took 8.5 s and raised the replay time from 2.1 s to 2.7 s, with only 3,748 skips, so that skip is not in the build. Of the rehashes left at 2.2 s, the bytes sat in slots whose bases had not moved; an unused slot's pointer had. 262,144 of those rehashes matched the stored hash and none differed. Stamping only the used slots then took 1.25 s at 1,757,199 reuses and 16,684 rebuilds. Replay went from 3.4 s to 3.5 s. A 2,415-draw window was about 59 unique frames and a 2,375-draw window was about 58. The run stayed at or above 57. Splitting that stamp showed the repeat calls already take the fast path: 660,709 of them took 167 ms. The other 569 ms was 3,818 first reads of lists that had no saved runs yet. That window re-read no list whose used bases were already saved, and it hashed no list that writes array registers. The first read is the vertex data the mesh is built from.

### Matrix uploads skip a second copy when the bank did not change

If the XF seqlock is the same value as the last upload, flush does not touch the 0x680-word bank. If a write happened but the bytes match, flush compares in place and does not copy the bank into a second buffer. A real change still copies and uploads.

### Boot compile and music prepare

The play session wrote a `scr-shadergen-6` manifest, so the 2,992-shader compile does not repeat. A cached pixel shader of 4096 bytes failed `CreatePixelShader` with `E_INVALIDARG` and was then stored as a null shader, so that material never drew. A rejected blob is now deleted and compiled from source. Music prepare was hashing the whole 1.2 GB CPK on every launch before it noticed the patched cache already existed. It now reuses the digest while the resolved path, size, mtime, and ctime are unchanged, and the cache key is still that digest, so an unchanged soundtrack hits the existing patch. Timed on this tree: the first call after the stamp was missing rebuilt in 14.3 s, and the next call returned `cache_hit` in 0.002 s. A write that preserves mtime still changes ctime and is hashed again. A byte change that updates neither time nor size keeps the old digest.

## Checked against this log and left as they are

The earlier fixes are in the binary this log ran: list hash on every call, matrix index checked on reuse, 13-byte directory entries, rename does not `remove_all`, close reports a failed flush, disc files in use are not closed, Linux audio does not wait for 30 ms, and saves for this dev tree stay in `userdata/`. None of those produced an error line in this session.
