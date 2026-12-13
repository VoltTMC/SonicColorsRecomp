# Progress log

## 2026-12-09 — A202: D3D11 product restore / drop Vulkan

**Direct `main`.** Product default D3D11 (DXVK on Linux); Vulkan only with
`SCR_ALLOW_VULKAN=1`. Restored pre-A7v D3D11 renderer; `BP()` reads NativeBP
(A191 mirror skip). Matched RTX scale1 uncapped a2g: title/mid **~60** unique;
heavy **~50–57** @ ~2400 draws. Docs `A202_D3D11_PRODUCT_RESTORE.md`. Evidence
`out/a154_phase/s3_a202_d3d11_a2g.log`.

## 2026-12-09 — A200: DX11-cheap Present (GPU sem join)

**Direct `main`.** Default skip CPU draw-fence wait at Present (D3D11
`Video_Present` shape); present status **~8.5→~0.12 ms**. Mid **~59**. Heavy
still **~19.8–20**. Docs `A200_DX11_PRESENT.md`. Evidence
`out/a154_phase/s3_a200_*`.

## 2026-12-09 — A199: DX11-era ApplyBp port (pre-A7v thin store)

**Direct `main`.** ApplyBp inline mask/CommitReg (no PrepareWord); A191 lazy
NativeBP semantics via `EnsureSemanticsFresh` at material/pipe capture. Matched
RTX scale3 a2g×3: heavy still **~19.1**. Profile: present drawFlush fence wait
dominates vs D3D11 present ~0.07 ms — Apply was not the heavy cliff. Docs
`A199_DX11_APPLY_PORT.md`. Evidence `out/a154_phase/s3_a199_*`.

## 2026-12-09 — A197: DX11-shaped Clear / EFB / XFB (finish A190)

**Direct `main`.** Clear → `VkGx_ClearEfb`; EFB→tex → `VkGx_CopyEfbToTexture`;
XFB → `VkGx_PresentXfb` + `EndFrame` (no Seal/Record/FrameCommand). Always on.
Matched RTX scale3 noprof: a2g/a5q heavy still **~19–20** (architecture landed;
heavy unique unchanged). Mid sanity ~57. `unsup=0`. Corrected A185: historical
D3D11 held **~60** @ ~2400 draws. Docs `A197_DX11_CLEAR_EFB_XFB.md`. Evidence
`out/a154_phase/s3_a197_*`.

## 2026-12-09 — A195: drop Vulkan-only leftover vs DX11 sticky

**Direct `main`.** A140 no longer requires xfRegGen under A160 (FillVS covers XF
ambient/material). Mid-window prepPct **~37→~64%**. Direct EFB→tex bypass tried
and reverted (raised bpOnBp; later re-landed correctly as A197). Mid still
**~56–59**; heavy ~20. Docs `A195_DX11_LEFTOVER.md`. Evidence
`out/a154_phase/s3_a195*`.

## 2026-12-08 — A191–A194: DX11 mid-60 cost (post-A190)

**Direct `main`.** Nest BP/OnBP (A191: A188 default off, empty EFB Flush skip,
same-frame EFB→tex coalesce, no g_gx.bp mirror) + nest DL IR (A192: host-endian
BpRun, identity skip, burst host) + A4A host (A193: param refresh opt-in;
stickyFull ~79%). Matched RTX scale3 noprof: a2g mid pooled **~58.1** (A190
**~53**); heavy **~19.8**. A191 gate mid≥58 **PASS**; A194 mid≥60 **not met**.
Docs `A191`–`A194`. Evidence `out/a154_phase/s3_a191*` / `s3_a194*`.

## 2026-12-08 — A190: DX11 A4A architecture mandatory on Vulkan

**Direct `main`.** Flush always fills `GxImmediateDraw` → `VkGx_DrawIndexedA4A`
(no Seal/Assemble/SubmitDraw on draws). A188 later default-off (A191). Matched
RTX: a2g mid **~53**, heavy **~19.8**, `a4aDraw` ~2.3M, no stall. Architecture
does not flip off on mid&lt;60. Docs `A190_DX11_A4A_VULKAN.md`. Evidence
`out/a154_phase/s3_a190*`.

## 2026-12-08 — A187–A189: GX-immediate Vulkan (DX11 A4A shape)

**Direct `main`.** Opt-in `SCR_A187_GX_IMMEDIATE` → `VkGx_DrawIndexedLive` (bypass
Seal/Assemble/retain). A188 skips NativeBP mat/pipe gen bumps (Flush rebuilds
mat/pipe live; tex sticky OK). A189: sealed SubmitDraw stays production default;
live redirect only when A187=1. **Gate mid unique ≥60 not met** (a2g pooled med
**~50**, max 57.7 vs A181 ~57–58) → default **OFF** per stop rule. Evidence
`out/a154_phase/s3_a187*`. Docs `A187`–`A189`. Tests `scr_a187_*` + a7u stubs.

## 2026-12-08 — A182–A186: DX11 full parity phases

**Direct `main`.** A182 per-XFB budget ledger (`tools/a182_dx11_budget.py`,
`A182-present`). Ranked: nest bp/dl/bpOnBp ≫ Flush; presentWait=0 (A186).
A183 pipeGen thin refresh. A184 DL vatCache layout pointer sticky. A185 heavy
=~20 @2.4k draws (DX11 softlock band; no 60@2.4k claim). Mid≥60 **not met**
(~55–58 noprof). Docs `A182`–`A186`.

## 2026-12-08 — A181: immediate Vulkan Flush (DX11-parity path)

**Direct `main`.** Default-ON `SCR_A181_IMMEDIATE_FLUSH`: thin shell drops matGen
gate, skips retain rebuild on Sync thin hits, draws via `VkGx_DrawIndexedImmediate`.
`=0` restores A162 seal/retain path. Docs `A181_IMMEDIATE_VULKAN_FLUSH.md`.
Tests `scr_a181_*`. Matched RTX a5q/a2g: heavy unique **~20.1** both; mid ~800–900
draws ON med **57.1** (gate 58 narrowly missed; OFF **58.7**); thinPct **79.3%**
both; thinSealMs **684→932** OFF (retain). Evidence `out/a154_phase/s3_a181*`.
**Not** claiming DX11 unique60 baseline.

## 2026-12-08 — A179: identical indexed XF / BP fast path

**Direct `main`.** A107 parity for indexed XF (identical-before-Flush) + BP skip
before `PrepareWord`. A178 DL vtx cache **rejected** (default OFF). Docs
`A179_IDENT_FAST.md`, `A178_DL_VTX_CACHE.md`. Tests `scr_a179_*`.

## 2026-12-08 — A178: DL packed vertex decode cache (rejected)

**Direct `main`.** Tried DecodePacked cache in DL/IR replay; hitPct ~4–6%, unique
regression. Default **OFF**. Docs `A178_DL_VTX_CACHE.md`.

## 2026-12-08 — A177: display-list structured replay

**Direct `main`.** Hash-keyed DL IR (4096 slots, fingerprint-before-compile,
volatile-list bail). Matched a5q: **hitPct ~93.6%**, compiles low; heavy unique
still **~20** (parse skip ≠ Apply/Draw cut). Docs `A177_DL_STRUCTURED_REPLAY.md`.
Tests `scr_a177_*`.

## 2026-12-08 — A176: specialised decode accepts texMtxIdx

**Direct `main`.** A161/A171 fast path no longer rejects VATs with tex matrix
indices (still no NBT). Docs `A176_TEXMTX_FAST_DECODE.md`.

## 2026-12-08 — A175: skip redundant descriptor binds

**Direct `main`.** When A5l bind-skip is on, skip `vkCmdBindDescriptorSets` if the
descriptor set and dynamic offsets match the last bind in the CB (common under
A164 xfGenSkip + sticky desc). Stats `A175-present: descSkip=…`.

## 2026-12-08 — A173/A174: BP burst + geom-only tex sticky fix

**Direct `main`.** A173: consecutive `0x61` Apply shares one `HasPendingDraw` probe;
drained `GX_SyncGPU` early-out (`syncHitPct` low — CP waits are usually real).
A174: A163 geom-only was stuck at **0%** (`contentHash==0` blocked tex sticky) →
**geomOnlyPct 75.1%** after fix. Heavy unique still **~20** (med 19.8) — gap ~40 ms
still drawCat/bpFlush/XF/desc/copy/draw, not missing geom-only arm. Docs
`A173_BP_BURST_APPLY.md`, `A174_GEOM_ONLY_TEX_STICKY.md`. Tests `scr_a173_*`.
Evidence `s3_a173.log` / `s3_a174.log`.

## 2026-12-08 — Thin Flush method parity (A162–A169); unique still load-bound

**Status.** Vulkan Flush now matches the DX11 A4A *method* (direct bind/draw
path, no seal IR Assemble→Record for the hot path): A162–A168 thin sticky +
A169 direct `VkGx_DrawPacket` on full-path misses. Est Flush **~2.8 ms @670
draws** (DX11 A4A **~2.1–2.5 ms**). Heavy TR still **~20–21 unique** at
**~2400 draws/xfb** (scale 2 unchanged) — remaining gap is nestDecode/BP × draw
count, not a missing D3D11 Flush style. A170–A172 are nestDecode/BP follow-ons.
Next for unique60: exclusive DL/DrawDone CPU (not more sticky Fill*).

## 2026-12-08 — A172: unlock BP shadow hot path

**Direct `main`.** `GX_ApplyBpWord` no longer takes `s_mu` to set `s_valid` /
reestablish (GX-thread owned). Reset/Invalidate keep the lock. Docs
`A172_BP_SHADOW_UNLOCK.md`. Tests `scr_a172_*`. Heavy unique **~21**.

## 2026-12-08 — A171: multi-UV specialised packed decode

**Direct `main`.** A161 fast path now accepts TEX0–TEX7 (still no NBT/texMtxIdx)
under `SCR_A161_DECODE_OPT`. Matched a5q: fastPct **84%→90.4%**; heavy unique
still **~19–20** — no 60 claim. Docs `A171_MULTI_UV_FAST_DECODE.md`. Tests
`scr_a171_*`.

## 2026-12-08 — A170: default-on BP bulk dispatch (nestDecode)

**Direct `main`.** `SCR_A104_BP_DISPATCH` default ON: consecutive FIFO/DL `0x61`
BP ops share one dispatch run (LoadBP still per-word). A/B heavy unique ~21
(noise vs ~19–20). Docs `A170_BP_DISPATCH_DEFAULT.md`. Tests `scr_a170_*`.

## 2026-12-08 — A169: full-path SubmitDraw → direct VkGx_DrawPacket

**Direct `main`.** `SCR_A169_DIRECT_DRAW_PACKET` default ON: after Assemble into
`LastDrawPacket`, call `VkGx_DrawPacket` (skip FrameCommand Record/Execute for
draws — DX11-like). Clear/EFB/XFB unchanged. Docs `A169_DIRECT_DRAW_PACKET.md`.

## 2026-12-08 — A168: thin id gate drops tex-gen (ThinTexKeyMatches only)

**Direct `main`.** A167 required `thinTexGen` match; TX_INVAL bumps forced full
Seal→Assemble when map key/contentHash were unchanged. A168: mat/pipe gens only;
tex identity via `ThinTexKeyMatches`. Docs `A168_THIN_TEX_GEN_RELAX.md`.

## 2026-12-08 — A166+A167: sticky FillPS skip + thin without sticky-prep gate

**Direct `main`.** `SCR_A166_STICKY_PS_SKIP`: fingerprint TEV/konst/fog/ind BP +
tex dims + XF gen; skip `FillPSConstants` on match. `SCR_A162_THIN_FLUSH` A167:
attempt thin whenever `!texPartial`; gate sealed mat/pipe/tex reuse on gens
(DX11-like). Matched a5q: thinPct **79.5%**, est Flush @670 draws **~2.0–2.8 ms**
(DX11 A4A parity); psSkip only **5.6%**, stickyFull still **37.9%**; mid unique
**~36** (gap ~22 ms) / heavy **~18** (gap ~47 ms) — decode/BP gap beyond Flush.
Docs `A166_STICKY_PS_SKIP.md`, `A167_THIN_ID_GATE.md`. Tests `scr_a166_*`/`scr_a167_*`.
Next: nestDecode/DL + BP OnBP (gap), not more sticky Fill*.

## 2026-12-08 — A164+A165: XF gen skip + sticky FillVS skip

**Direct `main`.** `SCR_A164_XF_GEN_SKIP`: SealXf reuse clears `xfDirty`;
DrawPacket skips XF upload when dirty but `xfGeneration == s_xfLastGen`.
`SCR_A165_STICKY_VS_SKIP`: on A160 sticky prep, skip `FillVSConstants` when XF
mem gen matches last FillVS. Matched a5q/scale3 RTX: vsSkipPct **23.1%**;
xfGenSkipPct **0.0%**; stickyFullPct **37.9%**;
drawMs **10307.7** descMs **1334.1** xfMs **2197.2**;
heavy `unique_xfb` ~19 — no 60 claim. Docs `A164_XF_GEN_SKIP.md`,
`A165_STICKY_VS_SKIP.md`. Tests `scr_a164_*`/`scr_a165_*` (Linux+Wine).
Evidence `out/a154_phase/s3_a164_*`. **Next:** `copyMs`/`recMs` if still gated.

## 2026-12-08 — A163: VkGx geom-only early entry (skip sh/tex/pipe when sticky)

**Direct `main`.** `SCR_A163_GEOM_ONLY_DRAW` default ON: when CB sticky shader /
pipeline / tex already match the sealed `Program*`+`Pipeline*` from the last
draw, `VkGx_DrawPacket` skips IR hash, `UploadTex`, and pipe create — XF + desc +
geom copy + DrawIndexed only. Matched a5q/scale3 RTX: **geomOnlyPct ~72.7%**;
**shMs −29%**, **texMs −28%**, **pipeMs −51%**, draw/thinExec **~−8%** vs A162;
heavy `unique_xfb` still **~19–21** — no 60 claim. Docs `A163_GEOM_ONLY_DRAW.md`.
Tests `scr_a163_*` (Linux+Wine). Evidence `out/a154_phase/s3_a163_*`. **Next:**
`xfMs`/`copyMs`/`descMs`/`recMs` (still dominate DrawPacket).

## 2026-12-08 — A162: thin Vulkan Flush (sticky SubmitDraw → direct DrawPacket)

**Direct `main`.** `SCR_A162_THIN_FLUSH` default ON: when A140 full sticky prep
(not A160 tex-partial) and LastDrawPacket identity still matches, SealGeom/Xf/Cmd
only, in-place packet patch + A116 retain, `VkGx_DrawPacket` direct (skip
Assemble/Record/ExecuteFrameCommand). Matched a5q/scale3 RTX: **thinPct 100%** on
candidates (`thinHit` ≈ A160 full); sticky host seal/assemble/record cut into
`thinSealMs` (~0.5 µs/draw) vs full path; `thinExecMs` still dominates. Heavy
`unique_xfb` still **~20–22** (A161 ~20–23); heavy `GXDrawDone` still **~21–24 ms**
class — no 60 unique claim. Docs `A162_THIN_VULKAN_FLUSH.md`. Tests `scr_a162_*`
(Linux+Wine). Evidence `out/a154_phase/s3_a162_*`. **Next:** VkGx geom-only early
entry inside `VkGx_DrawPacket` (`thinExecMs` / `execMs` bucket).

## 2026-12-08 — A161: vertex decode memset skip + specialised simple packed path

**Direct `main`.** `SCR_A161_DECODE_OPT` default ON: skip redundant PackedSink
per-vert memset; specialised simple POS(+NRM/TEX0/colors/posMtx) packed
decode. Matched a5q: **fastPct ~80%** of verts; heavy `GXDrawDone` med
**~26→~23 ms**; unique still **~20**. Docs `A161_VERTEX_DECODE_OPTIMISATION.md`.
Tests `scr_a161_*`. Evidence `out/a154_phase/s3_a161_*`. **Next:** DL
structured replay / broader decode / SubmitDraw exec — still need DrawDone
≲12 ms for hist 1.

## 2026-12-08 — A160: Flush prep sticky + dirty SealXf (DrawDone still ~25 ms)

**Direct `main`.** `SCR_A160_NESTED_FLUSH_OPT` default ON: Flush prep sticky
ignores XF mem gen (requires `xfRegGen`); live FillVS+viewport; tex-only
partial; dirty-range `SealXf`; ExpandGx null-skip `resize`+raw writes.
Matched a5q/scale3: **prepPct ~19%→~73%**; almost all XF seals partial
(`xfSealBytes` ~10×); no softlock/`DEVICE_LOST`. Heavy `GXDrawDone` still
**~25 ms**, unique **~20**, hist **2–3** — prep/seal memcpy were not the
remaining wall; vertex decode + SubmitDraw exec still dominate. Tests
`scr_a160_*` + prior+2. Docs `A160_NESTED_FLUSH_PREP_OPTIMISATION.md`.
Evidence `out/a154_phase/s3_a160_*`. **Next:** specialized vertex decode /
DL replay reuse inside nestDecode — not more Flush-prep sticky.

## 2026-12-08 — A159: GXDrawDone / topDecode is the three-field gate

**Direct `main`.** A156–A158 rejected or measure-only. A158: picture
begin/driver/wait ~0.1 ms; `MainRenderWalk` ~0.01 ms. Heavy
`MainFrameUpdate` ~30–35 ms is almost all `GXDrawDone` (~25–30 ms), scaling
with draws. That PE wait is the GX thread finishing `topDecode`. A159
DrawDone sync (publish+SyncGPU+ISR, skip sleep) left unique **~20**. Docs
`A156`–`A159`. **Next:** cut exclusive vertex decode + Flush SubmitDraw
inside `nestDecode` (A140 follow-up); not VI/picture/Event.

## 2026-12-08 — A155: picture cadence = game Event handshake ~1/XFB

**Direct `main`.** `A155-set` + `A155-ewait`: `80524404`/`8052f568` Waits and
four Sets each **~1/XFB**. Gap `803414e0` is the high-rate `80555E*` path, not
these. A154 still **~20**. Next: what ticks the `80524404`↔`80524360` object
only every three host fields. Docs `A155_WAKE_LR.md`.

## 2026-12-08 — A154: Thread-B phase burst + C demote-drain still ~20

**Direct `main`.** Burst Thread-B `VIWait` (`8063A450`); demote-drain after
Resume `8063A480` → C **~555**/window; GX still ~1040; unique **~20**, hist
**3**. Opt default **off**. Docs `A154_RENDER_PHASE_BURST.md`.

## 2026-12-08 — A153: GX Suspend skip / Resume burst do not move FPS

**Direct `main`.** Skip dense self-Suspend `80608038` → **~5** unique XFB/s
(starve). Skip `8063A5C8` (`fn_8063A520`) and Resume-burst stay **~20**,
hist **3**. Resume LRs: `8063a2a0`, `801269c0`, `803441ec`, `8063a480`
(1/field). Opts default **off**. Docs `A153_GX_WORKER_SUSPEND.md`.

## 2026-12-08 — A152: render VIWait burst does not move unique XFB/s

**Direct `main`.** A152 LR traces: heavy gap is render `VIWait` (`8063a4e8`)
plus main in `fn_80341430` (`803414e0`). Tried tight/phase burst, VI callbacks,
soft `g_viFieldCount`, always-skip (softlock), and XFB-budgeted synthetic
retrace (SDA bump + callbacks + VI-queue wake). Unique XFB/s stays **~20**;
fields/XFB hist stays **3**. Soft count only inflates `guest_vi_hz`. Not a
software-retrace gate. `SCR_A152_RENDER_VI_BURST` defaults **off**. Trace
hooks stay under `SCR_A151_TRACE`. Next lead: cond signal at `803414e0`.
Docs `A152_RENDER_VI_BURST.md`.

## 2026-12-07 — A151: heavy pictures land on the third VI field

**Direct `main`.** `a5q` heavy windows (about 2300 draws/XFB) count exactly
three VI fields between unique XFBs. GPU draw+EFB is about 8 ms, and every
guest fiber except the idle loop is well under a millisecond per picture.
`fn_803EBF3C` is the idle thread's empty `OSWakeupThread` spin. It is on
the core while the others sleep in `VIWaitNextRetrace`. It is not the work
that builds the picture. No VI-wait was removed. Docs
`A151_TROPICAL_RESORT_THREE_VI_FRAME_CADENCE.md`.

## 2026-12-07 — A150: scale-3 heavy view is three VI fields

**Direct `main`.** `a5q`, 2000+ draws/XFB, RTX 3080, vsync off. Scale 3
(1920×1584) and scale 1 both sit at 20.1 unique XFB/s. Gap is ~41 ms vs
~38 ms of guest CPU; the rest of the 50 ms is the pad to the third 60 Hz
VI field. The equal-count VI spin is 0. Gap samples are the idle
`OSWakeupThread` spin. Nine times the pixels adds ~3 ms, not a new bucket.
No frame-rate change. Docs `A150_SCALE3_TROPICAL_RESORT_PERFORMANCE.md`.

## 2026-12-07 — A150: manual launcher build identity

**Direct `main`.** `./out/SonicColorsRecomp` is the manual-play binary. Two
Linux trees (`build/` and `build/linux-clang`) both linked that path, and the
version object did not follow new commits, so the window title could still
say `b9d62ce`. The version now depends on `.git/HEAD` and `.git/index`.
Startup logs the baked commit, build dir, and A144/A145/A148/A147 defaults,
and warns when `git describe` of the source tree differs. Authoritative
rebuild: `cmake --build --preset linux-clang --target SonicColorsRecomp`.

## 2026-12-07 — A148: native OSSetThreadPriority

**Direct `main`.** A145 `SelectThread` was already on the host (~0.14 ms/frame
in the heavy window). SIGPROF on `a5q` puts the guest time in
`OSRestoreInterrupts`, `fn_80342F40`, `OSWakeupThread`, `SelectThread`, and
`OSSetThreadPriority`. `SCR_A148_PRIO_OPT` (default on) runs the priority-queue
update and `OSSetThreadPriority` on the host, and inlines `mtmsr` around
`OSWakeupThread`. Matched ~2200–2500 draws/XFB: unique XFB/s **28.9 → 29.2**,
gap **34.8 → 34.4 ms**. Not a 10% gain. Light windows stay ~60. No device loss.
Test `scr_a148_thread_priority_test` + A144/A145/A147. CTest registers 0 tests.
Win/iGPU UNVERIFIED.
**Next:** the rest of the ~35 ms guest gap is spread across recompiled code.

## 2026-12-07 — A147: clamp EFB copy and clear to the image

**Direct `main`.** The Tropical Resort freeze is `vkQueueSubmit` in
`Vk_SubmitPresent` returning `-4`. The draw submit before it succeeded; the
GPU had already faulted. Kernel: Xid 13 WIDTH CT at x=320. At that present
(serial ~4792) one EFB copy is `290,220 352×196` (`290+352=642`, past the
640-wide image) and the clear uses the same span. Viewports stayed inside
the EFB. `SCR_A147_GPU_FAULT_FIX` (default on) clamps the copy and the clear.
A clamped a2g run reached frame 8701 with no device loss and no Xid.
`VK_EXT_device_fault` is enabled when the device offers it; the query came
back empty, so the Xid and the copy rect are the evidence. Test
`scr_a147_device_lost_latch_test` + 267 regression. Win/iGPU UNVERIFIED.
**Next:** the heavy-view guest gap (~27–39 unique XFB/s), not another
device-loss pass.

## 2026-12-07 — A146: retire NativeRender commands when execute returns

**Direct `main`.** `Frame::cmds` (cap 262144) kept every draw until a
successful XFB `EndFrame`. After a failed present the log filled, then
`Append` rejected the next present too, so the frame never closed and
every draw logged `command capacity exceeded`. Executed commands,
success or failure, now drop their slot. Counts and retains still last
until the XFB. Test `scr_a146_native_frame_capacity_test` + 266
regression; Linux and Wine OK. The a2g run that was closed on a freeze
had **zero** capacity errors; it died on `vkQueueSubmit (-4)` device
lost, then the previously-lost latch. Win/iGPU UNVERIFIED.

## 2026-12-07 — A145: native SelectThread

**Direct `main`.** `fn_80343140` is `SelectThread`. A positive SDA`+0xFFFFA470`
suspends it. Otherwise it yields a RUNNING thread only when its priority
number is strictly worse than `cntlzw` of the ready bitmap, then unlinks that
one queue head and `OSLoadContext`s it. `SCR_A145_SELECT_THREAD_OPT` (default
on) does this on the host. The switch callback and A100’s second
`SelectThread(0)` stay. Exclusive cost at ~2340 draws is **~0.08 ms/frame**
(~156 calls). a2g ~1000 draws: unique XFB/s **~59–60** (A144 ~54–58). Heavy
views **~30–42** then the usual softlock. Test `scr_a145_select_thread_test`
+ 265 regression; MinGW + Wine OK. Win/iGPU UNVERIFIED.
**Next:** `fn_80342F40` / `fn_80344080` / `fn_803EBF3C`, not another SelectThread pass.

## 2026-12-07 — A144: host walk for OSWakeupThread

**Direct `main`.** `fn_80343F80` is `OSWakeupThread`: unlink the wait queue, mark
READY, append to `RunQueue[priority]`, set the priority bitmap, then
`SelectThread(0)` if anyone was readied. `SCR_A144_GUEST_SCHED_OPT` (default
on) does that walk in the host. The A100 VI-queue second `SelectThread(0)`
stays. a2g ~1000 draws: unique XFB/s **~54–58** (A143 ~50–56). Heavy ~2400:
one sample **~40**, then the usual softlock. Test `scr_a144_guest_sched_test`
+ 264 regression; MinGW + Wine OK. Win/iGPU UNVERIFIED.
**Next:** `SelectThread` (`0x80343140`).

## 2026-12-07 — A143: inline mtmsr for OS interrupt enter/exit

**Direct `main`.** `fn_8033FE10` / `fn_8033FE50` are `OSDisableInterrupts` /
`OSRestoreInterrupts`; both called out-of-line `ppc_mtmsr`. `fn_80343F80` is
`OSWakeupThread` (queue walk + `SelectThread`). Inlined `ppc_mtmsr`: clearing
EE never takes an IRQ; enabling EE calls `ppc_check_irq` only if one is
pending or deferred. a2g scale 1, ~860 draws/XFB: unique XFB/s **~17 → ~60**,
gap **~55 → ~9 ms**. ~2400-draw windows **~12–16 → ~27–35**. Softlock still
intermittent (one title stall discarded). Test `scr_a143_mtmsr_inline_test` +
263 regression; MinGW + Wine OK. Win/iGPU UNVERIFIED.
**Next:** remaining ~30 ms on heavy views (`OSWakeupThread` / `SelectThread`).

## 2026-12-07 — A142: guest gap is recompiled code, not FIFO MMIO

**Direct `main`.** On `a2g` scale 1 the guest-thread gap is ~41–46 ms wall and
~39–44 ms CPU. `GPFifo_Write*` is ~3 ms and typed enqueue ~0.5 ms (~8%). The
rest is recompiled PPC (samples: `OSWakeupThread`, `fn_8033FE10/FE50`,
`fn_80343F80`). Unique XFB/s stays ~17. Scale 3 outdoor softlocked. A4A DX11
~60 remains a documented figure, not a fresh run. Probes
`SCR_A142_GUEST_FIFO_PROF` / `SCR_A142_SAMPLE` default off. Test
`scr_a142_guest_fifo_split_test` + 262 regression; MinGW + Wine OK.
**Next:** those guest functions, not FIFO writes.

## 2026-12-07 — A141: DX11 regression is the guest-thread gap, not topDecode

**Direct `main`.** `--perf` on the outdoor routes: unique-XFB interval is
`FrameLoopWait` in-wait (~0–2.5 ms) + **gap (~55 ms at ~870 draws, ~80–90 ms at
~2400 draws)**. `GX_SyncGPU` ≈ 0. `topDecode` ~18 ms overlaps that gap on the
GX thread and does not explain ~60 ms/XFB. A4A DX11 (`0e33211`, not rebuilt)
recorded ~60 unique_xfb on `a2g`; current Vulkan on that script is **~17**.
Shipped watermark-sized FIFO decode and coalesced GX wake (mutex `Set` was on
every 32-byte publish). **No unique_xfb gain.** Softlock intermittent; Win/iGPU
UNVERIFIED. Test `scr_a141_fifo_wake_coalesce_test` + 261 regression; MinGW +
Wine OK. Docs `A141_DX11_TO_VULKAN_PERFORMANCE_REGRESSION_INVESTIGATION.md`.
**Next:** split the guest gap (recompiled game vs FIFO MMIO) on `a2g`.

## 2026-12-06 — A140: nested BP Flush + draw sticky CPU (default ON)

**Direct `main`.** Exclusive nestDecode: cat Draw ~3.9 ms/XFB, `bpFlushMs` ~2.5,
hottest Flush on TEV 0xE2. Shipped `SCR_A140_NESTED_CPU_OPT` — sticky
InputSnapshot (~96% hit), Flush prep reuse when mat/pipe/tex/xf gens match
(~17% hit; always FillPSConstants), ExpandGx reserve/null-skip. Matched RTX:
unique_xfb **~16.6→~16.6** (no throughput win — decode/SubmitDraw still dominate).
Softlock intermittent; Win/iGPU UNVERIFIED. Tests `scr_a140_*` + 260 regression;
MinGW + Wine OK. Docs `A140_TROPICAL_RESORT_NESTED_BP_DRAW_OPTIMISATION.md`.
Evidence `out/a140_repro/`. **Next (A141):** vertex decode + Flush SubmitDraw
exclusive CPU (not Present/TEV/chunk).

## 2026-12-06 — A139: A136 early-submit chunk 256 (default ON)

**Direct `main`.** Nested exclusive profile: `topDecode` ~19 ms/XFB dominates;
`drawFlush` ~2.6 ms is almost pure A124 fence wait (rotateWait ≈ 0). Shipped
`SCR_A139_NESTED_DRAW_OPT` — default early-submit chunk **256** (was 512; 128
regressed unique_xfb). Matched RTX: **drawFlush −71%**; host present ~6.3→~4.3 ms;
unique_xfb **~17.1→~16.5** (no throughput win — decode still ~19 ms). Softlock
intermittent; Win/iGPU UNVERIFIED. Tests `scr_a139_*` + 258 regression; MinGW +
Wine OK. Docs `A139_TROPICAL_RESORT_NESTED_GX_AND_DRAW_OVERLAP_OPTIMISATION.md`.
Evidence `out/a139_repro/`. **Next (A140):** exclusive nestDecode BP flush + draw
handlers (not Present/TEV/chunk).

## 2026-12-06 — A138: PresentXfb OPAQUE opaque-alpha skip + Acquire/WSI (default ON)

**Direct `main`.** Exclusive Present timers: `xfbMs` ~5.3–6.0 ms/XFB but Acquire+record+
submit only ~0.1 ms; outdoor `compositeAlpha=OPAQUE`. Shipped `SCR_A138_EFB_PRESENT_OPT`
— skip opaque-alpha under OPAQUE (TRANSFER_DST→PRESENT), Acquire GetFenceStatus, stable
WSI caps skip (poll/64). Matched RTX: **opaqueSkip 100%**; **recMs −25%**; unique_xfb
**~16.5→~16.8** (noise, not a throughput win). Softlock intermittent; Win/iGPU UNVERIFIED.
Tests `scr_a138_*` + 256 regression; MinGW + Wine OK. Docs
`A138_TROPICAL_RESORT_EFB_PRESENT_OPTIMISATION.md`. Evidence `out/a138_repro/`.
**Next (A139):** drawFlush / nestDecode BP+draw handlers (Present exclusive CPU exhausted).

## 2026-12-06 — A137: TEV 0xE0–0xE7 OnBP fast path (default ON)

**Direct `main`.** Exclusive top/nest/BP profile: after A136, `bpOnBpMs` ≈ 9.4 ms/XFB
with ~4.3M OnBP calls — almost all changing TEV color/konst (Present xfbMs still
~5.6 ms of that). Shipped `SCR_A137_TEV_ONBP_FAST` / `SCR_A137_GX_DECODE_OPT` —
color skip + konst inline in `GX_ApplyBpWord` (no `Render_OnBP`). Matched RTX:
**onBpCall ~5.4M→53k**; **onBpMs/XFB −1.2**; unique_xfb **~17.1→~16.7** (noise, not
a throughput win). Softlock intermittent; Win/iGPU UNVERIFIED. Tests `scr_a137_*`
+ 254 regression; MinGW + Wine OK. Docs
`A137_TROPICAL_RESORT_GX_DECODE_OPTIMISATION.md`. Evidence `out/a137_repro/`.
**Next (A138):** PresentXfb/EFB-copy CPU and remaining nestDecode BP flush/draw.

## 2026-12-06 — A136: early non-blocking mid-frame draw submit (default ON)

**Direct `main`.** nestDecode is mostly nested BP/draw handlers; Present `drawFlush`
(~3.6 ms/XFB) waited while GPU ran draws submitted only at Present (`midFlush=0`).
Shipped `SCR_A136_EARLY_DRAW_SUBMIT` — submit every 512 draws, rotate frame slot
without waiting; A124 final fence kept. Matched RTX: **drawFlush −30%**; host present
~11→~6 ms; **unique_xfb ~15.2→~16.8**. Softlock intermittent; Win/iGPU UNVERIFIED.
Tests `scr_a136_*` + 252 regression; MinGW + Wine OK. Docs
`A136_TROPICAL_RESORT_XFB_CRITICAL_PATH_OPTIMISATION.md`. Evidence `out/a136_repro/`.
**Next (A137):** done — see A137 entry above.

## 2026-12-06 — A135: Present WaitLastSubmit defer (default ON)

**Direct `main`.** Profiled PresentXfb (~7.4 ms/xfb) vs nestDecode (~5.8 ms/xfb).
Shipped `SCR_A135_PRESENT_WAIT_DEFER` — defer present-fence wait to next Present
entry (CB reset / A7y / GPU_TS still gated); `GetFenceStatus` fast path. Matched
RTX: **presentWaitMs → 0**; entry wait already signaled; host present ~12→~11 ms;
**unique_xfb ~15.5** (not 60). Draw-fence flush + nestDecode remain dominant.
Tests `scr_a135_*` + 250 regression; MinGW + Wine OK. Softlock intermittent;
Win/iGPU UNVERIFIED. Docs `A135_TROPICAL_RESORT_XFB_THROUGHPUT_OPTIMISATION.md`.
Evidence `out/a135_repro/`. **Next (A136):** nestDecode and/or safe-chain drawFlush.

## 2026-12-06 — A134: identical TEV color/konst BP nop (default ON)

**Direct `main`.** A103 outdoor profile: `0xE0–0xE7` had ~6M+ `same=` writes still on the
Special path. Shipped `SCR_A134_TEV_IDENT_SKIP` — A5b-style nop for identical TEV
color/konst; EFB/TLUT/PE/TX_INVAL triggers unchanged. Matched RTX: **tevIdentNop ~6.26M**;
**onBpCall −60%** (10.4M→4.1M); unique_xfb ~15.9. Tests `scr_a134_*` + regression; MinGW +
Wine OK. Softlock intermittent; Win/iGPU UNVERIFIED. Docs `A134_TEV_IDENT_SKIP.md`.
Evidence `out/a134_repro/`. **Next:** nestDecode / PresentXfb (~7.4 ms/xfb) toward 60 FPS.

## 2026-12-06 — A133: skip no-op Render_OnBP (default ON)

**Direct `main`.** Re-profiled outdoor: inclusive BP/`bpOnBpMs` still large but mostly `0x52`
EFB/XFB; ordinary regs paid no-op `Render_OnBP` calls. Shipped `SCR_A133_BP_ONBP_SKIP` —
skip OnBP unless EFB/TLUT/konst (A5f unchanged). Matched RTX: **onBpSkip ~27%**;
bpHandlerMs ~−2%; unique_xfb ~15.9. Tests `scr_a133_*` + regression; MinGW + Wine OK.
Docs `A133_BP_ONBP_SKIP.md`. Evidence `out/a133_repro/`.

## 2026-12-06 — A132: VB/IB base bind + DrawIndexed offsets (default ON)

**Direct `main`.** Post-A131 `recMs`≈430 from per-draw VB/IB binds. Shipped
`SCR_A132_GEOM_BASE_BIND` — bind buffers at base once; `firstIndex`/`vertexOffset` carry
ring placement. Matched RTX: **vbSkip ~98%**; **fallback 0**; **recMs −20%**; **drawMs −3%**;
unique_xfb ~15.9. Tests `scr_a132_*` + regression; MinGW + Wine OK. Docs
`A132_GEOM_BASE_BIND.md`. Evidence `out/a132_repro/`.

## 2026-12-06 — A131: libc memcpy for VB/IB geom uploads (default ON)

**Direct `main`.** Post-A130 outdoor `copyMs`≈600 (`vbCopyMs`≈360) dominated by A5o staged
32-byte `CopyGeomBytes`. Shipped `SCR_A131_GEOM_MEMCPY` — libc memcpy default; staged loop
opt-out only. Matched RTX: **vbCopyMs −39%**; **copyMs −23%**; **drawMs −5%**; unique_xfb ~15.9.
Tests `scr_a131_*` + regression; MinGW + Wine OK. Docs `A131_GEOM_MEMCPY.md`. Evidence
`out/a131_repro/`.

## 2026-12-06 — A130: XF shadow dirty-range patch (default ON)

**Direct `main`.** Outdoor TR `xfMs` dominated by dual full XF memcpy (~6.6 KiB ×2) while dirty
ranges average ~590 B. Shipped `SCR_A130_XF_DIRTY_PATCH` — GPU slot still from `xfmem`;
`s_xfLastCpu` dirty-patched when A5n range metadata is valid. Matched RTX outdoor:
**memcpyMs −31%** (582→400); **xfMs −23%** (792→602); **hostCopyMiB −45%**; **drawMs −4%**;
unique_xfb ~16 (noise). Tests `scr_a130_*` + 240 regression; MinGW + Wine OK. Softlock
intermittent (baseline_r3). Docs `A130_XF_DIRTY_PATCH.md`. Evidence `out/a130_repro/`.

## 2026-12-06 — A129: desc bind skip (REJECTED — ~0.6% hit rate)

**Direct `main` (doc only).** Skip redundant `vkCmdBindDescriptorSets` when set+dynOffs match. Hit rate ~15k/2.4M; recMs/drawMs flat. **Reverted**. Evidence `out/a129_repro/`. Docs `A129_DESC_BIND_SKIP_REJECTED.md`.

## 2026-12-06 — A128: desc full sticky via sealed paramGeneration

**Direct `main`.** A127 hash tax cancelled UBO savings. Shipped default-on `SCR_A128_DESC_PARAM_GEN_STICKY` — mint/copy `paramGeneration` at material seal; Vulkan full sticky is a uint64 compare under A120+A125. Matched warm RTX: **stickyFullPct ~45.5%**; **uboBulk −46%**; **serMs −44%**; **descMs −23%**; **drawMs ~−5%**; unique_xfb noise. Tests `scr_a128_*` + **238** regression; MinGW + Wine OK. Softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A128_DESC_PARAM_GEN_STICKY.md`. Evidence `out/a128_repro/`.

## 2026-12-06 — A127: desc param-hash full sticky (REJECTED — hash tax)

**Direct `main` (doc only).** Restored full sticky under A120 via vertex/fragment param hash (with A125 key). stickyFullPct ~44%; uboBulk/serMs ~−45%; **descMs +7%** (hash cost); drawMs/unique_xfb flat. **Reverted**. Evidence `out/a127_repro/`. Docs `A127_DESC_PARAM_HASH_STICKY_REJECTED.md`.

## 2026-12-06 — A126: XF slot-copy publish (REJECTED — no win)

**Direct `main` (doc only).** Tried CPU-mirror + single 16 KiB XF slot publish vs dual memcpy/memset. Matched TR1: memcpyMs/xfMs/drawMs within noise; unique_xfb flat. **Reverted** to A125 tip. Evidence `out/a126_repro/`. Docs `A126_XF_SLOT_COPY_REJECTED.md`. Next: geom `copyMs` / `recMs`.

## 2026-12-06 — A125: XF STORAGE_BUFFER_DYNAMIC (DescCacheKey ignores xfOff)

**Direct `main`.** Post-A124 outdoor: stickyPartPct ~24% because DescCacheKey included XF ring offset — every XF upload forced desc miss. Shipped default-on `SCR_A125_XF_DYNAMIC_SSBO` — Vulkan XF as dynamic SSBO + bind-time `[xf,vs,ps]`; key omits xfOff. Matched warm RTX: **stickyPartPct 24→80%**; **descUp −74%**; **updateMs −67%**; **descMs −42%**; **drawMs ~−7%**; unique_xfb noise. Pipe-cache version 2 (cold after_r1 discarded). Tests `scr_a125_*` + **236** regression; MinGW + Wine OK. Softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A125_XF_DYNAMIC_SSBO.md`. Evidence `out/a125_repro/`.

## 2026-12-06 — A124: Safe present chain default-on

**Direct `main`.** Post-A123 outdoor TR: `drawFlushMs` still ~5 s wall on present fence; A4m safe chain was opt-in. Shipped default-on `SCR_A124_PRESENT_CHAIN` — record-overlap + draw-fence join before present submit (`=0` restores wait-before-record; full async remains opt-in). Matched RTX: after 3/3 completed (chain=1); baseline softlocked 2/3; unique_xfb ≈15.7 vs baseline r1 15.9 — **no reliable FPS win**. Softlock sample improved on after path (not a softlock-fix claim). Tests `scr_a124_*` + **234** regression; MinGW + Wine OK. A105/A122/A123 intact; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A124_PRESENT_CHAIN_DEFAULT.md`. Evidence `out/a124_repro/`.

## 2026-12-06 — A123: XF SSBO ring 64 MiB (kill outdoor flushXf waits)

**Direct `main`.** Post-A122 outdoor TR: geom flushes gone (A5m) but `flushXf≈450` with `flushWaitMs≈1156` at `peakSlots=1024` (16 MiB XF ring full); `xfMs≈3324` of `drawMs≈6368`; unique_xfb ≈13–14. Shipped default-on `SCR_A123_XF_RING` — XF SSBO **64 MiB** (4096 slots). Matched RTX end-of-run: **flushXf 0**; **flushWaitMs 0**; **xfMs −76%** (3346→785); **drawMs −40%**; peakSlots ≈1701; unique_xfb ≈13.8→14.7 (no 60 FPS claim). Tests `scr_a123_*` + **232** regression; MinGW + Wine OK. Softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A123_XF_RING_CAPACITY.md`. Evidence `out/a123_repro/`.

## 2026-12-06 — A122: BP empty Flush skip (ApplyBpWord)

**Direct `main`.** Post-A121 exclusive BP profile: `bpDispatchMs` ~95 ms, `bpFlushMs` ~1.25 s, `bpOnBpMs` ~8.4 s (XFB-wait dominated); A5k empty Flushes ~1.23 M. Shipped default-on `SCR_A122_BP_EMPTY_FLUSH_SKIP` — same `!HasPendingDraw` gate as A104 XF; Commit/OnBP stay immediate (A5f remains opt-in). Matched ~80 Mi RTX: **skipPct 86.5%**; A5k empty **−95%**; `bpFlushMs`/`topDecodeMs` ~−3% within noise (no FPS claim). Tests `scr_a122_*` + **230** regression; MinGW + Wine OK. A105 cyan path untouched; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A122_BP_EMPTY_FLUSH_SKIP.md`. Evidence `out/a122_repro/`.

## 2026-12-06 — A121: CB-local sticky texture view/sampler reuse

**Direct `main`.** Post-A120: exclusive `texMs` ~111 ms; ~99.9% texCache hits but every used map still did texCache+sampler map finds; ~229 uploads (~60 ms) required. Shipped default-on `SCR_A121_VK_TEXTURE_OPT` — recording-CB sticky image-view+sampler on key+contentHash+sampler/lod (EFB always resolved; hash0 miss). Matched ~80 Mi RTX: **texMs −19.8%** (111.5→89.4); lookMs −79%; sampMs −48%; stickyPct ≈55.8%; uploads unchanged; A120 descMs flat; A119 irPtrSkip ≈91.8%. Tests `scr_a121_*` + **227** regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A121_VULKAN_TEXTURE_EXECUTION_OPTIMISATION.md`. Evidence `out/a121_repro/`.

## 2026-12-06 — A120: Descriptor sticky bookkeeping skip + bulk dynUbo

**Direct `main`.** Post-A119: exclusive `descMs` ~91 ms; sticky full ~2% while partial/miss refreshed ~1 KiB params/bindings every draw. Bulk-only UBO memcpy was neutral. Shipped default-on `SCR_A120_VK_DESCRIPTOR_OPT` — layout-identical dynUbo bulk memcpy + skip sticky params/bindings refresh (partial DescCacheKey set reuse retained; full sticky traded). Matched ~80 Mi RTX: **descMs −26.7%** (90.8→66.5); **drawMs −9.3%**; **execMs −6.5%**; stickyFull=0 under opt; A119 irPtrSkip ≈91.8%; A109–A118 reuse preserved. Tests `scr_a120_*` + **224** regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A120_VULKAN_DESCRIPTOR_PREPARATION_OPTIMISATION.md`. Evidence `out/a120_repro/`.

## 2026-12-06 — A119: Skip FNV IR hash on unchanged interned Program*

**Direct `main`.** Post-A118: `execMs` ~821 ms CPU (not GPU); exclusive `drawMs` ~630 ms dominated by `shHashMs` ~174 ms re-FNV of immutable IR every draw despite ~92% sticky module hits. Shipped default-on `SCR_A119_VK_EXEC_OPT` — `ResolveVsPsHashes` reuses vs/ps FNV when sealed `Program*` unchanged. Matched ~80 Mi RTX: **execMs −17.7%** (821→676); **drawMs −22.7%**; **shHashMs −88.3%** (174→20); irPtrSkipPct ≈91.6%; A118–A109 reuse preserved. Tests `scr_a119_*` + **220** regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A119_VULKAN_DRAW_EXECUTION_OPTIMISATION.md`. Evidence `out/a119_repro/`.

## 2026-12-06 — A118: Material seal miss-path (MissVsPs param skip + bulk Into)

**Direct `main`.** Post-A117: `sealMatMs` ~104 ms with `matAlready` ~9.6%. Miss diagnostics: ~97.5% `missVsPs` (genuine FillVS/FillPS churn), not a defective cache — A112 IR ~100%. Shipped default-on `SCR_A118_MATERIAL_SEAL_OPT` — skip sticky/last-slot param memcmp when match already classified MissVsPs-all; bulk layout-identical `FromLegacyConstantsInto` (no Parameters zero); last-written slot first match + last-slot param reuse (no sticky 1.5 KiB refresh). Matched ~80 Mi RTX: **paramMs −45.7%** (14.4→7.8); **sealMatMs −4.1%** (104→100); matAlready unchanged 9.6%; A112/A111/A116/A114 preserved. Tests `scr_a118_*` + **217** regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A118_NATIVE_MATERIAL_SEALING_OPTIMISATION.md`. Evidence `out/a118_repro/`.

## 2026-12-05 — A117: LastDrawPacket tex copy skip + retain in-place

**Direct `main`.** Post-A116: exclusive `copyMs` ~53 ms dominated assemble residual (tex payload ~18 ms). Shipped default-on `SCR_A117_PACKET_COPY_OPT` — skip LastDrawPacket `GfxTexBind[8]` copy when identity matches under A115 memset-skip; sticky retain in-place geom/XF patch (no table memcpy). Params/keys memcmp skip rejected (net-negative on TR1). Matched ~80 Mi RTX: **copyMs −11.6%** (53→47); **copyTexMs −35%**; **assembleMs −2.6%** (166→162); texSkip ≈222k; retainInPlace ≈193k; A116 retainPct ≈69.5%. Tests `scr_a117_*` + 214 regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A117_NATIVE_DRAW_PACKET_ASSEMBLY_OPTIMISATION.md`. Evidence `out/a117_repro/`.

## 2026-12-05 — A116: Sticky BuildPacketRetains (patch geom/XF)

**Direct `main`.** Post-A115: `assembleMs` ~151 ms with exclusive `retainMs` ~59 ms (~39%) still fully rebuilding retain tables every Sync draw despite stable layout/draw/pipeline/shader/bindings/RT. Shipped default-on `SCR_A116_RETAIN_REUSE` — sticky sealed RetainTable + geom/XF slot patch when pointer identity + Bindings memcmp match. Matched ~80 Mi RTX: **retainMs −15.5%** (59→50); **assembleMs −8.9%** (151→137); retain sticky ≈69.5%; A115–A109 reuse preserved. Tests `scr_a116_*` + 211 regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A116_NATIVE_DRAW_PACKET_ASSEMBLY_OPTIMISATION.md`. Evidence `out/a116_repro/`.

## 2026-12-05 — A115: Sealed-input geom/draw-cmd/assemble fast path

**Direct `main`.** Post-A114: `submitSealMs` ~375 ms; exclusive `sealGeomMs` ~60 ms still re-Interned Flush layouts and fully scanned ExpandGx indices; sticky pipe still hashed layout* every hit; assemble memset’d ~5 KiB packets. Shipped default-on `SCR_A115_SEAL_OPT` — reuse Flush `Layout*`, skip trusted-index validation, sticky `NativeDraw::Command`, skip hot-path packet memset, layout*-first StickyPipeMatches. Matched ~80 Mi RTX: **submitSealMs −21.5%** (375→295); **sealGeomMs −74%**; **sealPipeMs −28%**; drawCmd sticky 82.4%; A114–A109 reuse preserved. Tests `scr_a115_*` + 205 regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A115_NATIVE_DRAW_SEALING_OPTIMISATION.md`. Evidence `out/a115_repro/`.

## 2026-12-05 — A114: Material slot sticky identity + params-only Apply

**Direct `main`.** Post-A113: `sealMatMs` ~205 ms with IR already cheap (A112); exclusive `idMs` ~106 ms dominated HostShaderIdentity Hash/map despite `matShare`≈100%. Shipped default-on `SCR_A114_MAT_SLOT_FAST` — sticky HostShaderIdentity on identical MaterialSnapshot, params-only Apply after match/slot fill, vs/ps-first ParamsMatchSlot, skip GxKeysFromSnapshot when Flush keys present. Matched ~80 Mi RTX: **sealMatMs −47.5%** (205→108); **idMs −80%**; **submitSealMs −21%**; idSticky ~229k/draw-window; A113 assemble/retain unchanged; A112–A109 reuse preserved. Tests `scr_a114_*` + 223 regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A114_NATIVE_MATERIAL_SLOT_REUSE.md`. Evidence `out/a114_repro/`.

## 2026-12-05 — A113: AssembleDrawPacket sticky Layout/RT reuse

**Direct `main`.** Post-A112: `assembleMs` ~203 ms exclusive (outside `submitSealMs`); SealPrimary+FromProgram dominated avoidable work. Shipped default-on `SCR_A113_ASM_REUSE` — sticky Layout by Program*, sticky primary Target by generation+pipeline; SubmitDraw assembles into LastDrawPacket. Bindings sticky rejected (GfxTexBind memcmp slower than BuildBindings). Matched ~80 Mi RTX: **assembleMs −23%** (203→157); **rtMs −76%**; **layMs −64%**; layPct 91.7% / rtPct 89.0%. A112–A109 reuse preserved. Tests `scr_a113_*` + 224 regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A113_NATIVE_DRAW_ASSEMBLY_OPTIMISATION.md`. Evidence `out/a113_repro/`.

## 2026-12-05 — A112: Material miss-path IR/param reuse

**Direct `main`.** Post-A111: `sealMatMs` ~340 ms dominates `submitSealMs`; `matShare` ≈100% but A110 `matAlready` only 9.6% — miss path rebuilt IR every time. Shipped default-on `SCR_A112_MAT_MISS_REUSE` — cache Program on HostShaderIdentity + sticky FromLegacyConstants. Matched ~80 Mi RTX: **sealMatMs −51%** (340→165); **irMs −97%**; **irReusePct 100%**; **submitSealMs −28%**. A110/A111/A109 reuse preserved. Tests `scr_a112_*` + 221 regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A112_NATIVE_DRAW_PREPARATION_OPTIMISATION.md`. Evidence `out/a112_repro/`.

## 2026-12-05 — A111: Pipeline sticky Description reuse

**Direct `main`.** Post-A110: `sealPipeMs` ~432 ms dominated by repeated `FromSealedBatch` (~214 ms) despite Intern hits ~99.9%. NativeBP already generation-gates `StateSnapshot` rebuild. Shipped default-on `SCR_A111_PIPE_SEAL_REUSE` — sticky interned Description when snap+shader+layout+topo+RT match; Flush skips PipelineSnap copy on same `PipelineGeneration`. Matched ~80 Mi RTX: **sealPipeMs −74%** (432→112); **stickyPct 88.9%**; **submitSealMs −36%**; **xfImmMs −19%**. Tests `scr_a111_*` + 218 regression; MinGW + Wine OK. A105 cyan absent; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A111_NATIVE_PIPELINE_SNAPSHOT_REUSE.md`. Evidence `out/a111_repro/`.

## 2026-12-05 — A110: Material seal reuse (Flush hasShaderParams)

**Direct `main`.** Post-A109 audit: `sealMatMs`/`sealPipeMs` dominate SealDrawBatch; XF misses are gen-driven (`xfMissPtr=0`). Root cause: `ParamsMatchSlot` required `batch.hasShaderParams`, but Flush never pre-fills Parameters → `matAlreadySealed` always 0. Shipped default-on `SCR_A110_MAT_SEAL_REUSE` — vs/ps equality implies derived params; ApplyMaterialSlot on reuse. Matched ~80 Mi RTX: **matReusePct 0→9.6%**, **sealMatMs −7.6%**, **submitSealMs −2.2%**; outdoor tails ~52% matAlready. Deferred Execute still unsafe. Tests `scr_a110_*` + regression; MinGW + Wine. A105 cyan absent on early shots; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A110_NATIVE_DRAW_SUBMISSION_CPU_OPTIMISATION.md`. Evidence `out/a110_repro/`.

## 2026-12-05 — A109: XF seal reuse (deferred Execute unsafe)

**Direct `main`.** Audited Imm XF Flush: SubmitDraw cost is seal+Vulkan Execute under A7r Sync; packets borrow single `s_xfSnap` + 2 geom slots ⇒ **deferred Execute unsafe** (S0/S1 alias). Shipped default-on `SCR_A109_XF_SEAL_REUSE` — skip XF snap `memcpy` when source+`xfGeneration` match. Matched ~80 Mi RTX: **xfImmMs −4.5%**; **reusePct≈65.3%** (~65% XF memcpys eliminated). Tests `scr_a109_*` + regression bins; MinGW + Wine OK (`--vk-smoke`). A105 cyan wash absent (late mean `b−rg`≈4–5); VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A109_NATIVE_DRAW_SEALING_BATCHING.md`. Evidence `out/a109_repro/`.

## 2026-12-05 — A108: Imm XF FIFO BE fuse + Forced write

**Direct `main`.** Post-A107 origin/stage profile: ~81% Imm XF is FIFO/`0x10` (A5a already typed-routes SDK Imm); non-identical wall time is ~90% required `Render_Flush`, not BE convert. Selected Option B: default-on `SCR_A108_XF_IMM_FIFO_BE_FUSE` — memcpy+bswap FIFO convert + `WriteWordsForced` after A107 identity reject (DL encode retained). Matched ~80 Mi RTX: `xfImmMs` within noise (Flush-dominated); stage `writeMs` **−9.6%**; fused=100% of FIFO Imm. Tests `scr_a108_*` + 201 regression bins; MinGW + Wine OK. A105 cyan intact; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A108_NATIVE_XF_INGRESS.md`. Evidence `out/a108_repro/`.

## 2026-12-05 — A107: Imm XF identical native-ingress early-out

**Direct `main`.** Post-A106 TR1 exclusive profile: Imm XF (`0x10` / typed ApplyXf) ~634 ms with ~52.5% identical payloads still paying WriteWords+OnXF; BP aggregates remain XFB-wait contaminated. Default-on `SCR_A107_XF_IMM_IDENTICAL_SKIP`: memcmp early-out (no Flush/WriteWords/OnXF); typed empty-flush aligned with A104. Matched ~80 Mi RTX: **xfImmMs −12.5%**; Imm XF flushCall **−54.8%**; topDecode **−6.9%** (no FPS claim). Tests `scr_a107_*` + 198 regression bins; MinGW + Wine OK. A105 cyan intact; A106 hash skip intact; VI/XFB softlock intermittent (`after_r2` stalled, replaced); Win Vulkan/iGPU **UNVERIFIED**. Docs `A107_NATIVE_GX_COMMAND_INGRESS.md`. Evidence `out/a107_repro/`.

## 2026-12-05 — A106: EFB→tex dest-RAM Hash64 skip

**Direct `main`.** Post-A105 TR1 attribution: inclusive `bpOnBpMs` still XFB-present dominated; exclusive CPU inside EFB→tex was unused dest-RAM `Hash64` (`a7mFresh fp=0`). Default-on `SCR_A106_EFB_DEST_HASH_SKIP` skips fingerprint seal (`ramSize=0` ⇒ safe cross-frame miss). Rejected second-`Flush` skip remains reverted. Matched ~80 Mi RTX: **hashMs −100%** (226→0 ms); `bpOnBpMs` **−2.2%**; no whole-path FPS claim. Tests `scr_a106_*` + 195 regression bins; MinGW + Wine OK. A105 cyan intact; VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A106_EFB_XFB_BP_HOT_PATH.md`. Evidence `out/a106_repro/`.

## 2026-12-05 — A105: Tropical Resort cyan wash (A5d TX_INVAL packing)

**Direct `main`.** Full-frame TR cyan wash traced to A5d `GXInvalidateTexAll` typed words `0x661000`/`0x661100` (reg=0 → GEN_MODE corruption). Fix: `0x66001000`/`0x66001100`; IND_IMASK flush-skip requires NativeBP value match. First clean defaults `8fe34b5` (A100); first bad defaults `82047a6` (A101); typo from `caf7a96` (A5d). Tests `scr_a105_*`. RTX×3 outdoor `late20 cyan>25=0`; `unsup=0`. VI/XFB softlock intermittent; Win Vulkan/iGPU **UNVERIFIED**. Docs `A105_TROPICAL_RESORT_BLUE_OVERLAY_REGRESSION.md`. Evidence `out/a105_repro/`.

## 2026-12-05 — A104: ordinary FIFO XF empty-flush skip

**Direct `main`.** A104 attribution showed A103’s large `bpMs` is mostly `Render_OnBP`/XFB-present, not BP dispatch. Selected vertical slice: FIFO/DL `0x10` `LoadXF` skips empty `Render_Flush` when `!Render_HasPendingDraw()` (same nonempty gate as `Flush`), default-on `SCR_A104_XF_IMM_FLUSH_SKIP`. Matched ~80 Mi TR1 RTX: **77.8%** XF empty flushes avoided; `xfImmMs` **−3.5%**; `topDecodeMs` **−0.8%** (within noise — no reliable whole-path FPS claim). Rejected EFB/XFB second-flush experiment remains reverted. Tests `scr_a104_*` + 190 regression bins Linux; MinGW + Wine OK. `unsup=0`; VI/XFB softlock intermittent; iGPU / Win Vulkan **UNVERIFIED**. Docs `A104_XF_FLUSH_OPTIMISATION.md`. Evidence `out/a104_repro/`.

## 2026-12-04 — A103: NativeBP unchanged-write fast path

**Direct `main`.** Profiled NativeBP BP processing after A102 and split prepare / commit / mirror / semantic / generation work. Landed default-on `SCR_A103_BP_FASTPATH`: store BP words and update compatibility mirrors immediately, but skip semantic decode + generation bumps when the effective material/pipeline state is unchanged. Added explicit BP role classification (`Persistent` / `SideEffect` / `Mixed` / `None`) plus separate `materialGeneration` / `pipelineGeneration` for A102 reuse correctness. Matched ~80 Mi TR1 RTX means: `topDecodeMs` **-4.1%**, `bpMs` **-4.5%**, `drawMs` **-3.7%**, `bpCommitMs` **-35%**, `bpSemanticMs` **-75%**, `bpGenMs` **-83%**; ~32k semantic no-ops avoided. Tests `scr_a103_*` + 162 relevant regression bins Linux, MinGW build + Wine OK. Runtime after: `unsup=0` `a7tAttMiss=0` `a87GxFb=0`; VI/XFB softlock still intermittent; iGPU / Win Vulkan **UNVERIFIED**. Docs `A103_NATIVE_BP_HOT_PATH.md`. Evidence `out/a103_repro/`.

## 2026-12-04 — A102: MaterialSnapshot generation reuse (post-A101)

**Direct `main`.** Post-A101 TR1 RTX baseline: FIFO/BP still dominates; material capture is a small `drawMs` slice. Audited A5f (empty Flush/OnBP) — **kept opt-in** (no matched topDecode/draw win; NativeBP commits already immediate). Landed default-on `SCR_A102_MAT_REUSE`: reuse sealed `MaterialSnapshot` when `NativeBP::Generation` + `NativeTransform::RegGeneration` + components match. Early outdoor hit ~6.6%; late outdoor ~43%. Tests `scr_a102_*` (Linux + Wine) + A101/A99–A90/A81/A5 regression (104 bins). Outdoor after_r2 **3001** XFB `unsup=0`. No FPS claim; A100 softlock intermittent; iGPU/Win Vulkan **UNVERIFIED**. Docs `A102_POST_A101_STATE_REUSE.md`. Evidence `out/a102_repro/`. Also filed `BLACK_KNIGHT_PERFORMANCE_COMPARISON.md`.

## 2026-12-04 — A101: default-on A5a–A5e GX submission CPU

**Direct `main`.** Matched TR1 RTX profiles showed unused A5a–A5e SDK→typed adapters (still opt-in) as the largest avoidable FIFO encode/decode cost after A5g–A5k/A5l–A5p defaults. Flip `SCR_A5A_DIRECT` / `A5C_DIRECT_BP` / `A5D_DIRECT_HOT|KSEL` / `A5E_DIRECT_TEXOBJ` to default-on (`!= '0'`). ~79 Mi fifo: `topDecodeMs` **−18%**, Imm XF cat **−56%**, avoided bytes **×22**. Tests `scr_a101_*` (Linux + Wine) + A100–A81/A5 regression. Outdoor r1 ≥3k XFB `unsup=0`. No whole-game FPS claim; A100 softlock intermittent; iGPU not re-measured; Win Vulkan **UNVERIFIED**. Docs `A101_GX_SUBMISSION_CPU_OPTIMISATION.md`. Evidence `out/a101_repro/`.

## 2026-12-04 — A100: guest VI/XFB frame-progression liveness

**Direct `main`.** Case C→A softlock: VI waiter (prio-14 render / `fn_8063A4C8`) left READY on SDA−22904 after `OSWakeupThread` while a higher-prio thread kept the CPU. Fix: after VI-queue wake, `SelectThread(0)`; `VIGetRetraceCount` uses host `g_viFieldCount` + IRQ deliver after IdleWait; `VI::OnEvent` mirrors SDA retrace; `VIWaitNextRetrace` stays SDK sleep path. Tests `scr_a100_*` (Linux + Wine). RTX: `--vk-smoke` OK; outdoor r1 **10201** XFB (`out/a100_repro/`); further outdoor acceptance runs skipped on request. Docs `A100_GUEST_VI_XFB_LIVENESS.md`. Win Vulkan **UNVERIFIED**.

## 2026-12-04 — A99: GPU FIFO liveness (typed-ready drain / SyncGPU)

**Direct `main`.** Fixed host FIFO/GPU sleep invariants: empty-ring drains typed-ready; `GX_SyncGPU` pads gather and waits for typed empty; unconditional wake; `ReserveSlot` no longer holds `s_gpuLock` while typed full. Watchdog `A99-liveness` (+gather/PE). Tests `scr_a99_*` (Linux + Wine) + A98/A97–A5p regression. RTX: `--vk-smoke` OK; 6 TR1 outdoor attempts all stall with **legitimate** drained idle (`gpuSleep=1`, `typedPending=0`, `gather=0`) — guest softlock remains (0/6 ≥10k; A98’s 10201 not counted). Evidence `out/a99_repro/`. Docs `A99_GPU_FIFO_LIVENESS.md`. No FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-04 — A98: runtime liveness (A97 XFB hang)

**Direct `main`.** Fixed A97 deterministic ~1293-XFB hang: BP `PrepareWord`→`Flush`→`CommitReg` (no cull-all before pending flush). PE status read publishes incomplete gather + sync. Watchdog `A98-liveness` counters. Tests `scr_a98_*` (Linux + Wine). RTX: `--vk-smoke` OK; one TR1 run to **10201** XFB outdoor; intermittent drained-FIFO softlock remains (retries stopped for wall-time). Evidence `out/a98_repro/`. Docs `A98_RUNTIME_LIVENESS.md`. No FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-04 — A97: native BP state ownership

**Direct `main`.** `NativeBP` owns BP regs + write-time material/pipeline semantics; FIFO/DL/typed Imm → `ApplyWord`; `CaptureMaterialSnapshot` / pipeline capture leave live `g_gx.bp` decode. Mirror + `SyncFromMirror` for isolation. Tests `scr_a97_*` (Linux 19 + Wine 5) + regression 147. RTX 3080: `--vk-smoke` OK; TR1 hung ~1201 XFB before outdoor shots (known liveness; not fixed here) `unsup=0` `a87GxFb=0`; evidence `out/a97_repro/`. Docs `A97_NATIVE_BP_STATE_OWNERSHIP.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A94: native XF register ownership

**Direct `main`.** `NativeTransform` owns XF regs (`0x1000–0x10FF`) via `WriteRegWords`/`Reg*`; FIFO/typed Imm writers + Flush/material/VS/viewport/MATINDEX capture migrated off live `g_gx.xfregs` (mirror only). A86 mem + A93 indexed path intact. Tests `scr_a94_*` (Linux 17 + Wine 17) + regression 130. RTX 3080: `--vk-smoke` OK; outdoor `stg110` `unsup=0` `compatApply=0` A81 black-rect 0/77 late; evidence `out/a94_repro/`. Docs `A94_NATIVE_XF_REGISTER_OWNERSHIP.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A93: native indexed-XF execution (tex/light)

**Direct `main`.** Tex/Light (and shared Pos/Nrm) indexed XF: Resolve CP at A84-ordered apply → `ExecuteIndexedXfNative` → `NativeTransform::WriteWords`. Normal path no longer enters `GX_ApplyIndexedXf` (compat/oracle only). Guest mem still read at execute. Tests `scr_a93_*`. Docs `A93_NATIVE_INDEXED_XF_EXECUTION.md`. A92–A86/A5l–A5p/A81/A5q intact. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A92: native vertex InputSnapshot (CP/VAT/array/mtx)

**Direct `main`.** `Render_Draw` captures sealed `NativeVertex::InputSnapshot` (VCD/VAT layout + CP array EAs/strides + XF default mtx); `DecodeInto`/`DecodePacked` consume the snapshot (no live CP_ARRAY/XF_MATINDEX). A7i packed path + `NativeVertex::Layout` unchanged. Tests `scr_a92_*`. Docs `A92_NATIVE_VERTEX_INPUT_SNAPSHOT.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A91: typed pipeline StateSnapshot at Flush

**Direct `main`.** GX CMODE0/ZMode/GEN_MODE lower into `NativePipeline::StateSnapshot` at Flush; SealPipeline applies the snapshot (no BP/`GfxCull` decode at seal). Schema 3 identity + A90 material path intact. Tests `scr_a91_*`. Docs `A91_NATIVE_PIPELINE_SNAPSHOT_CAPTURE.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A90: direct native shader sealing (no GX key round-trip)

**Direct `main`.** Flush captures sealed `MaterialSnapshot`; SealMaterial uses `FromMaterialSnapshot` → `Program` (no `BuildVSKey`/`BuildPSKey`/`FromGxKeys` on normal path). A87 IR/cache identity unchanged; `FromGxKeys` oracle + `SCR_A87_GX_SHADER_FALLBACK` diagnostic-only. A89–A86/A5l–A5p/A81/A5q intact. Tests `scr_a90_*`. Docs `A90_DIRECT_NATIVE_SHADER_SEALING.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A89: native cull / raster state for Vulkan

**Direct `main`.** GX GEN_MODE / `GfxCull` lower to host `CullMode` at SealPipeline; Vulkan drops `GfxCullHwMode`. Schema v3. A88 blend/depth + A87 shader IR + A86–A81/A5l–A5p/A5q intact. Tests `scr_a89_*`. Docs `A89_NATIVE_RASTER_STATE_IR.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A88: native blend/depth pipeline state for Vulkan

**Direct `main`.** GX CMODE0/ZMode lower to host `BlendFactor`/`CompareOp` at SealPipeline; Vulkan drops `GxBlend*ToVk`/`GxDepthCompareToVk`. Schema v2. Logic-op bits sealed for identity (Vk logic still off = pre-A88 behaviour). A87–A86/A5l–A5p/A81/A5q intact. Tests `scr_a88_*`. Docs `A88_NATIVE_PIPELINE_STATE_IR.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A87: native shader IR authoritative for Vulkan

**Direct `main`.** Sealed `NativeShader::Program` is the sole Vulkan shader compile/cache identity (`Hash(vs/ps)`); GX `FromGxKeys` stays at SealMaterial. `SCR_A87_GX_SHADER_FALLBACK=1` diagnostic only. A86 NativeTransform + A84/A85/A5l–A5p/A81/A5q intact. Tests `scr_a87_*`. Docs `A87_NATIVE_SHADER_MATERIAL_IR.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A86: native transform state for Vulkan draws

**Direct `main`.** Authoritative `NativeTransform` XF mem store; FIFO/typed Imm+Idx writers update it (mirror `g_gx.xfmem` for compat). Flush binds `FloatMem()` by default (`SCR_A86_NATIVE_TRANSFORM=0` legacy). Seal/Vulkan unchanged aside from source pointer. A84/A85/A5l–A5p/A81/A5q intact. Tests `scr_a86_*`. Docs `A86_NATIVE_TRANSFORM_STATE.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A85: Tex/Light indexed XF typed front-end

**Direct `main`.** Audit: no SNCP8P SDK writers for `0x30`/`0x38`; outdoor `op30` ≈ DL-equal to `0x20`/`0x28`, `op38=0`. No invented PPC overrides. Formalised typed banks via `GfxNative_MakeTexMtxIndx` / `MakeLightObjIndx` / `EnqueueIndexedXfCmd`; FIFO/DL `LoadIndexedXF` → `MakeFromFifo` → same apply. `SCR_A5H_DIRECT_INDEXED_XF_EXT` default ON. A84 ordering preserved. Tests `scr_a85_*`. Docs `A85_INDEXED_TEX_LIGHT_XF.md`. A5l–A5p/A81/A5q intact. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A84: fix indexed-XF drain vs FIFO decode ordering

**Direct `main`.** A83 default-on direct idx XF could apply before CP array updates in the same publish batch were decoded, loading matrices from the wrong guest base (jumbled/swapped model transforms). Fix: `s_fifoDecodedW` + interleaved `ProcessFifoAndTyped`; direct path stays default-on. Tests `scr_a84_*`. Docs `A84_INDEXED_XF_MATRIX_ROUTING.md`. A5l–A5p on; A81/A5q intact. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A83: native GX front-end (indexed XF default-on)

**Direct `main`.** Audit selected indexed XF (A5g–A5k) as the highest-value remaining FIFO encode/decode hot path. Default-on: `SCR_A5G_DIRECT_INDEXED_XF`, `SCR_A5H_INDEXED_XF_PLAYBACK`, `SCR_A5I_INDEXED_XF_APPLY`, `SCR_A5J_INDEXED_XF_DISPATCH`, `SCR_A5K_INDEXED_XF_FLUSH_OPT` (`=0` disables). Canonical `GfxNativeIndexedXfCmd` shared by direct SDK and FIFO `LoadIndexedXF`. A5h-EXT / `0x30`/`0x38` stay FIFO. A5l–A5p default-on; A81 sticky + A82 A5q CLOSED preserved. Tests `scr_a83_native_indexed_xf_path_test` + A5g–A5k/A81. Docs `A83_NATIVE_GX_FRONTEND.md`. No whole-game FPS claim; Win Vulkan **UNVERIFIED**.

## 2026-12-02 — A82: outdoor visual sign-off (A5q CLOSED)

**Direct `main`.** RTX 3080 Tropical Resort Act 1 XFB-paced route; late outdoor A81 black-rect **0/316**; A5q outdoor **CLOSED**. See `docs/A82_OUTDOOR_VISUAL_SIGNOFF.md`.

## 2026-12-02 — A81: A5l sticky invalidate after EFB-copy

**Direct `main`.** Outdoor ~104×98 black rect over Sonic with A5l–A5p on: sticky pipe/vp/scissor not invalidated after silent EFB-copy rebind. Fix `InvalidateStickyDesc()`; A5l–A5p stay default-on. Tests `scr_a81_*`. See `docs/A81_OUTDOOR_BLACK_RECTANGLE.md`.

## 2026-12-01 — A80: GX/EFB dark-frame localisation + watchdog frame health

**Direct `main`.** Correlated EFB↔swapchain dumps prove pure-black/sparse boot XFBs already exist in the guest EFB (faithful present). Added `a80_frame_health` (draws-since-clear classification; hold last-good on first clear-only after content; watchdog stall/recovery counters). A5l–A5p stay default-on. Outdoor `stg110` with defaults shows a black rectangle over Sonic in EFB (unopt outdoor does not) — A5q outdoor sign-off still open; no FPS claim. Tests `scr_a80_*`. Linux+MinGW build OK; RTX 3080 captures under `out/a80_repro/`.

## 2026-12-01 — A7x: Wayland opaque present (real duplicate-window / dark FS)

**Direct `main`.** Reproduced on RTX 3080 KWin Wayland with full-desktop captures: one top-level game window; “640×480 inset” was the FPS overlay on a compositor-black fullscreen. EFB/ActiveWindow had correct RGB while desktop mean ≈1–4 because XFB blit preserved EFB **alpha=0** and letterbox clear used a=0 — Wayland blended the game away. Fix: prefer BGRA UNORM, select OPAQUE composite alpha, opaque letterbox clear, post-blit **opaque-alpha** pass (A-only write 1.0), wire `Perf_OnPresent*`. Docs `A7X_WAYLAND_PRESENT_AND_DUPLICATE_WINDOW.md`; `scr_a7x_*` tests. After: desktop mean matches ActiveWindow; no 640×480 luminance boundary; `present_calls`/`draws/xfb` live. A5q outdoor still open — no FPS claim.

## 2026-12-01 — A7w: duplicate windows + Vulkan fullscreen presentation

**Direct `main`.** Root causes: (1) launcher handoff could leave a mapped SDL surface; hide+destroy + event drain. (2) Vulkan never polled `Window_TakeResized` (D3D11 did), and Wayland fullscreen settle raced the first swapchain — a stale small extent under a fullscreen shell looked like a second 640×480 top-left surface on a dark/empty display. Fix: pump settle in `Window_Create`, `Vk_SyncSwapchainToWindow` on acquire, `Scr_ChooseSwapchainExtent`. Docs `A7W_WINDOW_AND_PRESENTATION.md`; `scr_a7w_*` tests. Linux+Wine A7w PASS; RTX 3080 fullscreen 1920×1080 window=swapchain, letterbox fill 1920×1080; windowed 1912×1040 matched; EFB shots show menus/cutscenes with normal brightness (`out/a7w_shots/`). A5q outdoor visuals still unsigned-off — no FPS claim.

## 2026-12-01 — A7v: Vulkan-only renderer / D3D11 retirement

**Direct `main`.** Removes D3D11/DXGI/DXVK/vkd3d from the app; `Flush` is Vulkan-only; launcher uses SDL3 Renderer ImGui; A5l–A5p opts default on; `scr_a7v_*` tests. Linux A7a–A7v + Wine A7v PASS; RTX 3080 `--vk-smoke` + ~70s `--skip-launcher` gameplay: device RTX 3080, swapchain 1280×720 mailbox, `unsup=0`, A5l–A5p logged on, overlay=ok — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7u: separate native Vulkan backend from GX compatibility

**Direct `main`.** Moves Vulkan execution to `runtime/render/vulkan/` (`vulkan_backend.*`, device/SPV). GX staging adapters remain in `runtime/gx/vk/vk_gx_compat.cpp`. EFB copies take `NativeEfbCopyRequest`; `vulkan_backend.h` excludes `gfx_draw` / private GX protocol headers. Ops types in `native_operations.h`. `scr_a7u_vulkan_backend_boundary_test` enforces include/`g_gx` rules. Linux A7a–A7u + Wine A7u/A7t/A7s/A7r PASS; RTX 3080 `--vk-smoke` OK; ~55s gameplay ~3001 XFB `a7tAttPub=2` `a7tAttLook=524364/524364` `a7tAttMiss=0` `a7rFrmFail=0/0` `a7sRtFail=0` `unsup=0` — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7t: native render-target attachment resource ownership

**Direct `main`.** Extends A7s/A7q: sealed `AttachmentRef` resources (`acquired`, colour/depth roles); host lookup by exact id+generation; Vulkan `ResolveSealedTargetAttachments` replaces `RequireSealedPrimaryTarget`; backend binds map refs→`Img*`. Sync / single-EFB behaviour unchanged. `scr_a7t_native_target_resources_test` + A7a–A7s regression (Linux + Wine/MinGW). Docs `A7T_*`. RTX 3080: `--vk-smoke` OK; ~901 XFB `a7tAttPub=2` `a7tAttLook=154690/154690` `a7tAttMiss=0` `a7sRtFail=0` `a7rFrmFail=0/0` `unsup=0` — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7s: native render targets and attachments

**Direct `main`.** Extends A7e/A7k/A7l/A7q/A7r: `NativeRenderTarget::Target` seals colour/depth identity; draw/clear/EFB carry sealed targets; pipeline key includes attachment formats; Vulkan `RequireSealedPrimaryTarget` (no active GX/EFB inference). Sync / frame stream unchanged. `scr_a7s_native_render_target_test` + A7a–A7r regression (Linux + Wine/MinGW). Docs `A7S_*`. RTX 3080: `--vk-smoke` OK; ~901 XFB `a7sRtSeal=80354` `a7sPkt/Clr/Efb=65969/900/13485` `a7sRtFail=0` `a7rFrmFail=0/0` `unsup=0` — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7r: native frame command stream

**Direct `main`.** Extends A7e/A7l/A7q: `NativeRender::FrameCommand` / `Frame`; Record→Execute Sync path for Draw/Clear/EFB/XFB; `VkGx_ExecuteFrameCommand`; XFB ends frame. No async/render-graph. `scr_a7r_native_frame_stream_test` + A7a–A7q regression (Linux + Wine/MinGW). Docs `A7R_*`. RTX 3080: `--vk-smoke` OK; ~901 XFB `a7rFrmCmd=78246` `a7rFrmEnd=901` `a7rFrmFail=0/0` `unsup=0` — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7q: native GPU resource lifetime and retirement

**Direct `main`.** Extends A5q/A7l/A7p: `NativeLifetime::RetainTable` on sealed packets; generation/stale-handle detection; `FenceEpochModel` mirrors all-slot retire rules; VkGx tex generation + retire/shutdown drain counters. Sync unchanged. `scr_a7q_native_resource_lifetime_test` + A7a–A7p regression (Linux + Wine/MinGW). Docs `A7Q_*`. RTX 3080: `--vk-smoke` OK; ~901 XFB `a7qRetain=62960/0` `a7pResFail=0` `unsup=0`; later `a7qTexRetireQ/D=101/101` `a7qWaitAll=101` — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7p: native shader resource layout and bindings

**Direct `main`.** Extends A7c/A7f/A7l/A7n/A7o: `NativeResource::Layout` / `Bindings`; layout from `NativeShader::Program`; sealed on `NativeDrawPacket`; Vulkan DSL derived from native layout; sticky/usedMaps consume sealed bindings (no mutable GX). Sync / A5o–A5q unchanged. `scr_a7p_native_resource_binding_test` + A7a–A7o regression (Linux + Wine/MinGW). Docs `A7P_*`. RTX 3080: `--vk-smoke` OK; ~901 XFB `a7pResLay=62960` `a7pResBind=62960` `a7pResFail=0` `unsup=0` — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7o: native shader parameters and GPU UBO layout

**Direct `main`.** Extends A7d/A7f/A7l: `NativeShader::Parameters` + `GpuVertexUbo`/`GpuFragmentUbo`; SealMaterial translates FillVS/PS into host params; `NativeDrawPacket` carries `shaderParams` (not `VSConstants`/`PSConstants`); Vulkan dynUbo upload serializes native params only. Sync / shader identity unchanged. `scr_a7o_native_shader_parameters_test` + A7a–A7n regression. Docs `A7O_*`. RTX 3080: `--vk-smoke` OK; ~901 XFB `a7oParamSeal=68419` `a7oParamMiB=48.55` `unsup=0` — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7n: native texture decode and upload

**Direct `main`.** Extends A7c/A7m: `NativeTexture::Upload` / `ContentIdentity`; GX formats decode at the Flush boundary straight into the A7c host pixel cache (`PrepareTexDecode` / `FinishTexDecode`); `VkGx` `UploadTex` consumes sealed host RGBA8 (`nativeUpload`) — no GX decode or guest tex RAM in Vulkan. Sync / A5q retirement unchanged. `scr_a7n_native_texture_upload_test` + A7a–A7m regression. Docs `A7N_*`. RTX 3080: `--vk-smoke` OK; ~901 XFB `a7nDecPrep=6552` hit/miss=`6388/164` `a7nDecFail=0` `a7cTexPix=0` (direct decode, no seal memcpy) `unsup=0` — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7m: EFB-copy freshness without Vulkan guest RAM

**Direct `main`.** Extends A7l: `VkGx_LookupEfbCopy` consumes sealed `NativeEfbCopyLookup` (boundary-captured dest-RAM fingerprint); Vulkan no longer `PhysPtr`-hashes guest memory. Cross-frame freshness preserved. `scr_a7m_efb_freshness_test` + A7a–A7l regression. Docs `A7M_*`. RTX 3080 smoke; no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7l: sealed native draw packet

**Direct `main`.** Extends A7k: assembles immutable `NativeDrawPacket` from A7a–A7k seals; `NativeRender_SubmitDraw` → `VkGx_DrawPacket` (Vulkan no longer treats `GfxDrawBatch` as authoritative). Sync unchanged. `scr_a7l_native_draw_packet_test` + A7a–A7k regression. Docs `A7L_*`. RTX 3080 smoke; no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7k: native graphics pipeline identity

**Direct `main`.** Extends A7j: sealed `NativePipeline::Description` (shaders, layout, topology, raster, depth, blend, write mask) on `GfxDrawBatch`; Vulkan `GetOrCreatePipe` / PipeKey consume it (no mutable GX BP). Viewport/scissor remain dynamic. A5o/A5p + `VkPipelineCache` retained. `scr_a7k_native_pipeline_test` + A7a–A7j regression. Docs `A7K_*`. RTX 3080 smoke; no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7j: native draw commands and index representation

**Direct `main`.** Extends A7i: sealed `NativeDraw::Command` (list topology, U32 index ranges) on `GfxDrawBatch`; GX prims expand via `NativeDraw::ExpandGxPrimitive`; Vulkan draws from `nativeDraw` only. Index validation at seal. Sync unchanged. `scr_a7j_native_draw_command_test` + A7a–A7i regression. Docs `A7J_*`. RTX 3080 smoke; no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7i: direct native vertex loading

**Direct `main`.** Extends A7h: Vulkan path decodes GX attributes straight into packed `NativeVertex::Layout` bytes in the A7b pending geom slot (`VertexLoader_DecodePacked` + `NativeRender_GeomAppendPacked`); SealGeom adopts without a `HostVertex[]`. Shared GX fetch/convert with D3D `HostVertex` sink. Sync unchanged. `scr_a7i_direct_native_vertex_loader_test` + A7a–A7h regression. Docs `A7I_*`. RTX 3080 smoke; measure avoided HostVertex MiB — no FPS claim. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7h: packed native vertex stream

**Direct `main`.** Extends A7g: `NativeVertex::Layout` is a packed byte schema (`schemaVersion=2`); `PackFromHostVertices` writes only required attributes into the A7b arena; Vulkan binds `layout.stride` and declares GLSL inputs from `attribMask`. D3D11 keeps `HostVertex`. Sync unchanged. `scr_a7h_native_vertex_stream_test` + A7a–A7g regression. Docs `A7H_*`. RTX 3080 smoke; measure in/out MiB — no speedup claimed. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7g: native vertex layout

**Direct `main`.** Introduces `runtime/render/native_vertex_layout.*`: GX VCD/VAT → typed immutable `NativeVertex::Layout` (HostVertex schema + presence); Vulkan pipeline vertex input derived from layout (no live VCD/VAT). SealGeom interns layout onto `GfxDrawBatch`; PipeKey includes layout identity (collision-safe). Sync / A5o–A5p / A7a–A7f unchanged. `scr_a7g_native_vertex_layout_test` + A7a–A7f regression. Docs `A7G_*`. RTX 3080 smoke; no speedup claimed. A5q outdoor visuals still unsigned-off. D3D11 still uses fixed HostVertex input without the IR.

## 2026-12-01 — A7f: host-native shader / material IR

**Direct `main`.** Introduces `runtime/render/native_shader_ir.*`: GX `VSKey`/`PSKey` → typed immutable `NativeShader::Program`; Vulkan GLSL generation consumes IR only (no live `g_gx` / key bitfields). SealMaterial interns IR onto `GfxDrawBatch`. Sync / A5o–A5p caches / A7a–A7e ownership unchanged. `scr_a7f_native_shader_ir_test` + A7a–A7e regression. Docs `A7F_*`. RTX 3080 smoke; no speedup claimed. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7e: native clear / EFB / XFB facades

**Direct `main`.** Extends NativeRender with sealed `NativeClearRequest` / `NativeEfbCopyRequest` / `NativeXfbPresentRequest`; Vulkan clear/EFB-copy/XFB-present go through `NativeRender_Clear` / `CopyEfb` / `PresentXfb`. EFB dest RAM fingerprint captured at the GX boundary; Sync / VI pacing / A5q retirement unchanged. `scr_a7e_{clear,efb,xfb}_facade_test` + A7a–A7d regression. Docs `A7E_*`. RTX 3080 smoke; no speedup claimed. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7d: native material/shader-key ownership

**Direct `main`.** Extends `NativeRender_SealDrawBatch`: shared canonical `VSKey`/`PSKey` identity cache (hash accel + `memcmp` equality) and per-draw `VSConstants`/`PSConstants` + blend/depth/cull/viewport ping-pong slots. Sync / A5o–A5p shader·pipeline caches unchanged. `scr_a7d_material_ownership_test` + A7a–A7c regression. Docs `A7D_*`. RTX 3080 smoke; no speedup claimed. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7c: native texture/sampler ownership

**Direct `main`.** Extends `NativeRender_SealDrawBatch`: shared host RGBA cache keyed by `(key, contentHash)`; sampler fields sealed as values; EFB/identity-only paths drop guest texel pointers. Sync / A5q VkImage retirement unchanged. `scr_a7c_texture_ownership_test` + A7a/A7b regression. Docs `A7C_*`. RTX 3080 smoke; sharing avoids per-draw full copies when identity matches — no speedup claimed. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7b: native vertex/index ownership

**Direct `main`.** Extends A7a `NativeRender_SealDrawBatch`: ping-pong host snapshots for verts/indices so `VkGx_Draw` never reads Flush `s_verts`/`s_indices`. Sync submission / fences unchanged. `scr_a7b_geom_ownership_test` (mutation, destroy, multi-draw slots, fail-clear) + A7a regression. Docs `A7B_*`. RTX 3080 smoke; no speedup claimed (extra geom memcpy). A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A7a: native rendering boundary (XF seal)

**Direct `main`.** Audited GX→Vulkan; formalised `GfxDrawBatch` + `native_render.h` as the host draw contract. Vertical slice: `FlushVulkan` → `NativeRender_SubmitDraw` seals XF into a host snapshot so `VkGx_Draw` never reads `g_gx.xfmem`. Always on (no env). FIFO/TEV/BP/CP unchanged. `scr_a7a_native_render_test`; docs `A7A_*`. RTX 3080: `--vk-smoke` OK; 90s unopt ~536k draws / `unsup=0` (no visual sign-off). A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A6f: Vulkan launcher settings

**Direct `main`.** Root cause: Vulkan `Renderer_Init` skipped `Video_Init`/`Overlay_Init` and present/samplers ignored `g_config`. Shared `Present_ComputeLetterbox`; AF via `samplerAnisotropy` + `VkGx_ResetSamplers`; ImGui `overlay_vk` on present CB; live vsync recreate; `scr_a6f_launcher_settings_test`. HD texture packs remain D3D11-only. Docs `A6F_*`. A5q outdoor visuals still unsigned-off.

## 2026-12-01 — A6e: Vulkan as default renderer

**Direct `main`.** `Gfx_DefaultBackend` / fresh `config.ini` / missing `renderer=` → **vulkan**; explicit `d3d11` preserved; invalid → vulkan. Precedence CLI > `SCR_RENDERER` > config > default. Settings Renderer combo; FATAL Vulkan init with no silent D3D11 fallback. `scr_a6e_renderer_default_test`; docs `A6E_*`. A5q TR1 outdoor character/HUD **still not visually signed off**. No GX rewrite / no new opt-in for the default.

## 2026-12-01 — A6d: bounded async DI / host asset I/O

**Direct `main`.** `runtime/ios/async_io.*` — 1–4 workers (default 2), bounded queue, seq-ordered `Poll` delivery; DI `dev_di` hostBuf staging then game-thread memcpy→guest + IOS delayed reply; `disc.cpp` resolve-under-lock / unlocked `HostIo_ReadAt`; `host_inflate` zlib helper; `scr_a6d_async_asset_io_test` (concurrency, OOO hold, cancel, shutdown, inflate). Guest DI/FS ABI, CPK/AAX, NAND fixtures unchanged. Profile: `SCR_A6D_IO_PROFILE`. Docs `A6D_*`. No GX/Vulkan/AX-timing changes.

## 2026-12-01 — A6c: AX host audio convert / buffer path

**Direct `main`.** Shared `runtime/audio/audio_convert.*` bulk BE→LE stereo convert+volume; Linux/Win `AudioOut_PushDSP` write into reserved staging (no per-sample `push_back`); Windows XAudio2 submit buffer recycle pool; `audio_ring.h` + `scr_a6c_ax_audio_buffer_test`; profile via `SCR_A6C_AUDIO_PROFILE`. Microbench ~1.8× vs legacy push_back convert. AX/DSP/AI DMA timing and batch underrun/drop policy unchanged. Docs `A6C_*`. No GX/Vulkan changes.

## 2026-12-01 — PR consolidation + A6b host I/O

**Workflow:** Outstanding stacked PRs #9→#10→#11→#13 merged into `main` (merge commits). Future work commits directly to `main` (no feature PRs). `main` is not branch-protected.

**A5q:** Merged for integration only — TR1 outdoor character/HUD **not** visually signed off.

**A6b:** `runtime/ios/host_io.*` — buffered open cache + `pread`/`ReadFile` offset reads under disc HLE; sized NAND open reads; `scr_a6b_host_io_test`; docs `A6B_HOST_FILESYSTEM_AND_DISC_IO.md`. Guest FS/DI ABI, DI ordering, CPK/AAX, NAND fixtures unchanged. No GX/Vulkan changes.

## 2026-11-30 — A5q follow-up: XFB-paced markers; TR1 entry parity

**PR #11** still open on `a5q-vulkan-rendering-correctness` (base A5p). **Not visually signed off.**

- Input scripts: `SCR_A5Q_SCRIPT_BY_XFB=1` paces by `g_framesPresented/60` (wall-clock burned map inputs → prior `stg410`; XFB pace reaches `stg110` on D3D+VK).
- Sidecars enriched (`script_t`, `guest_vi`, `xfPos0T`, optional A1b pose). **Do not enable `SCR_A1B_POSE_CAPTURE` on Vulkan** (GX hang, `unique_xfb=0` ~10s).
- Marker compare pairs stage+since; loading-card MAE≈0.54. Outdoor walk needs longer post-entry script (updated `tools/a5q_tr1_enter.txt`).
- New host tests: `scr_a5q_xf_state_correctness_test`, `scr_a5q_tev_hud_state_test`, `scr_a5q_efb_copy_correctness_test`.
- Feature matrix / outdoor character+HUD RCA still open.

## 2026-11-29 — A5q: Vulkan rendering correctness (texture content hash)

**Goal:** Stop performance work; isolate longstanding Vulkan visual corruption (texture flicker, missing objects, bad transforms). Correctness before A5r.

**Base:** stacked on open PR #10 / A5p `6a03f73`; PR #9 A5o `7e257ca` open; `origin/main` `048efca` (PR #8 merged). Branch `a5q-vulkan-rendering-correctness` — do not push to A5o/A5p.

**Root cause (texture flicker):** Vulkan RAM tex cache keyed by EA/fmt/size without guest content hash (D3D hashes RAM+TLUT). Key also used map index instead of `isCI`. A5k key-only skip-decode worsened stale hits.

**Fix:** D3D-aligned key (`isCI`); `contentHash` on bind/entry; validated hits only; retire+sticky invalidate on hash miss; A5k uses `VkGx_TexCacheValid`. **Lifetime:** Present/drain retire deferred tex/EFB images only after `WaitAllFrameFences` (was after present fence alone). Harness `tools/a5q_vulkan_visual_regression.sh` (D3D collects CWD `shot_*.bmp`); test `scr_a5q_vulkan_render_state_test`; docs `A5Q_*`.

**Evidence:** Unopt Vulkan shots with content-hash counters (`hashMiss≈146–147`). D3D/VK same-ordinal MAE misleading (XFB-rate desync).

**Follow-up on PR #11:** scene-marker BMP sidecars (`stage`, `xfb_since_stage`); `MusicMod_CurrentStage` + disc-path stage hints; `scr_a5q_texture_identity_test` / `scr_a5q_texture_retirement_test`; fix `WaitAllFrameFences` deadlock (only wait submitted fences — naive all-slot wait zeroed `unique_xfb`). Outdoor character/HUD residual still open (save often enters `stg410` Planet Wisp under VK menu timing). **Sign-off incomplete.** A5o/A5p opts unchanged (default off).

## 2026-11-29 — A5p: Vulkan shader lookup + pipeline cache

**Goal:** After A5o sticky reuse (~83% hit, −24% drawMs), separately profile remaining warm key-hash/map costs and cold SPIR-V/module/pipeline creation; implement smallest safe opts without weakening keys or undoing A5o/PR #8/#9.

**Base:** stacked on open PR #9 head `7e257ca` (`a5o-vulkan-shader-geometry-opt`); `origin/main` @ `048efca` (PR #8 merged). A5n `737db38` is an ancestor. Branch `a5p-vulkan-shader-pipeline-cache` — do not push to A5o.

**Shipped:** exclusive A5p counters (key memcmp / hash-skip / last-N / cache load-save); `SCR_A5P_VULKAN_SHADER_LOOKUP_OPT` (default off) — last-key memcmp skips `HashKeyBytes` + 4-slot last-hash module/pipe fast path before `unordered_map`; `SCR_A5P_VULKAN_PIPELINE_CACHE_OPT` (default off) — persistent `VkPipelineCache` under `shadercache_vk/pipeline_cache.bin` with device UUID / Vulkan header validation + atomic save; `scr_a5p_vulkan_shader_pipeline_cache_test`; `tools/a5p_tr1_bench.sh`; docs `A5P_*`. A5o switches unchanged and independently controllable. No geom word-copy revisit; no async prewarm.

**Evidence (RTX 3080, ~1.5M-draw windows, A5l+A5m+A5n+A5o on):** lookup `shHashMs` 465→73 (−85%); fingerprint+cmp ≈302→74 ns/draw (−76%); `drawMs/draw` ≈3.48→2.69 µs (−23%); hashSkip≈83%. Warm disk cache: load 12.9 MiB `cacheOk=1`; early `pipeCreateMs` 13.9→1.9; ~1.5M-draw `pipeCreateMs` 571→259 (−55%). Title unique_xfb≈59; guest VI≈60. Unit A5c–A5p OK; Linux/MinGW OK; D3D11 smoke OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. Both A5p switches default off.

## 2026-11-29 — A5o: Vulkan shader/pipeline + geometry copy

**Goal:** After A5n cut XF to ~1% of draw-entry CPU, profile and reduce shader/pipeline prep and VB/IB copy cost inside `VkGx_Draw`, independently, without rewriting generation or undoing A5l–A5n / PR #8.

**Base:** `origin/main` @ `048efca` (PR #8 RecompLauncher Linux data merge); A5n `737db38` is an ancestor.

**Shipped:** exclusive A5o counters (key hash / module lookup / compile / pipe lookup / create / VB·IB copy); `SCR_A5O_VULKAN_SHADER_PIPE_OPT` (default off) — hash once + sticky in-CB modules/pipeline; `SCR_A5O_VULKAN_GEOMETRY_COPY_OPT` (default off) — word copy for ≥256 B; `scr_a5o_vulkan_shader_geometry_test`; `tools/a5o_tr1_bench.sh`; docs `A5O_*`. PR #8 + A5g–A5n unchanged.

**Evidence (RTX 3080, matched ≈1.22M draws, A5l+A5m+A5n on):** A5o sh/pipe=0 `drawMs≈4543` `shMs≈2424` `pipeMs≈519`; A5o sh/pipe=1 `drawMs≈3471` (−24%) `shMs≈1612` (−33%) sticky ≈83%. Geometry word-copy: no matched copy-time win vs libc. Title unique_xfb ≈59; guest VI≈60. PR #8 intact. Unit A5c–A5o OK; Linux/MinGW OK; D3D11 smoke OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. Both A5o switches default off.

## 2026-11-27 — A5n: Vulkan XF upload / state-hash optimisation

**Goal:** Measure exclusive XF hash/compare/prep/copy/upload/bind cost inside `VkGx_Draw`; cut the dominant CPU path without weakening A4n `0x680` full-slot bind or inventing unsafe hash-only reuse.

**Shipped:** XF writer/invalidation audit + generation bump on `MarkXfDirtyRange`; exclusive A5n counters; `SCR_A5N_VULKAN_XF_UPLOAD_OPT` (default off) — dirty-range fast-reject + full exact confirm vs CPU shadow (`s_xfLastCpu`); no hot-path hashing; `scr_a5n_vulkan_xf_upload_test`; `tools/a5n_tr1_bench.sh`; docs `A5N_*`. A4n full-slot bind + A5g–A5m unchanged.

**Evidence (RTX 3080, matched ≈1.27M draws, A5l+A5m on):** A5n=0 `xfMs≈7499` `hashMs≈7415`; A5n=1 `xfMs≈94` (−99%) `hashMs=0`; `drawMs` 11240→7772 (−31%). Title unique_xfb ≈59; guest VI≈60. Rejected unsafe dirty-range-only reuse and ring `memcmp` (contention). Unit A5c–A5n OK; Linux/MinGW OK; D3D11 smoke OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. `SCR_A5N_VULKAN_XF_UPLOAD_OPT` opt-in default off.

## 2026-11-27 — A5m: Vulkan geometry streaming + mid-frame flush reclaim

**Goal:** Classify mid-frame `flushFrame` reasons; cut avoidable XF/desc resets after geometry capacity waits; optionally enlarge VB/IB rings.

**Shipped:** geom byte/peak/pad counters; flushGeom/Xf/Desc classification; `SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT` (default off) — 32 MiB rings at init + geom-only soft reclaim (preserve XF/desc after fence wait); legacy full reset fallback; `scr_a5m_vulkan_geometry_stream_test`; `tools/a5m_tr1_bench.sh`; docs `A5M_*`. A4n/A5g–A5l unchanged.

**Evidence (RTX 3080, 90s TR1, A5l on):** end-window A5m=0 `flushGeom=625` `flushWaitMs≈621` `peakVb=16`; A5m=1 `flushGeom=0` `flushWaitMs=0` `peakVb≈23.4` `arena=32` — copies matched (~24 GiB VB). Soft reclaim unused (no overflow). Title unique_xfb ≈59; guest VI≈60. Unit A5c–A5m OK; Linux/MinGW OK; D3D11 smoke OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. `SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT` opt-in default off.

## 2026-11-26 — A5l: Vulkan draw prep/submit profile + sticky desc reuse

**Goal:** Profile exclusive `VkGx_Draw` stages after A5k; cut the largest safe CPU cost without re-enabling hung A4n desc-map / async present experiments.

**Shipped:** exclusive draw stage counters (`drawShader/Xf/Tex/Desc/Copy/Pipe/Record` + mid-flush waits); `SCR_A5L_VULKAN_DRAW_OPT` (default off) — sticky in-CB descriptor full/partial reuse + pipeline/viewport/scissor bind skip; invalidate on frame reset / EFB retire; `scr_a5l_vulkan_draw_optimisation_test`; `tools/a5l_tr1_bench.sh`; docs `A5L_*`. A4n `0x680` + A5g–A5k unchanged; `SCR_A4N_DESC_CACHE` remains off.

**Evidence (RTX 3080, ≈280k draws, A5k on):** A5l=0 `drawMs≈8079` `descUp=280667` `descMs≈215`; A5l=1 `drawMs≈5800` (−28%) `descUp≈32k` (−89%) sticky hit ≈89%; title unique_xfb ≈57; guest VI≈60; 90s drawopt no hang. Unit A5c–A5l OK; Linux/MinGW OK; D3D11 smoke OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. `SCR_A5L_VULKAN_DRAW_OPT` opt-in default off.

## 2026-11-26 — A5k: indexed XF flush barrier audit + Vulkan tex-decode skip

**Goal:** Explain/optimise non-empty `Render_Flush` inside `GX_ApplyIndexedXf` (~98% of inclusive xfIdx) without skipping required geometry drains.

**Shipped:** audit (`batch.xfmem` live pointer ⇒ mandatory drain before XF mutate); A5k Flush exclusive counters; `SCR_A5K_INDEXED_XF_FLUSH_OPT` (default off) — Vulkan skip `GXTex_Decode` when `VkGx_TexCacheHas` (UploadTex already discarded re-decoded pixels); UploadTex cache-before-rgba; legacy opt=0 path retained; `scr_a5k_indexed_xf_flush_order_test`; `tools/a5k_tr1_bench.sh`; docs `A5K_*`. No XF snapshot / deferred drain. A5g–A5j + A4n unchanged.

**Evidence (RTX 3080, ~80M fifo matched):** opt=0 `flushMs≈1999` `xfIdx≈2039` `texDecMs≈3361` `texSkip=0`; opt=1 `flushMs≈1276` (−36%) `xfIdx≈1348` (−34%) `texDecMs≈3` `texSkip≈219k` — **0 flushes eliminated** (barrier retained). Title unique_xfb ≈58.5; guest VI≈60. Unit A5c–A5k OK; Linux clang + MinGW OK; D3D11 smoke init OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. `SCR_A5K_INDEXED_XF_FLUSH_OPT` opt-in default off.

## 2026-11-26 — A5j: indexed XF dispatch + note overhead

**Goal:** Explain inclusive `xfIdx` ≫ Apply self-time; cut dispatch/profiling overhead without changing A5g–A5i semantics or A4n uploads.

**Shipped:** atomic hot idx Notes; `SCR_A5J_INDEXED_XF_DISPATCH` (default off) — consecutive FIFO/DL idx consume + batched opcode tallies + exclusive dispatch/note counters; `scr_a5j_indexed_xf_dispatch_test`; `tools/a5j_tr1_bench.sh`; docs `A5J_*`. Konst/`0x45–66` untouched.

**Evidence (RTX 3080):** exclusive breakdown shows **`flushMs` ≈ 98% of inclusive `xfIdx`** when pending draws force Flush (`flushMs≈2033` / `xfIdx≈2077` at `fifoIn≈80M`); Apply excl. Flush ≈64ms; noteMs≈2ms. Matched ~120M DISPATCH vs A5i: `xfIdx` 3361→3315 (−1.4%). Title unique_xfb ≈58–59; guest VI≈60. Unit A5c–A5j OK; Linux/MinGW OK; D3D11 smoke OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default; `SCR_A5J_INDEXED_XF_DISPATCH` opt-in default off.

## 2026-11-26 — A5i: indexed XF guest apply + upload profile

**Goal:** Separate guest indexed-read vs renderer XF-upload cost; optimise only the measured bottleneck without weakening A4n or changing A5g/A5h defaults.

**Shipped:** A5i apply/guest/onXf counters; `SCR_A5I_INDEXED_XF_APPLY` (default off) — aligned BE bswap + identical-payload dirty skip; A4n `0x680`/dedup unchanged; `scr_a5i_indexed_xf_data_path_test`; `tools/a5i_tr1_bench.sh`; docs `A5I_*`. Konst/`0x45–66` untouched. No `0x30`/`0x38` SDK adapters.

**Evidence (RTX 3080, 90s TR1, A5g+A5h playback, A5f off):** baseline `fifoIn≈122M` `idxApply≈1.17M` identical≈18.6% `applyMs≈155` `guestMs≈45` `onXfMs≈32` `xfIdx≈3546` `xfMemcpyMs≈9.2` `xfBytes≈238MiB`; APPLY matched `fifoIn≈120M` `onXfMs≈24` (−24%) `applyMs≈138` (−11%) `xfIdx≈3331` (−6%). Title unique_xfb ≈59–60; guest VI≈60. Mid unique_xfb unmatched (stage progress). Unit A5c–A5i OK; Linux/MinGW OK; D3D11 smoke OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default; `SCR_A5I_INDEXED_XF_APPLY` opt-in default off.

## 2026-11-26 — A5h: indexed XF coverage + DL playback opt

**Goal:** Measure remaining indexed XF by opcode/origin; audit `0x30`/`0x38`; add adapters only if justified; optimise DL/FIFO idx playback without DL caching.

**Shipped:** per-opcode/origin counters (`fifoIdxOp*` / `fifoIdxTop`/`Dl`); empty `Render_Flush` skip + consecutive idx decode under `SCR_A5H_INDEXED_XF_PLAYBACK` (default off); `SCR_A5H_DIRECT_INDEXED_XF_EXT` reserved with **no new adapters** (`0x30`/`0x38` unused in SNCP8P SDK); `scr_a5h_indexed_xf_playback_test`; `tools/a5h_tr1_bench.sh`; docs `A5H_*`. A5g switch/behaviour unchanged. Konst `0xE0–E7` and specials `0x45`/`47`/`48`/`52`/`65`/`66` unchanged.

**Evidence (RTX 3080, 90s TR1, A5g on, A5f off):** at matched `fifoIn≈24.9M`, `xfIdx≈179ms` vs `≈178ms` (playback); flush skip ≈97% (`flushSkip≈35k` / `flushCall≈1.1k`). End playback `fifoIn≈365M` `fifoIdxDl≈2.23M` (`op20/28/30` ≈741k each, `op38=0`) `flushSkip≈3.38M` (~98%); title unique_xfb mean≈58–60; guest VI≈60. A5g arm stayed early (`fifoIn≈25M`) — mid unique_xfb not a matched-FPS claim. Unit A5c–A5h OK; Linux clang + MinGW OK; D3D11 smoke init OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default; A5h switches opt-in default off.

## 2026-11-26 — A5g: native indexed XF (Pos/Nrm Indx)

**Goal:** Migrate hot indexed-XF SDK entry points off FIFO encode/decode while sharing `GX_ApplyIndexedXf` with the FIFO path.

**Shipped:** verified SNCP8P `GXLoadPosMtxIndx@8036EE60` / `GXLoadNrmMtxIndx3x3@8036EEF0`; `SCR_A5G_DIRECT_INDEXED_XF` (default off); typed `XfIdx` ring; DL record → `PPC_ORIGINAL`; `scr_a5g_indexed_xf_test`; `tools/a5g_tr1_bench.sh`; docs `A5G_*`. Konst `0xE0–E7` unchanged. Tex/Light idx opcodes remain FIFO.

**Evidence (RTX 3080, 90s TR1, A5e on, A5f off):** baseline `xfIdx≈31.1s` @ `fifoIn≈203M`; indexed `idxXf≈1.24M` (`idxPos≈1.15M` `idxNrm≈84k`) `fallback=0`, `xfIdx≈8.2s` @ `fifoIn≈371M` (~5.3s @ matched ~200M fifo — large decode cut); mid unique_xfb samples higher as more stage progress fits the window. Unit + Linux/MinGW OK. Validation not claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default; switch opt-in.

## 2026-11-26 — A5f: deferred BP derived-state propagation

**Goal:** Cut remaining DL BP CPU cost by skipping empty `Render_Flush`/`Render_OnBP` and coalescing `PSKey`/`VSKey` rebuilds, without reordering canonical BP writes or caching display lists.

**Shipped:** `gx_defer` dirty families; `SCR_A5F_DEFERRED_BP` (default off); `Render_HasPendingDraw`; KSEL dirty→draw flush; `scr_a5f_bp_deferred_state_test`; `tools/a5f_tr1_bench.sh`; docs `A5F_*`. Special/trigger regs (`0x45`/`47`/`48`/`52`/`65`/`66`/`E0–E7`) remain immediate. DL record still `PPC_ORIGINAL`.

**Evidence (RTX 3080, 90s TR1 explore, A5e adapters on):** baseline `bpCatMs≈31721` / `bpLoads≈8.21M` (~3.86 µs/bp), title unique_xfb mean≈59.3, mid≈8.6; deferred `flushSkip≈5.36M` `onBpSkip≈1.70M` `psReuse≈718k`/`psBuild≈228k` `vsReuse≈809k`/`vsBuild≈138k`, `bpCatMs≈30367` / `bpLoads≈8.67M` (~3.50 µs/bp, ~9% less per BP; more FIFO processed in-window), title≈59.3 mid≈9.5. Unit + Linux/MinGW OK. Validation not claimed (perf runs). AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default; `SCR_A5F_DEFERRED_BP` opt-in.

## 2026-11-26 — A5e: native GXLoadTexObj / TX unit state

**Goal:** Migrate immediate `GXLoadTexObj` / `PreLoaded` / `GXLoadTlut` TX BP (`0x80–0x94` family) into typed native adapters without a second texture state machine.

**Shipped:** verified SNCP8P TexObj `0x20` layout + BP id tables `@808F29E0`; `SCR_A5E_DIRECT_TEXOBJ`; adapters `GXLoadTexObj@8036C730`, `PreLoaded@8036C5C0`, `GXLoadTlut@8036C7C0`; guest `__gx` `+0x518/+0x51C/+0x564/+0x584` updates; `scr_a5e_texobj_state_test`; `tools/a5e_tr1_bench.sh`; docs `A5E_*`. DL TX remains FIFO+`bpNop`. Indexed XF / DL cache deferred.

**Evidence (RTX 3080):** TEXOBJ `texObj≈216k` `texObjBp≈1.29M` `avoided≈6.2MiB` `fallback=0`; combined `texObj≈228k` `directBp≈1.84M` `avoided≈20MiB`; title unique_xfb ~55–60; `tlut=0` in sample. Unit + Linux/MinGW OK. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default.

## 2026-11-26 — A5d: hot BP path (IND/SU/TX_INVAL) + KSEL swap

**Goal:** Map remaining hot BP regs to SNCP8P writers; migrate IND_IMASK flush, SU scale, TX_INVAL, and KSEL swap; classify `0x66` as trigger.

**Shipped:** register coverage docs; `SCR_A5D_DIRECT_HOT` / `SCR_A5D_DIRECT_KSEL`; adapters `GXFlushTextureState`/`GXSetIndirectMask`/`GXInvalidateTexAll`/`GXSetTexCoordScale|CylWrap|Bias`/`GXSetTevSwapMode`; `Render_InvalidateTextureCache`; flush-skip when `0x0F` valid; `scr_a5d_bp_hot_test`; `tools/a5d_tr1_bench.sh`. TX `0x80–0x94` stay legacy+`bpNop` (mostly DL/LoadTexObj). Indexed XF / DL cache still deferred.

**Evidence (RTX 3080):** HOT `flushSkip≈9k` `inval≈4.6k` `avoided≈90KiB` `fallback=0`; combined `directBp≈29k` `flushSkip≈12k` `avoided≈287KiB`; title unique_xfb ~52–59; load flakes limit outdoor mid claims. Unit + Linux/MinGW OK. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default.

## 2026-11-25 — A5c: BP shadow + direct TEV/blend/Z adapters

**Goal:** Cut measured BP decode cost via a coherent `__gx`/host BP shadow and opt-in direct SDK adapters; audit indexed XF and DL caching without unsafe rewrites.

**Shipped:** `gx_shadow` validity/classification + shared `GX_ApplyBpWord`; `SCR_A5C_DIRECT_BP` overrides for SNCP8P `GXSetTevColor/AlphaIn/Op`, `GXSetBlendMode`, `GXSetColor/AlphaUpdate`, `GXSetZMode`; `SCR_A5C_BP_PROFILE`; `tools/a5c_tr1_bench.sh`; `scr_a5c_bp_shadow_test`; docs `A5C_NATIVE_BP_SHADOW_AND_SDK_ADAPTERS.md`, `A5C_BP_SHADOW_DESIGN.md`, `A5C_DISPLAY_LIST_CACHE_AUDIT.md`. Indexed XF direct **deferred**. DL cache **unimplemented** (feasibility only).

**Evidence (RTX 3080):** Hot BP regs `0x0F`/`0x66`/`0x8C`/`0x30`/`0x31`/…; combined run `directBp≈26k` (`tev≈12k` `blend≈7k` `z≈5k`) + `directXf≈2.4k`, `avoided≈253KiB`, `fallback=0`; title ~58–60 unique_xfb; load-watchdog flakes on some DIRECT_BP-only windows (no outdoor mid claim). Unit + Linux/MinGW OK. FIFO retained. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default.

## 2026-11-25 — A5b: GX decode profile + TexMtxImm + BP nop

**Goal:** Break down RunCommands cost; expand safe direct XF; cheapen remaining FIFO decode.

**Shipped:** `SCR_A5B_PROF` category self-times; top vs nested decode accounting; NOP coalesce; identical BP skip (`bpNop`); `GXLoadTexMtxImm@8036EF50` on `SCR_A5A_DIRECT`; `tools/a5b_tr1_bench.sh`; `scr_a5b_texmtx_addr_test`; docs `A5B_GX_DECODE_PROFILE.md`, `A5B_NATIVE_GX_SDK_ADAPTERS_AND_DECODE.md`.

**Evidence (RTX 3080):** BP ≈76% of handler self-time; ~0.5M bpNop/run; topDecode ~42s vs nest ~8s; DIRECT tex path `fallback=0`. Late load watchdog flakes on long TR1 (not claimed as FPS win). Linux + MinGW OK. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default.

## 2026-11-25 — A5a: native GX front-end audit + direct XF prototype

**Goal:** Document the real GX→GPU path; measure front-end cost; prototype typed SDK→host commands that bypass unnecessary FIFO XF encoding without breaking ordering.

**Shipped:** audit `A5A_NATIVE_GRAPHICS_ARCHITECTURE_AUDIT.md`; `gfx_native.h` + `gfx_direct.cpp`; `SCR_A5A_DIRECT` / `SCR_A5A_PROF`; `PPC_OVERRIDE` SNCP8P `GXLoadPosMtxImm@8036EE10` / `GXLoadNrmMtxImm@8036EE90` (not RENE8P `sdk_names` 8056****); `tools/a5a_tr1_bench.sh`; docs `A5A_NATIVE_GRAPHICS_FRONTEND.md`. Legacy FIFO remains default.

**Evidence (RTX 3080 TR1 ~60s):** DIRECT `directXf≈15k` `fallback=0` `avoided≈787KiB`; mid unique_xfb mean ~12.4 vs legacy ~10.8 (no regression in sample); decode still DL/BP dominated. Unit tests OK. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. D3D11 default.

## 2026-11-25 — A4n: XF payload cut, descriptor/present RCA

**Goal:** Measure XF/descriptor/present CPU costs after A4m; cut redundant XF work; root-cause present-chain hang; reuse descriptors only where safe.

**Shipped:** default XF SSBO payload `0x680` floats (D3D parity) with full 16 KiB slot bind + zero-pad; dynamic UBO descriptor layout; opt-in desc cache (`SCR_A4N_DESC_CACHE=1`, default off — hang); safe present-chain record-overlap (`SCR_A4M_PRESENT_CHAIN`) vs async (`SCR_A4N_PRESENT_ASYNC`); `SCR_A4N_PROF` / chain diag; `tools/a4n_tr1_bench.sh`; docs `A4N_VULKAN_DRAW_STATE_AND_SUBMISSION_OPTIMISATION.md`.

**Evidence (RTX 3080):** XF bytes/explore ~45 GiB → ~6 GiB; xfMemcpy ~245 ms/run; sustained unique_xfb ~6.5 (A4m-class, last-40 ~6.5); tight XF descriptor range and desc-cache-on hung load/outdoor (watchdog, no Validation Error) — both left disabled/fixed; present chain default **off**. Linux + MinGW OK. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. I1 **out of scope**. D3D11 default.

## 2026-11-25 — A4m: Vulkan frame submission & throughput

**Goal:** Measure remaining TR1 bottlenecks after A4l; cut the largest safe CPU costs without weakening A4d–A4l lifetime/sync.

**Shipped:** draw→present sem chain (opt-in `SCR_A4M_PRESENT_CHAIN`); XF ring content dedup (default on); `SCR_A4M_PROF` / `SCR_A4M_GPU_TS`; `tools/a4m_tr1_bench.sh`; docs `A4M_VULKAN_FRAME_SUBMISSION_AND_THROUGHPUT.md`.

**Evidence (RTX 3080):** profiled drawFlush + presentWait + ~tens of GiB XF uploads/explore; title can ~60 unique_xfb; outdoor sustained still ~5–6.5 (A4l-class). Present chain default **off** (outdoor/load hang under investigation). late_half ~0.19%. Linux + MinGW OK. D3D11 ~60 still ahead. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. I1 **out of scope**. D3D11 default.

## 2026-11-25 — A4l: Vulkan EFB-copy sync & throughput

**Goal:** Remove per-copy CPU fence waits on EFB→texture while preserving GX order, A4h TDR safety, A4j sky, and validation cleanliness.

**Shipped:** GPU-ordered inline EFB copies (default); `SoftSubmitContinue` budget; deferred dest destroy (`s_efbCopyRetire`); `SCR_A4L_EFB_SYNC` / `SCR_A4L_EFB_PROF`; `tools/a4l_tr1_bench.sh`; docs `A4L_VULKAN_EFB_COPY_SYNCHRONISATION_AND_PERFORMANCE.md`.

**Evidence (RTX 3080):** sustained outdoor unique_xfb **~5.0 → ~5.8**; EFB fence-wait **~37s → ~0s** / 300s explore; `inline/sync=N/0`; late_half ~0.19%; no DEVICE_LOST/watchdog; Linux + MinGW OK. D3D11 ~60 still ahead. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. I1 **out of scope**. D3D11 default.

## 2026-11-25 — A4k: Tropical Resort visual sign-off (expanded coverage)

**Goal:** Broader TR1 D3D11/Vulkan scene captures; audit fog/lighting actually used outdoors (no rewrite); isolate post/UI timing; preserve A4j CW cull; profile VK bottleneck; document honestly.

**Shipped:** `tools/a4k_tr1_capture.sh` + `a4k_tr1_explore.txt`; `SCR_A4K_FOG_STATS` histogram in `BuildPSKey`; `scr_fog_light_parity_test`; `SCR_SHOTS_FULL=1` native D3D BMP size (was intentional 2× downscale — capture alignment); docs `A4K_TROPICAL_RESORT_VISUAL_SIGNOFF.md`. Captures: `out/a4k_{vk,d3d}_tr1/`, `out/a4k_compare/`.

**Evidence (RTX 3080):** outdoor late_half VK ~0.6% / sky ~1.2% (A4j cull intact); fogTypes `00`/`02`/`0a`; parity test PASS; unique_xfb VK ~4.9–5.2 vs D3D ~60 (sync EFB-copy); same-res outdoor MAE still phase-limited (~47 best ordinal); Linux + MinGW OK. Pixel-locked fog/lighting **not** claimed. AMD/RADV **deferred**. Win Vulkan **UNVERIFIED**. I1 **out of scope**. D3D11 default.

## 2026-11-25 — I1: Windows input reliability & latency

**Goal:** Stop short Windows taps from vanishing between host polls and guest WPAD/PAD reads; reduce unnecessary host→guest delay without changing sim/audio/Wii semantics.

**Shipped:** `input_edges` sticky rising-edge latch (pad + OS key events); per-guest-frame publish shared by WPAD/PAD; focus-loss clear; `InputEdges_SamplePads` in `FrameLoopWait`/pace waits; `--input-i1` / `SCR_INPUT_I1`; `scr_input_edges_test`; docs `I1_WINDOWS_INPUT_RELIABILITY_AND_LATENCY.md`.

**Evidence:** Synthetic short-press tests OK; Linux + MinGW builds OK; Wine `--list-gamepads` smoke OK. **Native Windows physical keyboard/pad gameplay UNVERIFIED** on this host. D3D11 remains default.

## 2026-11-25 — A4j: Tropical Resort sky coverage (cull/winding)

**Goal:** Why Vulkan left TR1 sky at EFB clear while D3D covered it; fix through GX path; D3D11 default.

**Shipped:** Vulkan `VK_FRONT_FACE_CLOCKWISE` + normal Back/Front cull (match D3D; revert A4g CCW “compensation”); GX blend/write-mask parity; `GfxCullFromGx` / `GfxCullHwMode`; `scr_cull_winding_test`; `tools/a4j_tr1_capture.sh`; docs `A4J_TROPICAL_RESORT_SKY_COVERAGE.md`.

**Evidence (RTX 3080):** stg110; late_half VK **~0.5%** (A4i ~21.3%) vs D3D ~0.2%; sky top-third ~0.9% (was ~58%); magenta clear ~2% (was ~52%); planet/stars restored; title val clean; MinGW OK. Fog/lighting full parity **not** claimed. AMD/RADV **deferred**. Win Vulkan GPU **UNVERIFIED**.

## 2026-11-25 — A4i: Sky/background RCA & EFB ordering (partial)

**Goal:** Close TR1 sky voids / EFB ordering vs D3D11; preserve A4g XF ring + A4h copy Y; D3D11 default.

**Shipped:** GLSL fog-range uses `gl_FragCoord.x` (D3D `SV_Position` parity); Vulkan EFB-copy **RAM fingerprint** invalidation (D3D `ramHash`); `tools/a4i_tr1_capture.sh` + sky/geom blackish split; docs `A4I_SKY_BACKGROUND_AND_EFB_ORDERING.md`. Magenta-clear probe: voids are **uncovered clear**, not fogged black.

**Evidence (RTX 3080):** stg110; late_half VK ~21% (A4h ~19%) vs D3D ~0.3% — **sky not fixed**; title val clean; MinGW OK. AMD/RADV **deferred**. Win Vulkan GPU **UNVERIFIED**.

## 2026-11-25 — A4h: Tropical Resort outdoor Vulkan visual parity (partial)

**Goal:** Fix TR1 outdoor orientation/sky/EFB-copy/mesh gaps vs D3D11; preserve A4g XF ring; D3D11 default.

**Shipped:** Vulkan EFB-copy NDC Y rect (world upright with HUD); region color/depth snaps; XF drain arena recycle + stats; `tools/a4h_tr1_capture.sh`; docs `A4H_TROPICAL_RESORT_OUTDOOR_PARITY.md`. Inline full-EFB copy queues → DEVICE_LOST (documented; sync path retained).

**Evidence (RTX 3080):** stg110; late_half blackish VK ~19% vs D3D ~0.3% (sky void); qualitative outdoor orientation fixed; title val 0 errors; MinGW OK. Sky voids / full parity **not** claimed. AMD/RADV **deferred**. Win Vulkan GPU **UNVERIFIED**.

## 2026-11-25 — A4g: Tropical Resort Act 1 Vulkan rendering parity (partial)

**Goal:** Reliably enter TR1 (`stg110`) on native Vulkan; same-scene D3D11/VK captures; fix lighting/fog/overlay gaps **actually used** by TR1; D3D11 remains default.

**Shipped:** Repeatable `tools/a4g_tr1_capture.sh` (stg110 proven D3D+VK without validation); **versioned XF SSBO ring** (fixes mid-CB XF overwrite → TR1 vertex explosion; in-stage blackish ~70%→~20%); GX depth-compare in PipeKey; cull/winding for NDC Y flip; docs `A4G_TROPICAL_RESORT_VULKAN_PARITY.md`.

**Evidence (RTX 3080):** stg110 + HUD on Vulkan; spv fail=0; title val 0 errors; D3D11 ~60 unique_xfb; VK TR1 ~5–6 (EFB-copy fences). **Full TR1 visual parity not claimed** (orientation/sky/EFB-window residuals). AMD/RADV **deferred**. Win Vulkan GPU **UNVERIFIED**. Vulkan **not** default.

## 2026-11-25 — A4f: EFB-to-texture copies & texture/mip completeness (Vulkan)

**Goal:** Vulkan EFB→texture with GX `pscopy` semantics; multi-mip uploads/sampling; cache invalidation; keep A4d sync + A4e TEV; D3D11 default.

**Shipped:** `VkGx_CopyEfbToTexture` / lookup / invalidate + util GLSL; multi-mip `GfxTexBind` + sampler LOD; GLSL lighting type fix (`int`/`ivec3`); `scr_efb_copy_tex_test`; docs `A4F_EFB_COPIES_AND_TEXTURE_COMPLETENESS.md`.

**Evidence (RTX 3080, validation ON):** title efbCopy≈8985 unsup=0; SPIR-V fail=0; MAE safety≈3.1 vs D3D11; deep play efbCopy≥27k mipUp=40; D3D11 still ~60 unique_xfb. AMD/RADV **deferred**. Win Vulkan GPU **UNVERIFIED**. Vulkan **not** default.

## 2026-11-24 — A4e: GX TEV shader generation & multi-texture (Vulkan)

**Goal:** Faithful GX TEV → Vulkan GLSL/SPIR-V from real `VSKey`/`PSKey`; multi-tex; keep A4d sync/validation; D3D11 default.

**Shipped:** `shadergen_glsl.*`; `vk_spv_compile` (glslangValidator + `shadercache_vk/`); `GfxDrawBatch` multi-tex + keys + `PSConstants`; VkGx 8-sampler descriptors + hashed shader/pipeline caches; Vulkan NDC Y fix; `VkGx_SaveEfbBmp` for `--shots`; docs `A4E_GX_TEV_AND_MULTITEXTURE_PARITY.md`.

**Evidence (RTX 3080):** validation **0** errors; cold SPIR-V **12/0**; title screenshots vs D3D11 MAE≈3.1 after Y-fix; frames≈600 / draws≈42k class. EFB-copy completed in **A4f**. AMD/RADV **deferred**. Win Vulkan GPU **UNVERIFIED**. Vulkan **not** default.

## 2026-11-24 — A4d: NVIDIA Vulkan validation & sync hardening

**Goal:** Validation-clean real-GX Vulkan on RTX 3080; safe sync/lifetimes; D3D11 default preserved. AMD/RADV deferred.

**Shipped:** `TRANSFER_DST` swapchain usage; present mutex + dedicated present CB; per-draw descriptors + aligned dyn UBO; staging ring; **per-swapchain-image** `renderFinished` semaphores; `Vk_WaitLastSubmit` (drop per-XFB `DeviceWaitIdle`); `tools/run_nvidia_vk_validation.sh` + `SCR_VK_VALIDATION`; docs `A4D_VULKAN_STABILITY_AND_RADV.md`.

**Evidence (RTX 3080):** Khronos validation **ON** — 0 errors across val2 + 3 restarts; sustained (validation off) **6001** XFB / **4.12M** draws, no present failures. D3D11 still ~60 unique_xfb. MinGW OK. AMD/RADV **unverified/deferred**. Win Vulkan GPU **UNVERIFIED**. Vulkan **not** default.

## 2026-11-24 — A4c Stage B: native Vulkan GX draw pipeline (partial)

**Goal:** Real GX geometry through Vulkan (not smoke/clear); keep D3D11 default/independent.

**Shipped:** `gfx_draw.h` batch; `vk/vk_gx.*` EFB + ring VB/IB + 4 embedded SPIR-V modules + pipeline cache + `vkCmdDrawIndexed`; Flush/XFB/Clear hooks; `--renderer=vulkan` gameplay path (partial); `scr_topo_invalid_test`; docs `A4C_VULKAN_GX_DRAW_PIPELINE.md`.

**Evidence:** RTX 3080 title — hundreds of thousands of GX draws (e.g. frames≈6900 draws≈524k verts≈4.3M) with present; RADV RAPHAEL_MENDOCINO init + pipelines + draws (XFB present intermittently `DEVICE_LOST` — open). EFB→tex / full TEV **not** implemented. Title/menu/TR1 **not** visual-parity. D3D11 default intact. MinGW link OK. Win GPU **UNVERIFIED**.

## 2026-11-24 — A4b Stage A: native Vulkan device/swapchain bootstrap

**Goal:** Start replacing D3D11/DXVK with a shared native Vulkan backend (Linux + Windows).

**Stage A shipped:** `gfx_backend` (`--renderer`); `runtime/gx/vk/vk_device.*` (instance/device/surface/swapchain/clear-present); `--list-vulkan-devices`; `--vk-smoke`; prefer 3 swapchain images. Dynamic loader (no SDK at runtime). Smoke verified on **RADV 610M** and **RTX 3080** (native Vulkan, not DXVK). Full GX→Vulkan gameplay **not** ready — `--renderer=vulkan` FATAL with docs pointer; D3D11 remains default.

**Docs:** `docs/A4B_NATIVE_VULKAN_RENDERER.md`. A3w/A3x/A4a preserved; A3v still off.

## 2026-11-23 — A4a: iGPU performance investigation (RADV 610M)

**Goal:** Explain ~37 FPS on integrated GPU; profile normal path; ship measurable opts without A3v.

**Findings:** Default `internal_scale=3` (1920×1584) on **RADV RAPHAEL_MENDOCINO / Radeon 610M** is **GPU-bound** (Present() ~10.5 ms drain; Flush CPU only ~2.5 ms). RTX 3080 holds **~60** unique_xfb at the same scale. Title/menus ~60 on iGPU.

**Shipped:** `SCR_FRAME_PROFILE` + present_split; swap **BufferCount=3 / MaxFrameLatency=3** (fixes BufferCount=2 Present stalls on this iGPU); skip letterbox-free backbuffer Clear; `tools/run_amd_clean.sh`. Docs: `docs/A4A_PERFORMANCE_INVESTIGATION.md`.

**60 FPS @ scale 3 on 610M:** **not achievable** (fill/draw hardware limit). Prefer scale 1–2 on weak iGPUs. A3v still off; A3w/A3x intact. Win GPU **UNVERIFIED**.

## 2026-11-23 — A3z: automatic shader-cache preload by default

**Goal:** Normal launches load the A3w portable DXBC cache with no CLI flags; keep `--precompile-shaders` for cache generation only.

**Shipped:** Tracked `data/shadercache/` (640 `.cso` + keys + manifest); CMake POST_BUILD sync to `out[/out-windows]/shadercache`; package scripts (`package_linux.sh`, `package.ps1`, `package_windows_cross.sh`, `package_windows_installer.sh`) copy the full tree; clearer startup logs + timing; `--no-shader-preload` / `SCR_SHADER_PRELOAD=0`. Runtime miss fallback unchanged.

**Evidence (RTX 3080 / `tools/run_nvidia_clean.sh` / Wayland):** Full preload **330 VS + 6793 PS in ~287–295 ms**, title `cmp=0/0` mem-miss 0; disabled/empty/missing boot with runtime fallback (`cmp` rises on title/TR1); corrupt manifest still preloads blobs via source-hash; TR1 `stg110` reached with full and empty cache. MinGW build + `out-windows/shadercache` 640 `.cso` OK. Win GPU **UNVERIFIED**.

**Docs:** README + `docs/A3W_OFFLINE_SHADER_PRECOMPILATION.md` updated.

## 2026-11-23 — A3y: loose SFD cutscene replacements

**Goal:** Let users drop replacement `.sfd` cutscenes without modifying extracted game data or rebuilding CPKs (GitHub #2 / Re-Rainbow SFDs).

**Findings:** Movies are loose FST files under `files/movie/` (singular), **not** inside `sonic2010_0.cpk`. Game uses CRI Sofdec (`mwPlyCreateSofdec` / `CMoviePlayer`). Issue #2 used `Data/files/movies` (wrong name / not on FST). Overwriting `files/movie/` with larger files without FST size patch truncates reads.

**Shipped:** `MovieMod_*` host overrides via existing `Disc_RegisterHostOverride` + in-memory FST size/offset patch; drop folder `<userdata>/movie/`; `--movie-mods`; `[Movie]` config; `scr_movie_mod_test`; `docs/A3Y_MOVIE_REPLACEMENTS.md`.

**Re-Rainbow sample probe:** Same filenames; 640×480 MPEG-1 + ADX; some files smaller/larger than originals; `ev350` uses 44.1 kHz dual ADX vs stock 32 kHz — format compatible at container level; in-game Sofdec accept still validated per-file via override path.

**A3v:** still benched/off. **A3w/A3x:** preserved.

## 2026-11-23 — A3x: graphics regression (stretched geometry / HUD)

**Goal:** Fix live XFB rendering corruption (TR1 env/player/HUD); keep A3w cache and A3v benched/off.

**Root cause:** A3s Flush bind-cache invalidated topology with `s_boundTopo = Topo::Tri`. After `DrawQuad` left `TRIANGLESTRIP` bound, the next triangle-list Flush skipped `IASetPrimitiveTopology` → exploded geometry. Last good `8991926` (A3r); first bad `055a6dc` (A3s). Shader cache not involved.

**Fix:** `Topo::Invalid` sentinel + `static_assert`; full XF upload (no DXVK partial box); invalidate after Present/OM/util. Docs: `docs/A3X_GRAPHICS_REGRESSION_INVESTIGATION.md`.

**Evidence (RTX 3080):** TR1 correct with full and empty portable cache. Win GPU **UNVERIFIED**.

**A3v:** still **BENCHED** / default off.

## 2026-11-23 — A3w: offline shader precompilation (portable DXBC)

**Goal:** Bench A3v; extend BlackKnight shadercache (not a parallel system) with versioned manifest, collection, offline compile, runtime stats, honest portable-vs-device claims.

**Shipped:** `shader_cache.{h,cpp}`; `manifest.json` schema; `SCR_SHADER_COLLECT`/`_AREA`; `--shader-cache-report`; collect merge + `a3w_collect_area.sh`; preload/create/compile/state hit stats; `scr_shader_cache_test`; `docs/A3W_OFFLINE_SHADER_PRECOMPILATION.md`.

**Achieved offline:** (1) GX key→HLSL inputs via keys (2) HLSL→DXBC `--precompile-shaders`. **Startup:** D3D11 `Create*Shader` preload for known keys. **Not shipped:** universal Vulkan/DXVK PSOs (device/driver). **Fallback:** missing cache still boots.

**Evidence (RTX 3080):** Full cache preload 330 VS + 6793 PS → `cmp=0/0` mem-miss 0; empty cache title path `cmp=5/8` with misses. Offline incremental precompile ~0.05 s (0 new). See `docs/A3W_OFFLINE_SHADER_PRECOMPILATION.md`.

**A3v:** remains **BENCHED** / default off (`735531f` retained). Independent of A3w.

## 2026-11-23 — A3v BENCHED; A3w offline shader precompilation started

**A3v status:** **BENCHED** (do not expand player compositing / 60+60 work this milestone). Commit `735531f` retained; `SCR_A3U_PLAYER_COMPOSITE` remains default **off**. Achieved: mid CPU ~1.6–1.8 ms, soft unique_mid ~4–10/s @60 Hz sim; interleaved occlusion sample-held; 60+60 not achieved. See `docs/A3V_PRODUCTION_PLAYER_COMPOSITE.md`.

**A3w goal:** Move GX HLSL generation/compilation and related D3D11 state prep out of active gameplay using the existing BlackKnight-derived shadercache (`vs_keys`/`ps_keys` + DXBC `.cso`, `--precompile-shaders`). Independent of A3v.

## 2026-11-23 — A3v: production player composite / occlusion / cadence (PARTIAL)

**Goal:** Reusable player plan, classify post-player occlusion, fix soft-budget 6–8/s without IGNORE_BUDGET; keep sim ~60.

**Shipped:** Truncation plan `[fifoOff,playerCmdEnd)`; pre-decode skip for non-player mid draws; SyncGPU-excluded work EMA + tighter A3u reserve; occlusion/budget/plan traces; `docs/A3V_PRODUCTION_PLAYER_COMPOSITE.md`.

**Evidence (RTX 3080):** Mid CPU **~1.6–1.8 ms** (was ~4.5); soft unique_mid **~4–10/s** (peak ~9.7) at sim≈60; ignore-budget ~29+16. Interleaved ~23k draws = occlusion candidates (sample-held on mid). Trailing ~127 truncated.

**Gate:** Plan reuse **PASS**; scheduler diagnosis **PASS**; mid cheaper **PASS**; 60+60 **FAIL**; mid≠full occlusion **FAIL** (documented). Win GPU **UNVERIFIED**.

## 2026-11-23 — A3u: player-only mid compositing (PARTIAL)

**Goal:** Replace full-scene scratch mid with retained pre-player EFB colour+depth + Sonic-only replay; beat A3t’s ~14–20 ms full-scratch GPU; no old-pose ghost.

**Shipped:** `a3u_player_composite.*`; ViewPos XF matrix-index ownership (+ clear on overwrite); pre-player EFB colour/depth ring; mid restore + player-segment filter; empty-pass fail-closed; `SCR_A3U_PLAYER_COMPOSITE` / `_AUDIT` (default off); `docs/A3U_PLAYER_ONLY_MID_COMPOSITING.md`; `scr_a3u_classify_test`.

**Evidence (RTX 3080 / DXVK):** Player ≈1500 draws/XFB; **after ≈23k** (`contig=0`). Accepted mid: dix≈40–72, gx≈110–181, **GPU ≈1.3–1.9 ms**, CPU ≈4.5–5.5 ms. Soft budget: sim≈60, unique_mid≈6–8/s. Ignore-budget: ~36+16–20. Post-player layer omitted from mid.

**Gate:** Bg without Sonic + depth **PASS**; player-only cheaper than A3t **PASS**; normal path unchanged when off **PASS**; full mid-frame equivalence / 60+60 / full-scene 2× **FAIL** (post-player sample-held). Win GPU **UNVERIFIED**.

## 2026-11-23 — A3t: D3D11 immediate-context submission optimisation (PARTIAL)

**Goal:** Cut Flush/D3D11 mid submission from ~14–19 ms toward &lt;~8 ms; measure full-scene GPU independently; preserve A3q/A3p.

**Shipped:** Submit profile (`SCR_D3D11_SUBMIT_PROFILE`); async mid GPU timestamps; OM/blend/depth/RTV/layout/CB bind cache; CB content skip; tex-reg reuse; Fill fingerprints; DrawQuad bind-cache invalidate; `docs/A3T_D3D11_SUBMISSION_OPTIMISATION.md`.

**Evidence (RTX 3080 / DXVK):** Flush prep (Fill+GetTexture) ≈12–15 ms; Map ≈1 ms; Dix API ≈0.1 ms; **scratch GPU ≈14–20 ms**. Soft budget: sim≈60, unique_mid≈9–10/s. **CPU &lt;8 ms FAIL; 60+60 FAIL (GPU ceiling).**

**Gate:** Diagnosis **PASS**; micro-opts **PASS**; cmdlist/batching declined; Win GPU **UNVERIFIED**.

## 2026-11-23 — A3s: cached / async GX replay investigation (PARTIAL)

**Goal:** Reduce mid `GX_ReplayCommands` critical path from ~17–21 ms toward &lt;~8 ms; evaluate predecoded/cached replay and async only if profiling justifies; preserve A3q pose + A3p archives; approach 60+60 only with evidence.

**Shipped:** `SCR_MID_PROFILE` stage timers (flush / xfUp / decode / dix); partial XF dirty-range upload; Flush bind-cache (VS/PS/topo/cull/vp/scissor/SRV/sampler); lockless `PoseInterp_OverrideIndexed` under replay isolation; report `docs/A3S_CACHED_AND_ASYNC_GX_REPLAY.md`.

**A3x note:** Topology bind-cache sentinel used `Topo::Tri` (also the common draw topo) → live XFB stretch after util `DrawQuad`; fixed in A3x via `Topo::Invalid` + full XF upload.

**Not shipped (evidence):** Full predecoded FIFO plan (decode only ~2 ms); D3D11 deferred CL reuse (dynamic XF/pose); async worker (does not shrink Flush on single immediate context).

**Evidence (RTX 3080):** Flush ≈75–85% of mid wall (~14–19 ms); decode ~2 ms; xfUp ~0.1 ms. Soft budget: sim≈60, unique_mid≈5/s poseOk+gx. Ignore-budget: ~20–27 Hz 1:1. **&lt;8 ms FAIL; 60+60 FAIL.**

**Gate:** Diagnosis **PASS**; small opts **PASS**; mid &lt;8 ms / sustained 2× **FAIL**. Win GPU **UNVERIFIED**.

## 2026-11-23 — A3r: sustained unique mid throughput (PARTIAL)

**Goal:** ~60 sim + ~60 genuine scratch mids/s with A3q pose injection; no TRACE required.

**Shipped:** Per-sim guest-pace mid; soft budget + EMA/probe; skip mid hash by default; FIFO draw select default 32768 (`SCR_A3E_MAX_FIFO_DRAWS`); status `unique_mid`/`mid_poseOk`/`mid_gx`; `docs/A3R_SUSTAINED_UNIQUE_RENDER_THROUGHPUT.md`.

**Evidence (RTX 3080):** Default: sim≈60, unique_mid≈10/s with poseOk+gx. `SCR_MID_IGNORE_BUDGET`: ~30+30 (sim halved). Mid wall ≈17–21 ms (FIFO replay). **60+60 FAIL.**

**Gate:** Capacity/select **PASS**; pose on accepted mids **PASS**; sustained 2× **FAIL** (replay cost). Win GPU **UNVERIFIED**.

## 2026-11-23 — A3q: mid-replay pose injection + camera consistency

**Goal:** Prove scratch UNIQUE mids consume A3n interpolated Sonic pose and a coherent camera/view policy. Correctness only — no sustained 2× claim.

**Shipped:** `pose=`/`poseOk` diagnosis (bool); MidPoseTrace + gx-consumed delta; guest-thread force-mid under `SCR_MID_POSE_TRACE`; A3e select draw ceiling 65536; `docs/A3Q_MID_REPLAY_POSE_AND_CAMERA.md`.

**Evidence (RTX 3080, `a3q_tr1_mid_pose4.log`):** UNIQUE `poseOk=1 nodes=58 view=8098afe0 gx=110–220`; MidCamera `env=archived_sample_held a3bXF=0`; sim≈60 Hz; pair_reject fail-closed observed.

**Gate:** Pose built+consumed on UNIQUE **PASS**; full-scene env target-time interp deferred; sustained 2× **FAIL** (non-goal). Win GPU **UNVERIFIED**.

## 2026-11-23 — A3p: production-efficient archive + scratch replay

**Goal:** Make FIFO archive capture cheap enough for ~60 Hz sim with complete TR1 archives; enable unique mid scratch when headroom exists. No Approach A redraw.

**Shipped:** Soft-arm without heavy closure; EFB incoming gated + prod hash skip; sample-fp blob cache; covering/sat vertex spans; MEM bounds clamp; lean mid pin (no resData/Apply in prod); mid EvaluatePass on current packet; `docs/A3P_PRODUCTION_ARCHIVE_AND_REPLAY.md`.

**Evidence (RTX 3080):** Capture-only prod ~60 Hz armed dense; baseline ~60. Decoupled: sparse `mid UNIQUE` with distinct hashes; present_calls often ≈ unique_xfb (replay vs wait headroom). `pose=0` on samples → camera consistency PARTIAL (resolved in A3q).

**Gate:** Capture@60 + complete archives **PASS**; sustained ~1 unique mid/guest update **FAIL**; no 120 FPS claim. Win GPU **UNVERIFIED**.

## 2026-11-23 — A3o: decoupled presentation + time-driven pose α

**Goal:** Independent 2× presentation scheduler; time-driven α; safe mid render without advancing guest sim.

**Shipped:** `decoupled_present.*` (`SCR_DECOUPLED_PRESENT`, `_RATE`, `SCR_PRESENT_TRACE`, latency); pose `hostTicks` + 5-slot pin ring; `PoseInterp_BuildForHostTime` / time-driven α; `A2c_DecoupledMidPresent` + `Render_PresentScratchUniqueMid`; report `docs/A3O_DECOUPLED_PRESENTATION.md`.

**Evidence (RTX 3080):** Uncapped+decoupled (no A2b): sim≈60, unique_xfb≈60, present_calls≈120 with mid fail-closed (duplicates only). Dense A2b: sim≈35, no mid headroom. Unique mid 2× **not** claimed.

**Gate:** Timing/scheduler/fail-closed **PASS**; genuine 2× unique renders **FAIL** (archive cost / missing sustained mid). Win GPU **UNVERIFIED**.

## 2026-11-23 — A3n: first live TR1 Sonic pose interpolation

**Goal:** Consume qualified A3l pairs; rigid World + \(V̂\) SLERP; recompute ViewPos; feed existing GX indexed XF. No extra XFBs / no FPS claim.

**Shipped:** `pose_interp.*` (`SCR_POSE_INTERP`, `_ALPHA`, `_TRACE`, `_VALIDATE`); `Pose_InterpRigid` / quat SLERP; `LoadIndexedXF` override via `CanonAddr` ViewPos slots; report `docs/A3N_FIRST_LIVE_POSE_INTERPOLATION.md`.

**Evidence (RTX 3080):** 58-node apply; ViewPos `8098afe0`/`8098d420`; GX `gxOverrides` ≫ 0; CamCut fallback; sim ≈60 Hz. Host rigid tests PASS.

**Gate:** Live interpolated pose **PASS** through GX. Higher presentation FPS remains a **separate** milestone.

## 2026-11-23 — A3m: pose qualification + interpolation readiness design

**Goal:** Qualify A3l snapshots for a future interpolation consumer; produce design only (no interp).

**Shipped:** `pose_qualify.*` (`SCR_POSE_QUALIFY`); `Pose_ClassifyMtx` / `Pose_EvaluatePair`; host test extensions; report `docs/A3M_INTERPOLATION_READINESS_AND_DESIGN.md`.

**Evidence (RTX 3080, `a3m_tr1_qualify.log`):** pairs OK 5564/5581; World 100% Rigid; CamCut=15 Teleport=1 ModelGen=1; camDom vs poseDom confirms World⊥camera. Capture+qualify ~60 Hz.

**Gate:** Interpolation implementation milestone **READY (PASS)** for TR1 Sonic-first; **not started** in A3m. Wisp/respawn/other stages UNVERIFIED.

## 2026-11-23 — A3l: production-bounded pose capture

**Goal:** Coherent World+ViewPos player pose snapshots at ~60 Hz without diagnostic drain; bounded ring; no interpolation.

**Shipped:** `pose_capture.*` / `pose_capture_math.cpp` (`SCR_POSE_CAPTURE`); CalcWorld associate + XFB publish; 3-slot ring; ResDic hierarchy cache; \(V̂\) validation; host `scr_pose_capture_test`; report `docs/A3L_PRODUCTION_POSE_CAPTURE.md`.

**Evidence (RTX 3080, `a3l_tr1_capture.log`):** ScnMdl `809882e0`, ResDic 78 / in-palette 58, `nView=193`; `relMax` ≈0.001–0.004 (A3k ≈0.002 preserved); 5641 complete snaps; slot 0/1; ring wrap OK. In-stage `simulation_hz` avg ≈59.9.

**Perf:** capture-on ~60 Hz; A2e/A2f MATCH; `regression_smoke` OK; MinGW links; Win GPU **UNVERIFIED**.

**Gate:** Pose-capture foundation **PASS**. Interpolation remains a separate milestone — **not started**.

## 2026-11-23 — A3k: ownership lifecycle + ViewPos = V̂·World

**Goal:** Persistent body→ScnMdl path (or prove call-time sufficient); prove/disprove `CModelImpl+0x1C`; close body/root/world/view/GX composition without forcing `M=V·W` with A1b \(V\).

**Result:** Call-time ownership **PASS** for `809882e0`. `CModelImpl+0x1C` **PASS** as factory field; **REJECTED** for live TR1 player (creates never hold that ScnMdl). Visual root = `ScnMdl+0x3C` (≠ `body+0x0C`). **`ViewPos[i] = V̂·World[i]`** with \(V̂=\mathrm{ViewPos}[0]\cdot\mathrm{World}[0]^{-1}\), residual ≈0.002 (8/8 nodes). A1b XF pos0 as \(V\) rejected.

**Perf:** flags-off ~60 Hz; A3k instr ~60 Hz TR1. A2e/A2f MATCH; `regression_smoke` OK; MinGW links; Win GPU **UNVERIFIED**.

**Docs:** `docs/A3K_PLAYER_OWNERSHIP_AND_TRANSFORM_COMPOSITION.md`. Interp gate: ownership/transform/temporal PASS; capture packaging PARTIAL — separate readiness milestone OK; **no interp in A3k**.

## 2026-11-23 — A3j: player model ownership + dual-palette provenance

**Goal:** Close body/component→ScnMdl ownership, resolve high-hit palette groups A (`8098afe0`) and B (`80992ee0`/`80995320`), and bound root composition. No interpolation.

**Shipped:** `a3j_model_palette.*` (`SCR_A3J_PLAYER_MODEL_OWNER`, `SCR_A3J_PALETTE_A_TRACE`, `SCR_A3J_PALETTE_B_TRACE`, `SCR_A3J_ROOT_COMPOSITION`); A3i/A3h double-buffer + ViewNrm/ViewEnv joins; report `docs/A3J_PLAYER_MODEL_AND_PALETTE_PROVENANCE.md`. No G3dProc/View/Construct `PPC_OVERRIDE` (fault class `818000a8`).

**Evidence (RTX 3080, `a3j_tr1_capture4.log`):** ScnMdl `809882e0` `nView=193` — ViewPos=`8098afe0` (group A + slot1 `8098d420`), ViewEnv=`80992ee0` (group B + slot1 `80995320`), ViewNrm=`8098f860`; `b100=2` double-buffer. Call-time CalcWorld under live shell/body **PASS**; stored `body→ScnMdl*` **UNRESOLVED**. `M=V·W` **UNRESOLVED**.

**Perf:** flags-off ~60 Hz; dense diag ~30 Hz. Win GPU **UNVERIFIED**.

**Interp gate:** **Not ready** — need stored ownership path + closed root composition.

## 2026-11-23 — A3i: live Sonic ScnMdl ownership + world/view provenance

**Goal:** Hook nw4r world/view calc (or Colors equiv.), capture `r3=this` under live `shell→body→inst`, join high-hit indexed-XF pals to producing ScnMdl/stage. No interpolation.

**Shipped:** `a3i_model_ownership.*` (`SCR_A3I_MODEL_OWNERSHIP`, `SCR_A3I_CALC_WORLD`, `SCR_A3I_CALC_VIEW`, `SCR_A3I_PALETTE_PROVENANCE`); `ScnMdlSimpleCalcWorld` @ `805B87D0` in `game_addrs`; report `docs/A3I_PLAYER_MODEL_PROVENANCE.md`. G3dProc (`805B8DC0`/`805BBF40`) identified but **not** PPC_OVERRIDE’d (faulted under dense TR1).

**Evidence (RTX 3080):** CalcWorld `this` live with shell `80b58b00` / body `90f9c6c0` / inst `27a5990d`; high-hit ViewPos `8098afe0` (~632) → ScnMdl `809882e0` (`nView=193`) **PASS**; twin ~624-hit pals unresolved **PARTIAL**; body→ScnMdl* word **PARTIAL**; `M=V·W` **UNRESOLVED**.

**Perf:** flags-off ~60 Hz; dense A3i+A3h+A3a busy diag-bound. `regression_smoke` OK; MinGW links; Win GPU **UNVERIFIED**.

**Interp gate:** **Not ready** — need proven body/component→ScnMdl pointer + unresolved high-hit twin + root composition.

## 2026-11-23 — Windows Xbox / SDL gamepad input latency

**Goal:** Investigate GitHub reports of high Xbox controller latency on Windows; fix only with evidence.

**Cause:** `4205982` throttled Windows `SDL_PumpEvents` to 250 ms (hotplug). That also starved `SDL_UpdateJoysticks`, so XInput/HIDAPI pad state could stay stale up to ~250 ms. Linux pumps every frame → unaffected.

**Fix:** `SDL_UpdateJoysticks()` inside `SdlGamepad_Read`; keep hotplug pump throttled. Opt-in `SCR_INPUT_LATENCY` / `--input-latency` timing + overlay. Report: `docs/WINDOWS_XBOX_INPUT_LATENCY.md`.

**Validation:** Source + SDL XInput update path **PASS**; native Windows Xbox hardware **UNVERIFIED**. `regression_smoke` + Linux/MinGW builds OK. No sim/audio timing changes.

## 2026-11-23 — A3h: guest skeleton hierarchy + GX palette provenance

**Goal:** Evidence-driven mapping from player draws → nw4r `ScnMdlSimple` / `ResNode` parents → indexed-XF palette rows. Fix A3g 128-contributor truncation. No interpolation / second XFB / unique-FPS.

**Shipped:** `a3h_skeleton_palette.*` (`SCR_A3H_SKELETON_TRACE`, `SCR_A3H_PALETTE_MAP`, `SCR_A3H_HIERARCHY_DUMP`); FIFO `A3h_OnIndexedXf`; A3g caps draws=768/obs=2048; canonical-only guest reads (fixes CameraManagerTick-attributed SIGSEGV); report `docs/A3H_SKELETON_PALETTE_PROVENANCE.md`.

**Evidence (RTX 3080, `phase33_a3h_tr1_nv21.log`):** inst `27a5990d`; A3g **646/768+ovf0** (was 128+≈518); idxLoads ≤2594/4096+ovf0; ResNode parents **PASS** on resolved ScnMdls (e.g. 6-mtx/7-node trees); indexed XF→guest EA/mtxID **PASS** (mapped=1869); player Sonic ScnMdl ownership **PARTIAL**; `M≠V·W` **UNRESOLVED**.

**Perf:** flags-off ~60 Hz; dense A3h+A3a+A3g busy ~6–8 Hz (diag). A2f-efbfb + A2e-multitex MATCH; `regression_smoke` OK; MinGW links; Win GPU **UNVERIFIED**.

**Next:** Hook `ScnMdlSmpl_G3DPROC_CALC_WORLD`/`CALC_VIEW` (or Colors equiv.) for player `this`; close high-hit palette→ViewPos ownership — still before interpolation.

## 2026-11-23 — A3g: player multi-draw pose aggregation + hierarchy reconstruction

**Goal:** Aggregate A3f’s per-draw player matrices into a coherent per-frame pose; reconstruct hierarchy as far as evidence allows; assess interp readiness. No interpolation / second XFB / unique-FPS.

**Shipped:** `a3g_pose_aggregate.*` (`SCR_A3G_POSE_AGGREGATE`, `SCR_A3G_HIERARCHY_TRACE`, `SCR_A3G_POSE_DUMP`); `playerInstanceKey=hash(shell,body)`; nearest-128 eye-near skeletal draws; `obsKey` temporal match; duplicate row/hash/conflict flags; `inv(V)·M` modelApprox; A3b decompose → READY/UNSUP/UNMATCH; overlay.

**Evidence (RTX 3080, `phase32_a3g_tr1_nv4.log`):** stg110 via `a2g_tr1_enter.txt`; inst stable `27a5990d` (shell `80b58b00` / body `90f9c6c0`); draws=128 +ovf≈518 (honest); uniq obs≈350; `samePrev=1`; interpReady high after settle; roots=0; bone parents **unresolved**. Completeness **PARTIAL**.

**Perf:** flags-off ~60 Hz; dense+A3g busy TR1 diag-bound. A2e/A2f MATCH; `regression_smoke` OK; MinGW links; Win GPU **UNVERIFIED**.

**Next:** Guest bone-tree / palette source hooks; stratified keep beyond 128 — still before interpolation / second XFB.

## 2026-11-21 — A3f: player draw ownership + skeletal-palette provenance

**Goal:** Prove (or reject) draw-time association between the guest player instance and A3a skinned candidates; classify PNMTXIDX matrices; capture consecutive palettes. No interpolation / second XFB / unique-FPS.

**Shipped:** `a3f_player_provenance.*` (`SCR_A3F_PLAYER_TRACE`, `SCR_A3F_PALETTE_CAPTURE`, `SCR_A3F_DUMP`); staged PASS/PARTIAL/FAIL/UNVERIFIED/N/A report; BodyGetWorldMtx fan-out from A1c; A1b shell hooks auto-enable under A3f; `structKey` (no geomSig) for consecutive identity; overlay line.

**Ownership chain (TR1 gameplay, RTX 3080):**
`PlayerGetPos` / `PlayerGetWorldMtxPtr` / `BoostPluginTick` r4 → shell `80b58b00` → `+0x28` → `+0x84` → body `90f9c6c0` → `BodyGetWorldMtx` (`fn_80053718`) refreshes `body+0x0C` (T often 0) + pos `body+0x168` → A3a draw-time XF model×view bones nearest to `V·playerPos`.

**Candidate `66308a11`:** **REJECTED** as the player draw (pre-gameplay only; `tgtNear=0` in `stg110`). A3e stability was draw identity without guest ownership.

**Proven palette:** multi-row `posMtxDir=1` near-eye meshes (bestDist≈0.4–1.0); PNMTXIDX rows e.g. 0/3/6/9/12; kind=`modelViewBone`; complete **per draw** (not full skeleton). Multiple `structKey`s under one body. Log: `out/phase31_a3f_tr1_dense_nv.log` (+ `a2g_tr1_enter.txt`).

**Perf:** flags-off ~60 Hz; A3f+A3a title ~60 Hz; dense+A3f busy TR1 diag-bound. A2f MATCH; `regression_smoke` OK; MinGW links; Win GPU **UNVERIFIED**.

**Next:** Multi-draw player palette aggregation / bone hierarchy; stratified A3a keep — still before second XFB.

## 2026-11-21 — A3e: dense-frame archive scalability + player palette

**Goal:** Complete busy TR1 A2b/A3a archives without silent truncation; stable player skeletal palette across consecutive frames (no interp). Preserve A2/A3 exact-match; guest/audio timing; no second XFB / unique-FPS.

**Shipped:**
- `a3e_budgets.*` — `SCR_A3E_DENSE` heap caps (A2b res **16384**/128 MiB, cmd 16 MiB, A3a draws **16384**); soft-arm `SCR_A3E_ARM_ON_DRAWS`; `rejectedResources` + Incomplete (honest); overlay line
- `a3e_player_palette.*` — `SCR_A3E_PLAYER_PALETTE`; identityKey-stable cand palette; mtx row hashes; no interp
- A2b → vectors + runtime caps; A3a → heap draws / `A3a_CapMaxDraws`; A2c family `A3e-dense` (slots=8); a2g → `A3e_OnStageEntered`
- `tools/run_nvidia_clean.sh` — clean-env RTX path (`VK_ICD_FILENAMES=nvidia_icd.json`); Cursor LD pollution broke DXVK CreateDevice (do not use RADV for validation)

**Evidence (RTX 3080):** `out/phase30_a3e_tr1_nv2.log` (+ `phase30_a3e_tr1_nv.log`). Early 167/167 complete + MATCH; busy cover peak 632/632 @ 651 res; A3e-dense MATCH at deps≈6933 pass≈256 KiB (`colorMis=0`); palette `id=66308a11` stable 31 XFBs mtxN=4 changing (body EA=0 PARTIAL); soft-arm @167; watchdog 0. Flags-off ~60 Hz (`phase30_a3e_perf_off_nv.log`). Exact A2f MATCH (`phase30_a3e_exact_nv.log`). `regression_smoke` OK; MinGW links; native Win GPU **UNVERIFIED**.

**Limits:** Soft-arm + capture cost → peak obs below prior ~31k uncapped; body EA often unset; still Incomplete past caps (honest).

**Next:** Player body-EA latch / stronger ownership; denser-than-16k strategy or stratified sampling; still before second XFB.

## 2026-11-21 — A3d: full-scene GX archive coverage audit

**Goal:** Evidence-based accounting of what a real gameplay frame archives/replays — beyond the A3c env subset. No second XFB / no unique-FPS / no skeletal interpolation.

**Shipped:** `a3d_scene_coverage.*` (`SCR_A3D_SCENE_COVERAGE`); category histogram (HUD / env static|moving / skinned player|other / particle-like); A3a store cap **1536** + `overflowCat[]` for uncapped observation; A2c → `A3d_NoteReplay`; overlay line; bounded dumps (gameplay-first).

**Coverage terms:** observed ≠ captured ≠ complete ≠ replayable ≠ exact-match validated ≠ interpolatable.

| Scene | Evidence | Headline |
|-------|----------|----------|
| Title/menu HUD | `phase29_a3d_title_cover.log` | ~70 draws, **100%** A3a store, A2b often `complete=1`; category ≈69 HUD + particles |
| Early TR1 (quiet) | `phase29_a3d_tr1_cover2.log` xfb≈828–879 | **167/167** draws; hud=69 envS=45 skinP=1 skinO=51; rows=10 plyCand=1; A2b complete (356 res) |
| Busy TR1 | Prior `phase28_a3c1_tr1b.log` (A3a@400) | Peak **drawCount≈31027** with massive store drop; A2b hits **2048** resource cap → not full-scene complete |
| Exact MATCH | `phase29_a3d_exact_title.log` / `phase29_a3d_tr1_cover.log` | A2e multitex + A2f efbfb colour+depth MATCH (selected families ≠ full scene) |

**Perf:** flags-off / A3d-only ≈60 Hz (RTX 3080 via `tools/run_nvidia_clean.sh`); A2b+A3a adds cost under load. Disabled → no A3d spam.

**Limits (superseded in part by A3e):** Busy frames exceeded A3a/A2b caps at A3d time; skinned IDs candidate-heuristic; RADV stage-load watchdog hangs; native Windows GPU **UNVERIFIED**.

**Next:** → A3e (done above).

## 2026-11-21 — A3c.1: endpoint reference semantics + depth classification

**Goal:** Explain α=0 vs α=1 asymmetry; prove once-only delta application; classify midpoint depth; keep diagnostics from tanking sim Hz.

**Endpoint asymmetry cause (Confirmed):** Archive is frame \(N{+}1\) with \(V_{\mathrm{base}}=V_{\mathrm{curr}}\). α=1 → \(D=I\) → MATCH. α=0 applies previous camera to **the same** \(N{+}1\) geometry → DIFF vs archive live image is **expected** (camera-only), not a broken previous-frame endpoint. Cross-frame previous endpoint = Test D (prior archive’s identity MATCH).

**Shipped:** Labeled probes (A identity / B α=1 / C α=0 camera-only / D prior identity / Mid); `depthClass`; geomUnchanged via A3a `identityKey`+`geomSig`; coverage log; `SCR_A3C_PROBE_LIMIT`; skip A3b probes on A3cEnv; math tests for base=\(V_{\mathrm{curr}}\).

**Evidence (`phase28_a3c1_tr1b.log`):**
- Test A/B exact MATCH; `applies=1 xfHooks=8` (begin once + per XF load).
- Test C: `geomUnchanged=1`, colour+depth DIFF, `camDist≈3.08`, explicitly not vs live \(N\).
- Test D: prior archive identity retained.
- Mid: `expected_camera_motion` + `depth_only_camera_motion` classified; `camLerp=1`.
- Capture path ~50–56 Hz; probe sets ~15–22 Hz; `regression_smoke` + math test OK.

**Limits:** Full-scene / skeletal / second XFB unchanged. Dense A3cEnv replays still costly while probes run.

## 2026-11-21 — A3c: coherent TR1 environment capture + natural camera interp

**Goal:** Bounded, coherent Tropical Resort Act 1 environment subset rendered in scratch at a **naturally** interpolated camera pose (consecutive guest frames), with exact archive endpoints. No second XFB / no unique-FPS / no skeletal or player-body work.

**Selected group:** `A3cKind_Env` static/single-matrix world draws (DL or larger non-UI); excludes HUD, skinned multi-row actors, player candidates. A2c family `A3cEnv` with raised select budgets when `SCR_A3C_*` on.

**Shipped:** `a3c_env_capture.*`; A2b budgets (8 MiB cmd / 2048 res / 24 MiB); A3a 400 draws; A3b `baseIsPrev`, row mask, frozen camera pair; A2c `A3cEnv` family + sync natural probes.

**Transform:** Archives embed \(V_{\mathrm{curr}}\) → \(D = V_\alpha · V_{\mathrm{curr}}^{-1}\) (`baseIsPrev=false`). XF loads re-hooked once. Projection unchanged.

**Superseded probe framing:** See A3c.1 for correct α=0 / Test D semantics (`phase28_a3c1_tr1b.log`).

**Limits:** Full TR1 still overflows on densest frames. Not full-scene / not production high-refresh.

**Next:** Broader env layers / multi-pass depth stacks still before skeletal interp or second XFB.

## 2026-11-21 — Windows controller fix (critical)

**Goal:** Reliable Windows/Wine controller input (Xbox + DualShock/DualSense) without regressing Linux.

**Root cause:** First pass used XInput-only packing. DualShock 4 (`054C:05C4`) is not an XInput device, so Wine/Windows saw `pads: 0` while Linux SDL listed `PS4 Controller`. Earlier slot-packing bug (raw XInput user index as player slot) remains fixed by packing connect order.

**Fix (`fix/windows-controller`):**
- Shared `runtime/platform/sdl_gamepad.{h,cpp}` for Linux + Win32.
- Win32: `SDL_Init(GAMEPAD)` only (no SDL video); HIDAPI hints before init; hotplug via `SdlGamepad_PumpHotplug`.
- CMake: FetchContent SDL3 for `WIN32`; link `SDL3::SDL3`; POST_BUILD copy `SDL3.dll`.
- `Ui_FeedGamepadFromPads()` for launcher/overlay ImGui nav from packed slot 0.

**Validation:**
- MinGW: PE imports `SDL3.dll` (not `XINPUT1_3.dll`); `SDL3.dll` beside exe.
- Wine + USB DS4: `--list-gamepads` → `pads: 1` / `0: PS4 Controller`.
- Linux native: same pad → `pads: 1` / `PS4 Controller`.
- **Native Windows hardware:** still required before release claim (Wine ≠ native).

## 2026-11-21 — A3b: camera-pose interpolation + scratch rendering

**Goal:** Interpolate consecutive camera poses (TRS/quat, not element-wise view lerp) and apply the intermediate pose to archived GX rendering in scratch only. No second XFB / no unique-FPS claim / no skeletal interp.

**Camera / view semantics:** A1b `viewMtx` = first XF LoadXF of PNMTX0 in the XFB frame = guest **world-to-view** (3×4 row-major, column vectors). Model-views are `View*Model`; camera delta `D = Vα · inv(V0)` is **left-multiplied** onto GX_PNMTX0..9 (rows 0,3,…,27). PNMTX0 is not always a standalone camera during UI; during menu/TR1 motion `viewT` tracks camera movement. Guest `CameraManager` node pos hooks often idle (`camPos=0`); XF view is the rendering source of truth for A3b.

**Shipped:** `a3b_camera_math.*` (decompose/slerp/delta) + `a3b_camera_interp.*` (pose ring, cut/proj fail-closed, scratch apply); `SCR_A3B_CAMERA_INTERP`, `SCR_A3B_CAMERA_ALPHA`, `SCR_A3B_FORCE_VIEW_DX` (static-view midpoint proof); unit test `scr_a3b_camera_math_test`; A2c probes TestA/B/C; overlay line.

**Evidence:**
- Math unit test OK (identical / translate / rotate / slerp sign / singular / shear / reflection).
- TestA α=0 endpoint MATCH+exercised on A2f (`phase27_a3b_force_dx.log`).
- TestC α=0.5 with `FORCE_VIEW_DX=8` midpoint hash distinct + TestB α=1 DIFF (`phase27_a3b_force_dx.log`).
- TR1 consecutive poses with `fail=000` and smooth `viewT` motion; cuts `fail=020` (`phase27_a3b_tr1_view.log`).
- Boot proj changes fail-closed (`fail=080`); A2d/A2e/A2f still MATCH; capture-off ~60 Hz; `regression_smoke` OK.

**Limits:** Full TR1 scene archives still overflow / not replay-ready — A3b scratch proof uses complete A2f/A2e UI passes + forced view delta, plus real pose capture on TR1. Not full-scene camera interp. No second XFB.

**Next:** Bounded camera-sensitive env draw archive for natural (non-forced) midpoint on 3D geometry — still before skeletal interp / second XFB.

## 2026-11-21 — A3a: draw-level transform attribution + scratch matrix override

**Goal:** Know which PNMTXIDX rows each GX draw uses, correspond draws across frames, and safely substitute a matrix in scratch replay only.

**GX semantics:** Per-vertex PNMTXIDX (VCD) or `XF_MATINDEX_A`; row index → `xfmem[row*4..]`. Not “last LoadXF”. Skinned draws use multiple rows.

**Shipped:** `a3a_draw_attr.*` — `SCR_A3A_DRAW_ATTR`, `SCR_A3A_MATRIX_OVERRIDE` (+ mode/row/dx); hooks in `Render_Draw` / `Render_OnXF` / A2c probe; overlay line.

**Evidence:** TestA noop MATCH+exercised (`phase26_a3a_testA.log`); TestB tx DIFF on A2e (`phase26_a3a_testB.log`). TR1: stable skinned `id=66308a11` rows 9/12/15/18 with `candΔ` (`phase26_a3a_tr1_attr2.log`). A1b player hooks fire but `+0x168` stayed ~(0,1,0) / body mtx identity.

**Interp feasibility:** Prefer TRS on bones + A1b view for camera; no element-wise lerp. **Next A3b:** camera-only view scrub **or** one confirmed bone TRS after reliable world pose — still no second XFB / no unique-FPS.

## 2026-11-21 — A2g-StageCoverage: TR1 access + natural EFB search

**Goal:** Reproducible Tropical Resort Act 1 entry on an isolated NAND, then natural (unforced) cross-frame EFB sampling search during real gameplay.

**Shipped:** `--nand` / `SCR_TEST_NAND_DIR` isolation + boot diagnostics; `tools/setup_a2g_test_nand.sh`; `tools/a2g_tr1_enter.txt`; stage/disc hints in `a2g_natural_trace`; audit `docs/NAND_SAVE_AUDIT.md`.

**Fixture:** Copy of verified in-tree save (Tropical Resort unlocked) into gitignored `out/test_nand/` — not a hand-written flag dump. Userdata SHA unchanged across test runs.

**Stage entry:** **PASS** — `A2g-Stage: entered 'stg110'` + music stage context (`phase25_tr1_nat_full.log`). Input = normal pad script only.

**Natural TR1 (~8k presents, walk/jump/boost/camera/pause):** nextXfb=**0**, multiXfb=**0**, CROSS=**0**, longestLifeXfb=**0**. Resources replaced same-present before later sampling. Synthetic history stress **skipped** (no new lifetime question beyond A2g retain MATCH + this natural result).

**Perf:** Trace-on TR1 sim often ~35–55 Hz (stage + trace cost); underruns≈0 after settle. Capture/trace off path unchanged. No unique-FPS claim.

**Next:** Other stages if needed; natural replay still blocked (no consumer). Do not equate A2g selftest with natural.

## 2026-11-21 — A2g-Natural: live cross-frame EFB discovery

**Goal:** Find whether the unmodified game samples an unrecreated EFB→tex generation across a guest/present boundary.

**Shipped:** `SCR_A2G_NATURAL_TRACE=1` (`a2g_natural_trace.*`) — create/replace/sample/invalidate counters + bounded CROSS edges; `SCR_A2G_SELFTEST` gates synthetic retain (default on with scratch replay).

**Evidence:** Title + 150s TAS menu mash — **0** next/multi natural samples (`phase24_nat_*.log`); ~129k creates / ~593k same-frame binds; replacements ≈ creates. Trace @ ~60 Hz. Selftest still MATCH; off silent; `regression_smoke` OK.

**Natural replay:** not started (no consumer). Follow-up: A2g-StageCoverage (TR1).

## 2026-11-21 — Approach A2g: cross-frame EFB texture persistence

**Goal:** Retain scratch EFB→tex generations across a guest/present frame boundary and sample them in the next frame with exact live MATCH.

**Audit:** Live `s_efbCopies` persist on the host, but title/menu always re-copy before sample (0 cross-frame samples in >200k hits). Split live vs scratch maps; genId + canonical dest keys; prev/curr archive packets + edges.

**Controlled proof:** Consecutive A2f idle passes; producer → retain scratch copies → consumer with skip-tex-copy under isolation. `edges=5/5`, `copyH=5/5`, `retain=1`, `dCmp=1 MATCH` (`phase23_a2g_selftest2.log`). A2f/A2e still MATCH. Capture off ~60 Hz; on-path still ~35 Hz.

**Next:** Natural live cross-frame sample (gameplay history buffer) or longer history ring — no scene-wide / no unique-FPS. Docs: `docs/FRAME_RATE.md` A2g.

## 2026-11-21 — Approach A2f: controlled EFB-feedback capture/replay

**Goal:** Archive and scratch-replay a pass with real EFB→tex feedback (producer → copy → sample → consume), with exact MATCH. Also defer everyPixel compare off the XFB critical path where possible.

**Selected pass:** Title/boot idle HUD mip-chain (~5504 B, ~70 draws, **5 sampled EFB copies**). Same screen as A2d, but now classified `A2f-efbfb` once copy→sample is closed. Prior bug: isolation `DoEFBCopy` read **live** EFB; fixed to copy from **scratch**.

**Shipped:** `A2bRes_EfbCopy` + Sampled; scratch-sourced DoEFBCopy; `A2cReady_EfbFeedback`; async compare begin/poll (skipped ≠ MATCH); `SCR_A2C_COMPARE_SYNC`.

**Validation (`out/phase22_a2f_*.log`):** A2f-efbfb MATCH (`efbC=5/5`, `det=1`, `colorMis=0`, `depthMis=0`, `dCmp=1`, `liveC==scrC`); A2e-multitex also MATCH under A2f (`phase22_a2f_long.log`); capture off ~60 Hz; on-path ~35 Hz (capture/replay cost; async compare does not eliminate it); underruns≈0 after settle; `regression_smoke` OK. MinGW links; native Win GPU replay unverified.

**Next:** cross-frame EFB texture lifetime, or another static/UI profile — no scene-wide / no unique-FPS. Docs: `docs/FRAME_RATE.md` A2f.

## 2026-11-21 — Approach A2e: second independent static/UI pass MATCH

**Goal:** Show A2c/A2d archive→incoming-EFB seed→scratch MATCH is reproducible on a second, structurally different static/UI pass — not a one-pass special case. No scene-wide / interpolation / second XFB / unique-FPS claim.

**Second pass (A2e-multitex):** ~12.1–12.5 KiB cmds, ~80–82 draws, **8–10 texture deps** (no DL). Contrasts A2d-idle (~5.5 KiB / ~70 draws / 1–3 deps, typically 1 DL + 1 tex). Classified by size/draw/dep fingerprint only.

**Shipped:** `A2cPassFamily` + per-family ready/replay slots; seed colour/depth verify (`seed=1/1`); dual-family overlay; post-dual-MATCH replay backoff. Same boundary/isolation as A2d.

**Validation (`out/phase21_a2e_*.log`):** A2d-idle **MATCH** and A2e-multitex **MATCH** (`det=1`, `colorMis=0`, `depthMis=0`, `dCmp=1`, `liveC==scrC`, `liveD==scrD`); A2d still MATCH after A2e; capture off silent @ ~60 Hz; `regression_smoke` OK. Diagnostic on-path slows uncapped sim while comparing — expected, default off.

**Next:** Controlled EFB-feedback experiment, or a third static/UI profile — still no actors / no scene-wide. Docs: `docs/FRAME_RATE.md` A2e.

## 2026-11-21 — Approach A2d: EFB initial-state + host-state closure

**Goal:** Eliminate A2c live-vs-scratch DIFF for the selected title/boot pass by capturing pass-entry EFB (colour+depth), seeding scratch from it, matching the comparison boundary to pass-exit (pre-post-XFB-clear), and realising host draw state from archived `g_gx` + resources.

**Boundary:** Commands `[0, first toXFB BP 0x52)` exclusive. Incoming EFB = after post-XFB `ClearEFB` (`A2b_OnPassEntryEfb`). Live reference = EFB at `A2b_OnXfbCopy` before that clear. Scratch = replay of the same prefix into independent RTVs.

**Shipped:** GPU `CopyResource` EFB slots; scratch seed (no post-seed clear); exact colour + depth compare (hash-authoritative depth); host reset via `gxStart` + `Render_ResetHostDrawState` + tex-cache drop; honest `MATCH` / `DEPTH_DIFF` / `COLOR_MATCH` verdicts. Default off.

**Validation (`out/phase20_a2d_*.log`):** `det=1`, `colorMis=0`, `depthMis=0`, `dCmp=1 MATCH` with `liveC==scrC` and `liveD==scrD`; `efbIn=yes`; capture off silent; sim/unique_xfb ≈60; `regression_smoke` OK. **No unique-FPS claim.**

**Completeness:** command + resource + initial-state + host-state (this D3D11 path) + determinism + **pixel equivalence** for this pass. EFB-as-texture chains / scene-wide / interpolation **not** claimed. Next: A2e second static/UI pass MATCH gate.

**Docs:** `docs/FRAME_RATE.md` A2d.

## 2026-11-21 — Approach A2c: resource closure + scratch-EFB replay

**Goal:** Close vertex/texture deps for a selected archived pass; optionally replay into an isolated scratch EFB with PE IRQs suppressed. No second game XFB / no interpolation.

**Selected pass:** Title/boot idle (~5504 cmd bytes, ~70 draws, 1×64 B DL + 1×~150 KiB texture). Chosen for size, reproducibility, and lack of moving scene actors — not assumed fully self-contained for pixel parity.

**Shipped:** Draw-time vertex-array range capture; texture/TLUT/TMEM snapshots; resource dedupe/refcounts (256 / 4 MiB); per-pass `A2cPassReport` readiness gate; `SCR_A2C_SCRATCH_REPLAY=1` scratch RT + PE suppress + guest RAM/`g_gx` restore; overlay line. Default off.

**Validation (`out/phase19_a2c_*.log`):** ready title frames with `reqUnres=0`; replay `det=1 drew=1`; full-EFB fingerprint **DIFF** vs live; capture/replay off silent; sim/unique_xfb ≈60. Gate rejects incomplete deps. **No unique-FPS claim.**

**Honest status:** Resource closure + isolated deterministic scratch output **yes**. Pixel MATCH vs live **not yet** (A2d). Scene-wide replay **not** claimed.

## 2026-11-21 — Approach A2b: bounded GX FIFO archive

**Goal:** Opt-in archive of GX FIFO bytes + draw-context/resources **before** `ProcessFifo` erases them. Capture/validate only — **no replay / redraw / second XFB**.

**Lifecycle:** `GPFifo` → Gather → 32 MiB ring → GpuThread → `s_fifo` → **`A2b_OnFifoSubmission`** → `ProcessFifo` erase. DLs / indexed XF snapshotted at decode; XFB finalizes GX + A1b/A1c context + CP array inventory.

**Shipped:** `runtime/debug/a2b_fifo_archive.*` behind `SCR_A2B_FIFO_CAPTURE=1` / `SCR_A2B_FIFO_DUMP=1` / `SCR_A2B_FIFO_DUMP_DIR`. Bounds 4 MiB / 512 coalesced subs / 96 resources / 1 MiB res copies. Overlay line; curr/prev compare; structured `.bin`+`.txt` dumps. Default off; FIFO processing unchanged.

**TR1 (`out/phase18_a2b_tr1b.log`, `out/a2b_dumps_tr1b/`):** bin size matches `totalBytes`; no silent cmd truncation after coalesce; busy frames hit **resource** cap (`flags` Incomplete) while cmds stay complete; with A1b/A1c: `a1b=yes`, `ply=yes`, `a1cLoads`~1200; sim≈60, unique_xfb≈60, underruns≈0. Capture-off silent. Boot on/off same unique-frame metrics.

**Complete:** ordered command bytes + hashes; DL/indexed-XF copies when under caps; XF/CP/BP end-of-frame snap; guest correlation hooks. **Unresolved:** vertex/index extents, TMEM/textures, EFB pixels, object-stable tags from slots. **Not replay-ready.**

**Next:** A2c — smallest IRQ-suppressed scratch-EFB replay of one archived pass after resource completeness work. Docs: `docs/FRAME_RATE.md` A2b.

## 2026-11-21 — Approach A1c: scene-wide GX transform capture

**Goal:** Observe GX position-matrix loads + guest `BodyGetWorldMtx` refreshes without extra sim/XFB.

**Player (`fn_80053718`):** Refreshes `body+0x0C` via `fn_800533E8` only when dirty bit0 at `+0x2DD8`; returns `+0x0C`. A1b identity-T came from reading without that path / T often 0 even after refresh. Position stays at `+0x168`. Capture is post-`PPC_ORIGINAL(BodyGetWorldMtx)` only.

**Shipped:** `SCR_A1C_GX_CAPTURE` / `SCR_A1C_GX_DUMP` — bounded XF pos-mtx loads (≤128/frame, slots 0–9), body EA samples (≤48), curr/prev frame, overlay. `Render_OnXF(..., indexed)`.

**TR1 evidence (`out/phase17_a1c_tr1*.log`):** slots 1–9 T move with camera/scene (e.g. (−34,−22,−167) → (−0.3,−16,−64)); player `bodyEa` stable with hash changes; ≤1 guest body EA (player); 1000+ loads/frame truncated; sim≈60, underruns≈0; capture-off silent. **No unique-frame claim.**

**Ready for A2?** Observation yes; object-stable interp **no** without FIFO archive + better actor tagging. Next: A2b archive XF/draw bytes.

## 2026-11-21 — Approach A1b: guest pose / camera-state capture

**Goal:** Immutable guest pose snapshots for future host interpolation (Approach A). No extra unique XFBs.

**Shipped:** `runtime/debug/a1b_pose_capture.*` behind `SCR_A1B_POSE_CAPTURE=1` / `SCR_A1B_POSE_DUMP=1`. Curr+prev `A1bPoseSnap` at sim-frame end; XF proj/viewport + first pos-mtx-0 view at XFB. Overlay line when enabled.

**Guest sources:** `PlayerGetPos` (`0x80033C34`, r4=shell), `PlayerGetWorldMtxPtr` (`0x80033C78`), `BoostPlugin*` r4; body via shell→`+0x28`→`+0x84`; mtx `+0x0C`, pos `+0x168`. `CameraManagerTick` (`0x80571720`). **Not** `lbl_808F3378` as shell (type `0x88C0`; chain invalid). MEM2 pointers (`0x9…`) accepted.

**Validation:** Title + TR1 path (`--nand userdata`, phase8-style input script). `player=ok` with live shell/body; viewT moves with camera; `pair=yes`; sim≈60; in-stage underruns≈0; capture-off silent. Body `+0x0C` translation often identity without `fn_80053718` refresh — documented blocker for A2. No unique-frame claim.

**Docs:** `docs/FRAME_RATE.md` A1b (sources, matrix conventions, scene-wide classification). `regression_smoke` after push.

## 2026-11-21 — Approach A1: renderer feasibility investigation

**Pipeline:** Guest `fn_800123A0` → `fn_800115BC` → `fn_80014AA8`/`fn_80014BD0` (update+draw coupled) → GXFIFO → `gx_fifo` consume/erase → BP `0x52` XFB → Present. `Renderer_RepeatLastXfb` is blit-only.

**A/B/C/D:** Guest redraw unsafe (`fn_8053FCA4` / update slot 3). FIFO replay unavailable (bytes erased) and identical without matrix patch. Host interpolation is the viable long-term path but needs actor matrices (not in `game_addrs` yet). Approach B still rejected.

**Prototype:** No safe unique-frame spike this phase. Groundwork only: `SCR_A1_XF_CAPTURE=1` snapshots XF projection/viewport at each XFB (`runtime/debug/a1_xf_capture.cpp`); does not raise `unique_xfb`. Docs in `docs/FRAME_RATE.md` (A1 section).

Boot-path uncapped @ 120 Hz (`out/phase15_a1_{off,on}.log`): with/without capture, `simulation_hz`/`unique_xfb`/`unique_frames_presented` ≈ 60, `present_calls` ≈ 120, underruns ≈ 0. Capture does not inflate unique frames. `regression_smoke` OK.

## 2026-11-21 — Genuine unique frames >60: blocked; Approach A roadmap

**Verdict:** Uncapped today is presentation-uncapped only (`unique_xfb` ≈ 60). Guest update→draw→FIFO→XFB is one chain per `FrameLoopWait`; FIFO is consumed (not safely replayable); raising sim Hz (Approach B) breaks per-iteration systems. **Approach B rejected.** Long-term path is Approach A (decoupled host render between 60 Hz sim steps) — multi-phase; not claimed complete.

Delivered A0: architecture docs in `docs/FRAME_RATE.md`, `unique_frames_presented` metric (first Present per XFB only), audio underrun check vs 60 FPS baseline. Do not treat `present_calls` as unique game FPS.

Boot-path `--perf` scale=3 @ 120 Hz (`out/phase14_*.log`):

| Mode | sim | unique_xfb | unique_frames_presented | present_calls | underruns/window | repeats |
|------|----:|-----------:|------------------------:|--------------:|-----------------:|--------:|
| uncapped `--no-vsync` | ~60 | ~60 | ~60 | **~120** | ~0 | ~0–2 |
| uncapped `--vsync` | ~60 | ~60 | ~60 | ~60 | ~0–2 | ~0 |
| `--60fps` | ~60 | ~60 | ~60 | ~60 | ~64 (pre-existing boot/SDL) | ~0 |
| `--frame-rate 30` | ~30 | ~30 | ~30 | ~30 | ~0–7 | ~0 |

Uncapped underruns ≤ 60 FPS baseline; `unique_frames_presented` tracks `unique_xfb`, not re-Presents.

## 2026-11-21 — High-refresh presentation: honest metrics + paced Present

**Problem:** Uncapped mode reported ~500–700 “FPS” from `Present()` spam of an unchanged XFB while `unique_xfb` stayed ~60. That figure is not unique game frames.

**Fix:**
- Pace uncapped `Renderer_RepeatLastXfb` to `display_refresh_hz` (or `host_fps_cap`) when VSync is off; stop ~1000 Hz Present spam.
- VSync on: unique-XFB `Present(1)` only (FIFO / host refresh); pace loop pumps AI/AX without re-Present(1) (avoids starving audio). Compositor holds each image across refreshes.
- Status / overlay / `--perf`: `simulation_hz`, `unique_xfb`, `present_calls`, `display_refresh_hz`, `guest_vi_hz`, `vsync`.
- CLI `--vsync` / `--no-vsync`. Docs: no safe unique &gt;60 Hz without redesign/interpolation.

Boot-path `--perf` scale=3 on 120 Hz (vkd3d FIFO when vsync on):

| Mode | sim | unique_xfb | present_calls | display | audio repeats |
|------|----:|-----------:|--------------:|--------:|--------------:|
| uncapped `--no-vsync` | ~60 | ~60 | **~120** | 120 | ~0 |
| uncapped `--vsync` | ~60 | ~60 | **~60** | 120 | ~0 |
| `--60fps` | ~60 | ~60 | ~60 | 120 | ~0 |
| `--frame-rate 30` | ~30 | ~30 | ~30 | 120 | ~0 |

Logs: `out/phase13_*.log`. `regression_smoke` OK. See `docs/FRAME_RATE.md`.

## 2026-11-21 — Split sim / xfb / present / display / VI metrics

Status + FPS overlay no longer treat `g_framesPresented` (Present calls, including uncapped re-presents) as “the” FPS. Report `sim`, `xfb`, `present`, `guest_vi`, host `display` Hz, and VSync/tearing. DXGI `ALLOW_TEARING` when VSync is off (if supported). VSync sync interval follows the host refresh, not emulated VI. See `docs/FRAME_RATE.md`.

## 2026-11-21 — Uncapped audio: pump AI/AX during re-present wait

**Cause:** `PaceUncappedHost` busy-re-presented without `Sched_RunDue` / `ppc_check_irq`. 30/60 modes rely on VI-spin IRQ checks to push AI DMA and run guest AX mid-frame; skipping that starved the mixer → hundreds of `g_audioRepeats`/s and broken audio while present stayed high.

**Fix:** Each pace-loop iteration runs `Sched_RunDue` + `Irq_Update` + `ppc_check_irq` (same path as VI spins), then optional `Renderer_RepeatLastXfb`. Sim stays 60 Hz; present stays uncapped.

Measured boot-path status (scale=3):

| Mode | Sim | Present | Underruns (avg) | AI repeats (avg) | Rate |
|------|----:|--------:|----------------:|-----------------:|-----:|
| 30 | ~30 | ~30 | ~0 | **0** | ~32 kHz |
| 60 | ~60 | ~60 | ~0 | **0** | ~32 kHz |
| Uncapped (before) | ~60 | ~800 | variable | **200–750** | dips |
| Uncapped (after) | ~60 | ~850–900 | ~0 | **~0–6** | ~32 kHz |

Logs: `out/phase11_audio_{30,60,uncapped}.log`.

## 2026-11-21 — Uncapped: 60 Hz sim + unlocked re-present (no gameplay speedup)

**Regression after aacec3a:** Skipping VI barriers unlocked ~400–540 present Hz, but the guest loop also ran that fast. Wall-clock overwrite of `lbl_808F2D98` was insufficient — many systems advance once per `FrameLoopWait` (see decomp `fn_800115BC` + FRAME_RATE audit).

**Fix:** Keep VI barrier bypass for presentation. Publish fixed `N=1` / `dt=1/60`. `PaceUncappedHost` holds **sim at 60 Hz** and calls `Renderer_RepeatLastXfb()` until the next sim slot. `host_fps_cap` limits re-presents only. See `docs/FRAME_RATE.md`.

Boot-path `--perf` (scale=3), measured:

| Mode | Sim Hz | Present Hz | Notes |
|------|-------:|-----------:|-------|
| `--frame-rate 30` | ~30 | ~30 | unchanged |
| `--60fps` | ~60 | ~60 | unchanged |
| `--frame-rate 0` | **~60** | **~790–835** | ~730+ re-presents/s; xfb ~60 |

Logs: `out/phase10_perf_{30,60,uncapped}.log`.

## 2026-11-21 — Uncapped mode: remove secondary 60 Hz VI barriers

**Root cause:** After bypassing `FrameLoopWait`'s `VIGetRetraceCount` EQ spin, the guest still blocked on `fn_80354320` (VI flush drain) and `fn_80353360` (wait for retrace-counter bump). Both sync to emulated 60 Hz VI — explaining `--perf` with **0 EQ spins** but a hard ~16.7 ms guest∶XFB∶present period.

**Fix (partial):** Override those as `VIFlushAndWait` / `VIWaitNextRetrace`; no-op while uncapped. Superseded for gameplay timing by the sim/present split above.

## 2026-11-20 — Release v0.3.7 (hotfix)

- Music original preview (vgmstream-cli), managed Windows Music deps persistence/Check tools, and Music tab performance since 0.3.6.

## 2026-11-20 — Fix original preview picking vgmstream123

- Doctor preferred `vgmstream123` (player) after `vgmstream-cli -h` exited 1; preview then failed with “Live output driver does not take an output file”.
- Probe decode-only CLI (banner/`-o outfile`); never select 123. Win32 `ExistsFile` + prefer `music_asset.exe` beside the launcher for winpthread.

## 2026-11-20 — Music Library UI performance

- Root cause of tab lag: per-frame full `Wav_Load` in list status + Windows `MusicDeps_Status`/LinkBins on every draw + unclipped list.
- Fix: `Wav_Probe`, ImGuiListClipper + filtered index cache, deps status cache; `tools/music_perf_check.sh` + `docs/MUSIC_LIBRARY_PERFORMANCE.md`.

## 2026-11-20 — Fix Check tools vs managed Music deps

- Embed Python `._pth` ignores PYTHONPATH → `music_asset` now bootstraps `sys.path` via `-c`; rewrite read-only `python312._pth` for site-packages; normalize `/` in extract paths for Wine/Win32.
- Doctor skips unusable drop-ins and continues to managed `current/bin` (bad AppData ffmpeg no longer blocks).

## 2026-11-20 — Fix Windows managed Music deps persistence

- Root cause: install markers/usable checks disagreed with `extract_to`; CLI readiness only looked at `current/bin`, so a failed LinkBins left packages “missing” and triggered redownload loops.
- Fix: files under manifest `extract_to` are authoritative (no redownload when present); LinkBins recursive + primary publish into `current/bin`; doctor/manager share that path; detailed `[Dependency]` logs; path-contract tests in `music_deps_test.sh`. Native Windows relaunch E2E still UNVERIFIED.

## 2026-11-20 — Release v0.3.6 (hotfix)

- Windows Music tab **Install Music tools** (auto deps manager) + vgmstream discovery + CreateProcess 87 lineage from 0.3.5.

## 2026-11-20 — Windows Music Library automatic dependency manager

- Pinned `data/music_deps_manifest.json` (Python embed 3.12.8, cricodecs 1.2.0, vgmstream r2168, BtbN LGPL FFmpeg).
- Downloads into `%LOCALAPPDATA%\SonicColorsRecomp\dependencies`; Music tab Install/progress UI; user `tools/bin` still overrides.
- Not bundled in Setup/ZIP (runtime download + license notes in `licenses/MUSIC_DEPS_RUNTIME.txt`). Native clean-Windows E2E still UNVERIFIED.

## 2026-11-20 — Windows vgmstream discovery for Music preview

- Root cause: `SCR_MUSIC_BIN` set only via CRT `_putenv_s` was invisible to `CreateProcess` children; preview error said “not found on PATH” even for AppData/`tools/bin` drop-ins.
- Fix: `SetEnvironmentVariableW`, Windows `.exe`-first name search, `searched` paths in doctor/preview errors, DLL-friendly `PATH` when running host tools.

## 2026-11-20 — Release v0.3.5 (hotfix)

- Windows Music Library: fix `CreateProcess` error 87 / `PREPARE FAILED (rc=127)` (`CREATE_UNICODE_ENVIRONMENT` + NUL std handles). `scr_run_process_test` added.

## 2026-11-20 — Music Library host dependency doctor + setup

- Dependency map: catalog/replacement WAV preview need no host tools; originals need cricodecs+vgmstream; prepare needs cricodecs+ffmpeg.
- `music_asset doctor` JSON report; search `tools/bin` before PATH; `music_deps_setup` for local cricodecs venv.
- Music tab **Check tools**; packages ship `tools/bin/README` + setup scripts. Do not bundle GPL FFmpeg.
- `tools/music_deps_test.sh`; launcher prefers `/usr/bin/python3` over IDE AppImages.

## 2026-11-20 — Cross-platform compatibility audit pass

- Doctor probes ffmpeg/vgmstream by executing them (`ok`/`missing`/`unusable`); `SCR_MUSIC_APP_BIN_ONLY` for clean-env tests.
- `music_deps_setup` prints ready/blocked + next steps; Music UI Check tools shows ready|blocked.
- Ship `libwinpthread-1.dll` next to `tools/music_asset.exe` (Windows DLL search is exe-dir first).
- `package_cross_check` Wine-loads `music_asset.exe`; `SCR_UI_SHOT` smoke accepts save or headless abort.
- Added `docs/CROSS_PLATFORM_COMPATIBILITY.md` (honest PASS/PARTIAL/UNVERIFIED matrix).
- AppImage now ships `tools/music_asset` + `music_asset_pkg` (parity with Windows ZIP).
- `MusicTool_Find` prefers exe dir over cwd; `tools/package_cross_check.sh` covers both packages.

## 2026-11-20 — Fix Windows Music CPK path + cache status

- Root cause (cache message): UI treated missing `current.json` as a hard failure; that file is only written after Prepare with replacements. Original preview/export never needed it.
- Root cause (Windows prepare/preview): `OriginalCpk()` missed portable `exe/game/...` layout; Music UI cache preferred cwd while game used UserDir — Prepare and Play could disagree.
- Shared `MusicPaths_*` for CPK + cache/preview roots; clearer status text; prepare writes `current.json` even for use-original; `scr_music_paths_test`.

## 2026-11-20 — Installer: portable migrate is optional

- Fresh install is the default; portable folder only requested after opt-in migrate.
- Wine tests: `package_windows_installer_test.sh` (fresh /MIGRATE / invalid / Unicode).

## 2026-11-20 — Release v0.3.4 (hotfix)

- Windows primary asset is `SonicColorsRecomp-Setup-v*.exe` (per-user Inno). Install-layout zip retained for in-app updates only.

## 2026-11-20 — Windows installer (per-user Inno Setup)

- Primary Win distro: `package_windows_installer.sh` → Setup.exe under `%LOCALAPPDATA%\Programs\…`.
- `installed.txt` forces `%APPDATA%\SonicColorsRecomp` user data; portable ZIP remains optional.
- Music drop-ins / venv prefer user-data `tools/bin` so they survive updates.
- Setup can import portable data; uninstall asks before deleting AppData.

## 2026-11-20 — Release v0.3.3 (hotfix)

- Hotfix packages: Music Library doctor/setup, `tools/bin` drop-ins, winpthread beside `music_asset.exe`, clean-env dependency tests.

## 2026-11-20 — Release v0.3.2 (hotfix)

- Hotfix packages: Windows auto-update install + Music Library `catalog.json` in redistributables (plus v0.3.1 tab click fix lineage).

## 2026-11-20 — Fix Windows Music Library empty catalog / missing manifest

- Root cause: Windows redistributable omitted `mods/music/catalog.json` (Linux repo runs had it on disk).
- Package `catalog.json` (+ README) in `package_windows_cross.sh`, `package.ps1`, and Linux AppDir.
- `MusicManifest_DefaultDir` prefers exe-adjacent `catalog.json` over empty cwd `mods/music`; copies catalog into user dir when the install is read-only.
- Prepare saves `manifest.toml` before running; clearer errors when no replacements assigned.
- `package_windows_music_check.sh` + `music_manifest_test` packaged-layout coverage.

## 2026-11-20 — Fix Windows auto-update install after download

- Root cause: `apply_update.cmd` wrote `%%ZIP%%` via `fprintf("%s", …)`, so CMD never expanded the zip path and `Expand-Archive` failed silently under `CREATE_NO_WINDOW`.
- Fix: generate `apply_update.ps1` with embedded UTF-8 paths, stage under `downloads/`, wait for PID exit, robocopy install with `.preupdate` exe rollback, log + notepad on failure.
- Shared validation (`update_apply`): size match, zip/AppImage magic, zip must contain `SonicColorsRecomp.exe`, reject `..` entries; AppImage apply backs up before replace.
- `scr_update_apply_test` covers script generation + validation. No GitHub release in this batch.

## 2026-11-20 — Release v0.3.1 (hotfix)

- Hotfix packages for unclickable launcher tabs after boot (`bootFrames` instead of stuck `forceTab`).

## 2026-11-20 — Fix unclickable launcher tabs

- Root cause: boot `forceTab` used `frames < 2`, but `frames` only advanced on install prompt / UI shots, so `ImGuiTabItemFlags_SetSelected` stayed forced on the remembered tab and cancelled mouse selection.
- Fix: dedicated `bootFrames` counter (same pattern as Settings sub-tabs). Linux + Windows builds OK; SCR_UI_SHOT_TAB + live clicks confirmed.

## 2026-11-20 — Release v0.3.0

- Tagged packages: AppImage + Windows zip (updater, launcher QoL, verify-data, RecompLauncher settings, last played, reinstall confirm).

## 2026-11-20 — Reinstall confirm + Copy paths

- Confirm before reinstalling intact game data; Copy next to Open game/user data on Play.

## 2026-11-20 — Last played on Play tab

- `last_played_at` stamped on Play / `--skip-launcher`; shown under game-data status.

## 2026-11-20 — Versioned window titles + RecompLauncher settings

- Launcher/game titles show `g_version`; RecompLauncher gains pause/hints/backup settings + Open diagnostics.

## 2026-11-20 — --verify-data CLI

- Windowless full/quick integrity check with progress lines; AppStream keywords refreshed.

## 2026-11-20 — Clear shader cache

- System → Clear shader cache… (user folder only); package.ps1 TESTING + README sync.

## 2026-11-20 — list-gamepads + shader cache folder

- CLI `--list-gamepads`; System → Open shader cache; diagnostic reports list pad names.

## 2026-11-20 — Maximized restore + release-notes unit test

- `window_maximized` restored on launch; SoftenReleaseBody moved to `release_notes.h` with `scr_release_notes_test`.

## 2026-11-20 — Persist game window size + pause on minimize

- Closing the game writes the last windowed client size to config.ini.
- `pause_on_focus_loss` also pauses when the window is minimized.

## 2026-11-20 — Windows zip Install & relaunch

- Deferred `apply_update.cmd` waits for exit, expands the zip, copies over a writable portable install, relaunches.
- Shared Install & relaunch entry for AppImage + Windows zip.

## 2026-11-20 — AppImage Install & relaunch

- `UpdateCheck_ApplyAppImageAndRelaunch` copies the download over `$APPIMAGE` and respawns; Play/System confirm UI.
- Windows zip packages remain Reveal-only (no in-place replace of a running exe).

## 2026-11-20 — What's new + open downloaded package

- Play banner after version bump (`last_seen_version`); Open AppImage / Reveal package after download.
- Confirm before quitting while a game-file check is running.

## 2026-11-20 — Crash-banner diagnostics + copy paths

- Play crash recovery: Save diagnostic report; System: Copy log / user-data paths.
- Desktop entry Keywords/Comment mention PAL + RecompLauncher.

## 2026-11-20 — Install helpers test

- `scr_install_helpers_test` covers disc extensions + USA/JP unsupported messages; wired into `regression_smoke`.
- `package.ps1` TESTING.txt aligned with cross-pack (formats / RecompLauncher / CLI).

## 2026-11-20 — Nearby disc formats + last ISO

- Nearby/`game/` discovery accepts ISO/RVZ/WIA/WBFS/GCZ/CISO/NFS (not only `.iso`).
- Remembers last successful install path; Play missing-data shows free space.

## 2026-11-20 — Release-notes softener fix + AppStream

- SoftenReleaseBody only strips line-leading markdown (keeps mid-line hyphens).
- `--check-updates` prints notes when newer; AppStream description / URLs refreshed.

## 2026-11-20 — Update notes + diagnostics prune

- Newer-release banner / Settings show softened GitHub release notes.
- Keep newest 20 `diagnostics/scr_diag_*.txt`; TESTING/README CLI sync.

## 2026-11-20 — Richer diagnostics + CLI

- Reports include host/portable, free space, data path, abnormal-exit marker, `.1.log` tail.
- Fixed update-download lines gated on HasResult; CLI `--save-diagnostics`.

## 2026-11-20 — Install free-space check

- `Install_Run` rejects early when the destination volume cannot hold the extract (2× if reinstall).
- Installer dialog shows free space at the install location.

## 2026-11-20 — Previous-crash banner

- Crash/FATAL writes `last_abnormal_exit.txt`; Play shows a banner with Open log folder / Dismiss.
- Crash dialogs mention log rotation (`.1.log` after relaunch). `package_smoke` checks new CLI help flags.

## 2026-11-20 — Wrong-region disc messaging

- USA (SNCE*) / Japan (SNCJ*) discs get explicit “not supported yet” errors on install, verify, and region select.
- Installer / Play missing-data copy names supported PAL SNCP8P vs USA/JP.

## 2026-11-20 — Updater polish

- AppImage downloads get `+x`; `downloads/` keeps the newest 3 packages.
- Play → Open downloads; CLI `--download-update`.

## 2026-11-20 — Log rotation + update package download

- `SonicColorsRecomp.log` rotates to `.1.log`…`.5.log` on each launch.
- Settings / Play: Download update package → `user_data/downloads/` (no auto-install).

## 2026-11-20 — RecompLauncher support

- `recomplauncher.json` (levels 1–3): game check SNCP8P, prepare extract, settings, dumps from Redump.
- CLI `--game` / `--prepare` (progress lines); `RECOMPLAUNCHER=1` skips built-in launcher.
- Packaged into AppDir root and Windows zips; README badge.

## 2026-11-20 — Music Library Clear filters

- One-click reset of search + Category/Variant/Replaced/World (persists cleared state).

## 2026-11-20 — CLI `--check-updates`

- Queries latest GitHub release tag and exits (0 up to date, 2 newer, 1 failed). No download.

## 2026-11-20 — Richer diagnostic reports

- Diagnostics include save backup count, screenshot_keep, and last update-check message.

## 2026-11-20 — Play-tab update availability hint

- Shared GitHub Releases tag check; Play shows a banner + Open Releases when a newer tag exists.

## 2026-11-20 — Screenshot retention

- `[System] screenshot_keep` (default 100) prunes oldest PNGs after F12.

## 2026-11-20 — Config backups folder + save backup count

- System → Open config backups; Save data shows backup count vs keep limit.

## 2026-11-20 — GPU blit timing on FPS overlay

- D3D11 timestamp queries around the present blit; overlay shows `GPU blit ~N ms` when resolved.

## 2026-11-20 — Persist Music Library filters

- `[Music] filter_cat/var/repl/world` remember Category/Variant/Replaced/World combos.

## 2026-11-20 — Win32 audio remaster toast

- XAudio2 `MaybeRemaster` shows the same reconnect/lost toast as Linux after device remove/default change.

## 2026-11-20 — Play portable status + config backup prune

- Play tab shows portable vs user-data path; Quick folders → Open screenshots.
- `config_backups/` keeps the newest 20 after each settings-reset backup.

## 2026-11-20 — Input hint glyphs

- On-screen Jump/Slash/Pause hints draw coloured pad chips + keyboard key glyphs (first bind).

## 2026-11-20 — FPS overlay Present ms + draws/XFB

- Always sample Present wall time; overlay shows smoothed Present ms and draw calls per XFB.

## 2026-11-20 — Save backup on write + retention

- `[System] auto_backup_saves_on_write` — deferred backup after NAND flush (stage clear / menu save).
- `[System] save_backup_keep` — prune oldest `save_backups/` folders (default 20; 0 = unlimited).
- Debounced 2s + 60s cooldown; toast “Save backed up”; launch backups also prune.

## 2026-11-20 — Persist settings sub-tab

- `[System] settings_tab` remembers Video/Input/Audio/System across sessions.

## 2026-11-20 — Video profiles + Play recovery links

- Named video/graphics profiles under `video_profiles/`; Video tab Save/Load.
- Play tab: Open Releases when data missing; Open log + Releases when corrupt.

## 2026-11-20 — `--show-hints` + HiDPI checklist

- CLI `--show-hints` for this-run input prompts; PERFORMANCE.md HiDPI/resize smoke steps.

## 2026-11-20 — Perf overlay detail + input hints

- FPS overlay: guest Hz, RSS MB, audio underruns; `Platform_ProcessRssMb`.
- System → Show input hints (Jump/Slash/Pause pad+key prompts).

## 2026-11-20 — Play-tab quick folders

- Open game data / user data / mods; Copy version on the Play tab.

## 2026-11-20 — Launcher size, richer FPS overlay, update check

- Persist launcher window size; FPS overlay shows ms + approx 1% low.
- System → Check for updates (GitHub Releases latest tag; no download).

## 2026-11-20 — Persist launcher tab

- `[System] launcher_tab` remembers Play/Settings/Mods/Music across launches.

## 2026-11-20 — Hotkey conflict warn + startup timing + Music empty state

- Warn when two host hotkeys share a key; log `startup: guest entry ready in N ms`.
- Music Library empty-catalog guidance bullets.

## 2026-11-20 — Remappable host hotkeys

- `[System] hotkey_settings|screenshot|fullscreen` (F1–F12); System UI combos; Linux/Win handlers.
- Included in input profiles; Escape still closes overlay; Alt+Enter still toggles fullscreen.

## 2026-11-20 — Native checklist + launcher status polish

- Expanded `docs/windows-native-checklist.md` for profiles, FPS overlay, UI scale, backups.
- Launcher Current settings shows UI scale and auto-backup hint.

## 2026-11-20 — UI scale

- `[System] ui_scale` (75–150%) for launcher + overlay; System slider; config_test roundtrip.

## 2026-11-20 — Mod profiles + PERFORMANCE.md

- Named mod enable/order profiles under `user_data/mod_profiles/`; Mods tab Save/Load.
- `docs/PERFORMANCE.md` measurement notes; backlog item 12/15 updated.

## 2026-11-20 — Auto save backup on launch

- `[System] auto_backup_saves_on_launch` + System checkbox; runs `nand_backup` before Play (not for `--nand`).

## 2026-11-20 — `--show-fps` + backlog audit

- CLI `--show-fps` enables the overlay for the current run without editing config.ini.
- `docs/DEVELOPMENT_ROADMAP.md` top-20 improvement backlog (spiral/H7 excluded).

## 2026-11-20 — Input binding profiles

- Save/load controller + keyboard + deadzone profiles under `user_data/input_profiles/`.
- Input settings UI: name, Save, Load combo, open folder; `scr_config_test` roundtrip.

## 2026-11-20 — Focus-loss mute + launcher status

- Pause-on-focus-loss mutes host audio (`AudioOut_SetSuspended`) and stops rumble immediately.
- Launcher Play tab shows current display/audio/controller summary from config.

## 2026-11-20 — Config backup on reset + FPS overlay

- `Config_BackupCurrent` writes `user_data/config_backups/config_YYYYMMDD_HHMMSS.ini` before System → Reset.
- `[System] show_fps_overlay` + in-game corner FPS (host present rate); toast confirms backup filename.
- `scr_config_test` covers show_fps_overlay roundtrip and backup path.

## 2026-11-20 — Trigger deadzone + graphics presets

- `trigger_deadzone` + Input UI; Video graphics presets (Performance/Balanced/Quality).
- Launcher first-run bullets when data missing; README Releases play path + Windows honesty.
- `scr_config_test` extended for trigger roundtrip.

## 2026-11-20 — Continuous improvement (parity + QoL)

- Fresh audit → `docs/WINDOWS_FEATURE_PARITY.md` matrix (FULL/PARTIAL/MISSING/UNVERIFIED/PLATFORM LIMITATION).
- Removed experimental AP1 spiral gates; issue **DEFERRED** in FRAME_RATE / audit / roadmap.
- Stick deadzone L/R in config + Input settings; `scr_config_test` covers roundtrip.
- Launcher home shows build version; `audio_device` docs corrected for Windows WASAPI.
- Validated: linux-clang build, MinGW `out-windows/SonicColorsRecomp.exe`, `regression_smoke` OK.

## 2026-11-20 — 60 FPS compatibility audit (no code fixes)

Wrote `docs/FRAME_RATE_60FPS_COMPATIBILITY_AUDIT.md`: Dolphin wiki + Colors DX
issues A–G classified (WideSpring soft-lock **ALREADY FIXED**; flicker leans
**DOLPHIN-SPECIFIC**). **Issue B CONFIRMED** in recomp: Aquarium Park Act 1
(`stg410`) opening loop — stuck and/or shot into void/death at wait=1. Fix not
AP1 spiral (`stg510`): **DEFERRED indefinitely**. Experimental spiral gates removed
from the tree. Do not resume without an explicit new plan.

---

## 2026-11-20 — Spring soft-lock second RCA (gate audit)

### Why first `--spring-cd-gate` (early-return) was insufficient

- Boot log ≠ in-stage proof the override ran during the bounce.
- Pointer filter was MEM1-only (`>>28 == 0x8`); MEM2 springs would bypass.
- Early-return ≡ native cooldown epilogue, yet soft-lock persisted → either gate
  never engaged, or **repeated `ObjSpringActivate` is not the sole cause**.

### Changes

- Gate now **ORs bit15 into `+0xF0`** then calls original (native `+0x188` path).
- MEM1+MEM2 EA check; `--spring-diag` event log; `ObjSpringLaunch` hook;
  `Perf_GuestFrameIndex()`.
- Default 30/60 unchanged. True-60 fix **not claimed** until diag capture.

### Diag sessions (`spring_diag_guest60.log` / `guest60b.log`)

stg110 guest60c: soft-lock = **WideSpring** (`wact` every frame, `col=act=0`).
Cause: collide→activate has no cooldown. Gate early-returns WideSpring activate for
~0.5s guest time. **Verified:** soft-lock gone with gate. **Launcher:** `frame_rate=60`
now defaults to wait=1 + spring gate (no separate `--guest-60` / `--spring-cd-gate`).

### Dolphin AR (unchanged conclusion)

`008F2D97` / `0090DB0B` = force wait=1 only; same as `--guest-60`.

---

## 2026-11-20 — 60 FPS spring soft-lock (wait-field policy)

### Root cause

`--60fps` / `frame_rate=60` previously set VI wait fields to **1** (true 60 Hz
guest). Float dt from `fn_803E19B0` scales with N, but spring object state at
`CObjSpring+0xE0` / `+0xF0` (`fn_80078C24`, `fn_80078524`) advances once per
guest update. At wait=1 the spring re-arms while Sonic still overlaps →
infinite activation loop. Same class as Dolphin AR 60fps / Ultimate spring bugs.

### Fix

`Perf_WaitFields()`: `frame_rate=60` → **wait=2** (native sim, spring-safe).
Opt-in true guest-60 via `SCR_GUEST_60=1` / `--guest-60` (wait=1, known broken).
Status text: `60/sim30` vs `60/guest`. Docs: `docs/FRAME_RATE.md`.

### Verify

- Build: `linux-clang` link OK after `crash.cpp` includes `perf.h` (C linkage).
- Boot log: `--60fps` → `wait=2`; `--60fps --guest-60` → wait=1 warn.
- Matching decomp untouched. H7 black-screen still deferred.

---

## 2026-11-19 — Ongoing development (M7 + `--help` + exclusive FS + first-launch UX)

- Extracted `Fs_WriteFileAtomic`; NAND `Flush` uses it (C1 behaviour unchanged).
- Added `scr_nand_fs_test` (create / replace / read-only parent / rename-onto-dir).
- CLI `-h` / `--help` prints usage and exits before launcher/log.
- Added `docs/DEVELOPMENT_ROADMAP.md`.
- Config/settings: `exclusive_fullscreen` (Linux exclusive mode; default borderless).
- First-launch / missing-data: install dialogs say Sonic Colors (not Black Knight); launcher shows supported release + Play disabled reason; `--skip-launcher` / empty data fatals mention `scr_install` + `kReleaseNames`; quick-check before boot.
- `tools/package_smoke.sh`: stages AppDir, checks libs/desktop/icon, `--help`, `BKR_UI_SHOT` abort.
- Long-session VRAM: tex/EFB age+hard-cap eviction; hi-res texture LRU; GX log includes efbCopies/hires.
- Win32 window title → “Sonic Colors - Recompiled” (class name unchanged).
- Controller hotplug: pack slots on disconnect; probe already-connected pads at event-loop start; Input settings shows live controller list (`Pad_Count` / `Pad_Name`).
- GameBanana game id **6243** (Sonic Colors; was Black Knight 6511).
- Win32 window/launcher classes renamed to `SonicColorsRecomp` / `SonicColorsRecompLauncher`.
- UI/test env vars prefer `SCR_*` with `BKR_*` fallback (`runtime/env.h`); smoke/layout scripts updated.
- System settings: save folder open / backup / restore latest (`nand_paths` + `nand_backup`); `scr_nand_backup_test`.
- Debug envs (`SLOW_SAMPLE`, `IRQ_STALLS`, `TEST_PAUSE`, `DUMPMEM2`) accept `SCR_*`.
- Host volume: `master_volume` / `speaker_volume` in config + Audio settings (live via `AudioOut_ApplyVolumes`).
- Linux audio device picker (`audio_device`); Windows remains system default.
- System → Diagnostics: show log path + Open log folder (`Log_Path`).
- `scr_config_test`: Audio/Video config load/save roundtrip.
- H8 PART: `tools/music_pipeline_smoke.sh` — isolated TR1 prepare → patched CPK + payload proof (PASS). In-game audibility still open.
- Optional integer scaling (`integer_scale`); `tools/regression_smoke.sh`; desktop Keywords / PrefersNonDefaultGPU.
- F12 screenshot to `screenshots/scr_*.bmp`; System → Open screenshots folder.
- Uncapped host FPS limit (`host_fps_cap`); live Video setting.
- `--version`, `--portable` / `SCR_PORTABLE`; System shows user data path + Open user data folder.
- AppStream metainfo packaged into AppDir (`usr/share/metainfo/`).
- Linux audio hotplug: reopen preferred/default device on SDL remove/add.
- System → Reset settings to defaults (keeps Paths/Mods/Music); README status updated.
- System → Save diagnostic report (`diagnostics/scr_diag_*.txt`).
- F12 user screenshots → full-res PNG (`screenshots/scr_*.png`).
- In-game toasts for F12 + Linux controller hotplug.
- `--list-audio-devices`; Win32 XInput hotplug toast; Linux audio reconnect toast.
- Save restore: pick any backup; diagnostic path copied to clipboard.
- `tools/package_test_linux.sh`; `tools/package.ps1` (Windows share pack).
- Overlay Restart/Quit confirmation; package_smoke checks pack scripts.

Verification: build PASS; `package_smoke` OK.

---

## 2026-11-19 — Stability recovery (Phase 20 black-screen work reverted)

### Goal

Stop black-screen experimentation. Restore the Phase 19 (`72ae9de`) runtime/presentation baseline and treat H7 as a known deferred bug.

### Reverted (black-screen only)

| Ref | What |
|---|---|
| `388ee48` | Phase 20 XFB centre/HUD luminance + world/hud counters |
| `509781e` | EFB-copy `ramHash` / keep-GPU-snapshot “fix” |
| `0f8bc9c` | EFB copy-clear always-clear-depth change |
| `de7a72e` | Expanded BLACK-WORLD dumps / `SCR_GX_NO_DEPTH` probe |
| Uncommitted WIP | Richer latch (`efbC`/`efbD`/frustum/`mtxNan`), PE token `GX_SyncGPU`, guest-60 gate, indexed-XF gather expand + 256KiB lag cap, NaN XF skip |

### Preserved

Music, launcher, NAND C1, input, packaging. Frame-rate: default 60 now wait=2 (spring-safe; see 2026-11-20). Matching decomp untouched.

### Recovery points

- Branch: `backup/pre-stability-recovery-de7a72e` (= `de7a72e`)
- Stash: `WIP black-screen investigation before stability recovery …` (post-`de7a72e` WIP)

### Baseline

`main` → `72ae9de` (Phase 19).

### Stability notes this pass

- No new runtime crash/leak fixes beyond restoring Phase 19 (NAND C1 already present).
- `tools/music_mod_pkg/test_music_mod.py::test_sample_repo_manifest` was failing on assets-only `manifest.toml`; skip when no legacy `[tracks.*]` (Music Library format).

### Verification

| Check | Result |
|---|---|
| `runtime/` vs `72ae9de` | **identical** |
| Build `SonicColorsRecomp` (linux-clang) | **PASS** |
| `scr_music_manifest_test` | **PASS** |
| `music_asset` unit tests | **8/8 PASS** |
| `music_mod` unit tests | **PASS** (1 skipped) |
| `package_linux.sh -S` | **PASS** → `dist/AppDir` (AppRun + `usr/bin/SonicColorsRecomp`) |
| Binary start (no display) | Process starts; launcher falls through without window (expected headless) |
| Manual TR1 / black-screen | **Not** re-run (deferred bug; no BS code path left) |

---

## 2026-11-19 (Phase 19) — Quality audit, critical save fix, release polish

### Inventory

Full severity table: [`docs/QUALITY_AUDIT.md`](QUALITY_AUDIT.md).

### Critical / high fixes

- **NAND Flush**: no longer clears dirty after failed rename/write (`runtime/ios/dev_fs.cpp`).
- **gitignore**: track `mods/music/catalog.json` + README; ignore userdata tracks/manifest.
- **Launcher**: `BKR_UI_SHOT` with no window/D3D aborts instead of starting the game.
- **Music paths**: tool/cache/catalog resolution via cwd + exe parents + `SCR_MUSIC_ASSET` / user dir.
- **Branding**: crash/fatal/install/HTTP/config/user-dir docs → SonicColorsRecomp.
- **Packaging**: `tools/package_linux.sh` + `data/linux/soniccolorsrecomp.{desktop,svg}`.
- **Black-screen RCA aid**: `SCR_GX_XFB_DIAG=1` logs zero-draw XFB presents (no render workaround).

### Still open

- Intermittent black world after stomp (HUD OK) — **DEFERRED** (see stability recovery above); not an active RCA.
- TR1 in-game music replacement audibility confirmation.
- Full-game compatibility matrix beyond TR1.

### Verification this phase

| Check | Result |
|---|---|
| Incremental build (`SonicColorsRecomp`) | **PASS** |
| `scr_music_manifest_test` | **PASS** |
| `music_asset` unit tests | **8/8 PASS** |
| `package_linux.sh -S` | **PASS** → `dist/AppDir` |
| Manual TR1 play | **Not** re-run (efficiency; no gameplay change beyond diagnostics) |

---

## 2026-11-19 (Phase 18) — Sharp resize, WAV export, player panel

### Blurry resize — root cause

ImGui lays out in **logical** pixels (`DisplaySize`) and draws into a framebuffer
of `DisplaySize × DisplayFramebufferScale`. The DXGI/DXVK swapchain was only
resized from coalesced `PIXEL_SIZE_CHANGED` events and could stay at a **stale
pixel size** while the Wayland compositor stretched the previous buffer → soft /
blurry UI after (and during) live resize. Restarting “fixed” it by recreating
the swapchain.

### Rendering fix

- `UiWindow_Pump` always reports current `SDL_GetWindowSizeInPixels` (Linux) /
  client rect (Windows).
- Launcher `SyncSwapchainToWindow` every frame when drawable size ≠ backbuffer,
  and again after ImGui NewFrame using `DisplaySize × FramebufferScale`.
- Screenshot path sets `FramebufferScale = 1` when forcing pixel DisplaySize.

### Original WAV export

- `tools/music_asset export-original` / `export-all`
- Modes: complete (`-i`), expanded loops (`-l N`), smpl (`-i -L`)
- PCM 16/24-bit; atomic publish; refuse overwrite by default
- Launcher: **Export Original as WAV** + export options tree
- TR1 export test: 48 kHz stereo, ~137 s, `lossy_source=true`

### Music Library player

Integrated detail panel: track info, ORIGINAL / REPLACEMENT transport, Compare,
Export, Assign Replacement. Side-by-side when wide; stacked when narrow.

### Verification

| Check | Result |
|---|---|
| Build | PASS |
| Unit tests | 8/8 PASS (incl. export) |
| Shots | `out/ui_shots/music_p18/` (800 / 1280 / 1920) |
| Exportable music assets | 114 (catalog) |
| Interactive Wayland live-resize sharpness | Fixed by per-frame swapchain sync (confirm in session) |

---

## 2026-11-19 (Phase 17) — Music preview clicks + launcher resize

### Preview controls — root cause

Table rows used `ImGuiSelectableFlags_SpanAllColumns` without
`AllowOverlap`. The selectable’s full-width hitbox intercepted pointer events
meant for later-column widgets (and made in-row Preview buttons unusable).

Original Play also ran `std::system(preview-original)` on the UI thread, so a
successful click could freeze the launcher until decode finished.

### Fixes

- Removed in-row Preview buttons; selection-only rows + detail pane controls.
- `SpanAllColumns | AllowOverlap` on table selectables.
- ASCII **Play / Pause / Stop** for Original and Replacement, plus Compare A/B.
- Async original AAX decode (background thread → WAV → SDL preview).
- Transport bar: seek, loop, volume, stop; switching sources stops the previous
  stream; changing selection stops playback.
- Wide layout: side-by-side list | detail. Narrow (`<1000` / short height):
  detail (preview) above the scrollable list.

### Responsive layout — root cause

Music Library used a fixed ~14-line table height and packed `SameLine` filters,
computed pane heights from **initial** `GetContentRegionAvail()` before drawing
the header (so list+detail overflowed / clipped), and had no window minimum
size. Resize itself was wired (`PIXEL_SIZE_CHANGED` → DXGI `ResizeBuffers`);
the breakage was content layout, not missing resize events.

### Fixes

- Flexible remaining-space split; side-by-side vs stacked.
- Wrapping filter bar; compact header.
- Launcher min size **800×560** (`SDL_SetWindowMinimumSize` / `WM_GETMINMAXINFO`).
- `BKR_UI_SIZE=WxH` for layout shots; `tools/music_ui_layout_shots.sh`.

### Verification

| Check | Result |
|---|---|
| Build `SonicColorsRecomp` | PASS |
| Music asset unit tests | PASS (unchanged pipeline) |
| Layout shots 800×600, 1280×720, 1366×768, 1920×1080 | PASS → `out/ui_shots/music/` |
| 2560×1440 | Clamped to ~90% of display usable bounds (expected) |
| High-DPI | `SDL_WINDOW_HIGH_PIXEL_DENSITY` + ImGui framebuffer scale unchanged |
| Preview clickability | Hit-test fixed; decode async; controls visible in detail pane |

Remaining: interactive click automation under Wayland needs a real session
(display); X11 `BKR_UI_SHOT` used for layout screenshots.

---

## 2026-11-19 (Phase 16) — Complete Music Asset Library + original preview

Expanded stage-only music mods into a full soundtrack Music Library.

### Inventory

| Metric | Value |
|---|---|
| Archives with music | 1 (`sonic2010_0.cpk`) |
| AAX total in CPK | 590 |
| Confirmed music (`bgm_*`) | **114** |
| Voice excluded (`ve_*`/`vj_*`) | 239 + 237 |
| FX variants | 36 |
| Categories | stage 46, special 33, boss 11, menu 9, map 8, jingle 7 |

Catalog: `mods/music/catalog.json` via `./tools/music_asset catalog`.

### Implementation

- Resource-based `[assets.*]` manifest (+ legacy `[tracks.*]` migration in prepare).
- Target-specific AAX conversion (1/2/N segments from original template).
- Launcher Music Library: search/filters, per-asset assign/enable/restore,
  **Original** + **Replacement** preview, Compare A/B, Prepare All.
- Original preview: extract AAX from unmodified CPK → vgmstream →
  `userdata/music_preview/` (independent of replacement cache).
- Runtime: `overrides[]` multi-archive registration via `Disc_RegisterHostOverride`
  (SNCP8P still one CPK).

### Tests

```bash
env -i HOME="$HOME" PATH="/usr/bin:/bin" \
  PYTHONPATH="$PWD/tools:$PWD/.venv-music/lib/python3.14/site-packages" \
  /usr/bin/python3.14 -m unittest music_asset_pkg.test_music_asset -v
./out/scr_music_manifest_test
```

Covered: catalog music-only, TR1 main/FX paths, original preview decode,
legacy+resource manifest load, assets save/load/duplicate reject, AAX UTF align,
CPK TOC (existing).

### Still pending user-side

Short TR1 enter for audible CRI/AX confirmation after Phase 15 alignment fix
(unchanged requirement).

---

## 2026-11-19 (Phase 15) — CRI playback diagnosis (AAX UTF alignment)

In-game replacements were still silent after Phase 14 TOC size fixes. Static
tests isolated the failure to **generated AAX container layout**, not CPK I/O.

### Static tests

| Test | Result |
|---|---|
| A — mods disabled / original CPK | PASS (baseline; original music path unchanged) |
| B — original AAX byte-identical round-trip through patcher | PASS (no-op archive; extract identical) |
| C — substitute original `bgm_stg210_fct_wav.aax` into TR1 slot + TOC sizes | PASS (archive/`Cpk` extract byte-identical; CPK at `out/p15/cpk_subst_stg210.cpk`) |
| D — generated diag AAX (pre-fix) | FAIL structurally vs originals (see below) |
| D′ — aligned diag AAX (`data_abs=88`, gap=6) | PASS structural match; cache `userdata/music_mods/f6b81e478f6da1bb/` |

### Root cause (generated AAX)

| Field | Original TR1 / other stages | `Aax.replace_segment` output |
|---|---|---|
| `@UTF` name | AAX | AAX |
| Columns | data VLDATA + lpflg UINT8 | same |
| `data_abs` (8 + data_off) | **88 (8-aligned)** | **82 (misaligned)** |
| Inter-segment VLDATA gap | 2–6 (8-align pad) | **0** |
| ADX | v4 / mode 3 / 48 kHz | same |
| vgmstream | plays | plays |
| Wii CRI | plays | **silence** |

Fix: pack with `utf.Utf.create` + `set_data_alignment(8)` instead of relying on
`replace_segment` alone (`pack_method=utf_data_alignment_8`).

### Instrumentation

- Full SHA-256 proof on CPK payload read (`payload_proof.tsv`).
- `--music-debug`: guest `bgm_*` strings, AX **stream voice peak** (host proxy for
  decode; guest CRI parser symbols are not in `tools/sdk_names.txt` / decompdecomp
  was unreachable this session).

### Not yet proven in this session

Audible TR1 playback after the alignment fix (requires one controlled launch).
Manifest is set to `_diag_tone_48k.wav` for that test. After PASS, switch back to
the user WAV and Prepare again.

### Build / test

```bash
cmake --build --preset linux-clang
env -i HOME="$HOME" PATH="/usr/bin:/bin" \
  PYTHONPATH="$PWD/tools:$PWD/.venv-music/lib/python3.14/site-packages" \
  /usr/bin/python3.14 -m unittest music_asset_pkg.test_music_asset -v
./out/SonicColorsRecomp --music-debug   # then enter TR1
```

---

## 2026-11-19 (Phase 14) — Fix CPK silence + Music Mods GUI

### Root cause of silence

Phase 13 wrote a **shorter** AAX into the original CPK slot and zero-padded the
remainder, but left TOC `FileSize` / `ExtractSize` at the **original** length.
CRI read past the valid `@UTF` container into padding → silence.

Decoded AAX audio was fine (vgmstream peak/RMS non-zero). Manifest under test was
`stg310` (not TR1). `Cry_For_Me.wav` has ~3.9 s leading silence (not the primary
cause). Silent duration-trim of oversized AAX was also unsafe.

### Fixes

1. **CPK patcher** updates TOC `FileSize`/`ExtractSize`; relocates oversized
   payloads to archive end (aligned) and updates `FileOffset`. Never truncates.
2. **WAV→AAX** no longer shrinks duration to fit a slot.
3. **Main AAX only** by default (`--no-fx` / `--with-fx` to opt in).
4. **Runtime proof**: `payload_proof.tsv` + `MusicMod_OnCpkHostRead` logs when the
   disc layer returns the replacement AAX head bytes.
5. **Launcher Music tab**: Prepare Music Mods (async), leading-silence warning,
   AAX/CPK status column, prepare log; auto-prepare on Play unchanged via
   `MusicMod_Init`.

### Diagnostic prepare (TR1 main)

| Item | Value |
|---|---|
| WAV | `mods/music/tracks/_diag_tone_48k.wav` (8 s, 48 kHz, −12 dBFS, no lead silence) |
| Replaced | `sound/Synth/bgm_stg110_rso_wav.aax` only |
| FX | original |
| Cache | `userdata/music_mods/548b397f48d6911b/` |
| TOC size | 432200 (= AAX bytes; was 7394720) |
| Original CPK SHA | `58bbf2be…` unchanged |

### Still required for full sign-off

Enter Tropical Resort Act 1 with the diag tone; confirm CRI playback + log lines
`PROOF: CPK read supplies replacement AAX`. Then swap in the user soundtrack and
Prepare again.

### Tests

```bash
env -i HOME="$HOME" PATH="/usr/bin:/bin" \
  PYTHONPATH="$PWD/tools:$PWD/.venv-music/lib/python3.14/site-packages" \
  /usr/bin/python3.14 -m unittest music_asset_pkg.test_music_asset -v
```

---

## 2026-11-19 (Phase 13) — File-based CPK/AAX music replacement

Replaced the host MixInto / AX-silence overlay with genuine asset replacement.

### Pipeline

1. WAV → 48 kHz PCM (`ffmpeg`) → ADX intro+loop (`cricodecs`) → AAX via segment replace on original template
2. Copy `sonic2010_0.cpk` → `userdata/music_mods/<hash>/`
3. In-place payload patch at TOC `FileOffset` (full CPK rebuild blocked by duplicate file IDs in SNCP8P)
4. `Disc_RegisterHostOverride("sonic2010_0.cpk", patched)` before `Disc_Open`

### TR1 paths replaced

- `sound/Synth/bgm_stg110_rso_wav.aax`
- `sound/Synth/bgm_stg110_rso_fx_wav.aax`

### Proof

| Check | Result |
|---|---|
| Original CPK SHA-256 | `58bbf2be…` unchanged |
| Patched archive | `userdata/music_mods/2965c969c835c923/sonic2010_0.cpk` |
| AAX validates (CriCodecs / vgmstream) | yes (2 segments, 48 kHz) |
| Launch redirect | `disc: host override sonic2010_0.cpk → …` |
| Host overlay | disabled (`MusicMod_MixInto` / AX silence are no-ops) |

### Tools / deps

- `tools/music_asset` + `tools/music_asset_pkg/`
- `.venv-music` + `cricodecs`, system `ffmpeg`

### Build

```bash
ninja -C build/linux-clang SonicColorsRecomp
./tools/music_asset prepare --manifest mods/music/manifest.toml --music-dir mods/music \
  --cpk game/SNCP8P/files/sonic2010_0.cpk --cache userdata/music_mods
```

---

## 2026-11-19 (Phase 12) — Custom music actually replaces stage BGM

Gameplay previously still heard the original soundtrack. Phase 10c’s architecture
was wrong on three points; all were proven with `--music-debug` on TR1.

### Exact failure points

1. **Stage ID** — disc FST `stg*` first-touch never fires (stages live in CPK).
2. **Start gate** — required AX `is_stream` rising edge; TR1 BGM is `is_stream=0`
   looping refill buffers (`span≈0x59f`–`0xfff`, `vol` high).
3. **Stop / silence** — “stream ended” debounce stopped custom audio; silence of
   only `is_stream` left the original theme audible under the host mix.

### Fix

| Piece | Change |
|---|---|
| Stage | `PPC_OVERRIDE(sprintf)` @ `0x80379820` → `MusicMod_OnStageName` from mission/orc paths + result buffer |
| Start | Mapped stage arms pending; start on AX voice activity (not stream-only). `--music-force-stage` still for pipeline tests |
| Stop | Stage clear/change only (no stream-off stop) |
| Suppress | `is_stream` **or** loud looping refill PBs when stream count is 0 |
| Mix | Unchanged once-per-batch; leading near-silence skip for tracks like Cry_For_Me |
| Debug | `--music-debug` counters + `[MUSIC][ax]` voice dumps |

### TR1 integration evidence (`out/music_p12_tr1.log`)

```text
[MUSIC] Application launched — no custom playback
[MUSIC] Current stage: stg110 (act 1, via scripts/%s_mission.lua)
[MUSIC] Original stage BGM identified: bgm_stg110_rso (stage stg110)
[MUSIC] Replacement mapping matched: tracks/stg110_Cry_For_Me__….wav
[MUSIC] Custom playback started
[MUSIC] Custom samples reaching host output (peak=659)
[MUSIC][dbg] … suppressed=668 … mixPeak=27522 …
```

AX dump during TR1 BGM: `stream=0 loop=1 fmt=2 span=59f vol=48d0` (not `is_stream`).

### Build / test

```bash
ninja -C build/linux-clang SonicColorsRecomp
./out/scr_music_manifest_test
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --mute \
  --music-mods mods/music --music-debug --nand userdata \
  --input-script /tmp/scr_gameplay.txt
```

### Files touched

`runtime/audio/music_mod.*`, `music_sprintf_hle.cpp`, `ax.cpp`, `docs/MUSIC_MODDING.md`, `docs/PROGRESS.md`

---

## 2026-11-19 (Phase 10c) — Fix custom music: cue gate + mix quality

### Root causes

| Symptom | Cause |
|---|---|
| Custom WAV at launch / over menus | Rolling MEM scan treated **static** `bgm_stg*` CPK/DOL strings as play events |
| Malformed / distorted playback | `MusicMod_MixInto` ran on the **entire** DSP staging buffer on every partial `PushDSP`, advancing the music cursor repeatedly and re-mixing old frames |

### Fix

- **Trigger**: disc path → `stgNNN` context + AX `is_stream` rising edge (not string scan).
- **Suppress**: unchanged selective silence of AX `is_stream` voices only.
- **Mix**: once per submitted audio batch; soft-clip float→s16; preload WAV when stage context appears.
- **WAV**: skip `JUNK`/`LIST`; WAVEFORMATEXTENSIBLE PCM/float GUIDs.

### Verification

| Claim | Status |
|---|---|
| No playback on manifest load / boot (log line) | Code + short boot log |
| Mix-once-per-batch | Code (`audio_out` linux/win32) |
| PCM decode golden peak (test tone) | `scr_music_manifest_test` |
| Full TR1 hear-test | **Targeted once** after this fix |

---

## 2026-11-19 (Phase 10b) — Music Mods launcher GUI

Integrated custom soundtrack management into the existing ImGui launcher (not a separate app).

### Launcher integration

| Piece | Change |
|---|---|
| Tabs | Launcher: Play / Settings / Mods / **Music**; in-game overlay: Settings / Mods / **Music** |
| UI | `runtime/ui/music_ui.*` — stage table, editor modal, WAV browse/copy, preview, remove confirm |
| Shared API | `runtime/audio/music_manifest.*` used by runtime + GUI |
| Config | `[Music] enabled` / `music_dir` in `config.ini` (already read by `music_mod.cpp`) |
| Preview | Launcher-only SDL3 stream (Linux); stops on tab leave / exit; does not touch AX |

### Layout

`mods/music/manifest.toml` + `mods/music/tracks/*.wav` (sample TR1 tone migrated under `tracks/`).

### Tests / docs

- `out/scr_music_manifest_test` — load/save/import/status/duplicates/unsafe paths
- Extended `tools/music_mod_pkg/test_music_mod.py`
- `docs/MUSIC_MODDING.md` — GUI workflow

### Verification

| Claim | Status |
|---|---|
| Music tab in launcher/overlay | Code wired |
| Manifest GUI↔runtime same file | Code (`MusicManifest_*`) |
| WAV import + validation | Code + automated test |
| Preview isolated from game AX | Code (separate SDL device) |
| TR1 GUI→launch hear custom BGM | **Targeted once after rebuild** |

---

## 2026-11-19 (Phase 10) — Custom stage music (WAV) replacement

Host-side BGM replacement without touching the ISO or extracted assets.

### Architecture (code)

| Layer | Role |
|---|---|
| Guest cues | Stage themes are CRI/Synth cues e.g. `bgm_stg110_rso` (from `sonic2010_0.cpk`) |
| Detection | Rolling MEM1/MEM2 scan for `bgm_stg*` / stop cues (`bgm_sys_*`, `bgm_zmap_*`) each frame |
| Silence | AX `is_stream` voices output silence while custom track active (SFX one-shots unchanged) |
| Playback | WAV decode → mix into `AudioOut_PushDSP` staging (SDL3); loop / fade / volume from manifest |
| Config | `mods/music/manifest.toml`; CLI `./tools/music_mod`; optional `--music-mods <dir>` |

### Deliverables

- Runtime: `runtime/audio/music_mod.*`, `wav_file.*`; hooks in `ax.cpp`, `audio_out`, `perf`/`FrameLoopWait`, `main`
- Sample: `mods/music/manifest.toml` + `tracks/tropical_resort_act1.wav` (test tone for `stg110`)
- CLI + tests: `./tools/music_mod`, `python3 tools/music_mod_pkg/test_music_mod.py`
- Docs: `docs/MUSIC_MODDING.md`

### Verification

| Claim | Status |
|---|---|
| Manifest parse / WAV inspect / stage catalog | Automated (`test_music_mod.py`, `music_mod validate`) |
| Cue IDs for all story acts | Code (CPK string table) |
| Stream silence leaves non-stream SFX | Code (AX `is_stream` gate) |
| TR1 hears custom WAV + SFX | **Not yet verified** (targeted boot→TR1 once; use sample tone) |
| Pause follows AI DMA | Code |

### Next

One targeted TR1 run with music mods (GUI or `--music-mods mods/music`): confirm logs + tone vs original + ring SFX.

---

## 2026-11-19 (Phase 9) — Boost path analysis, black-screen notes, Act 2 deferred

Testing policy: code/instrumentation first; no repeated TR1 playthroughs. Existing Phase 8/9g shots + logs treated as valid evidence.

### A — White Wisp boost (before DashPanel #1)

| Claim | Verification | Evidence |
|---|---|---|
| Capsule open → 3 White Wisps → gauge fill → B tip | Previously verified (unchanged) | Phase 8 shots; `phase9_capsule_open.png` |
| Upright + energy before `DashPanel #1` (~−6618, 283, 4583) | Targeted gameplay (Phase 9g) | `phase9_upright_before_dash.png`, `phase9g_0240`–`0280` |
| `CPluginStateBoost` enter runs on B | Code + instrumentation | `boost:` in `out/phase9_boost7.log` / `phase9_boost8.log`; type `u08=80714ba8` |
| `sn_boost` audio path invoked from enter | Code | `fn_800888CC` → `fn_8020E3CC` with `0x80714bbc` |
| Persistent gauge at plugin `+0x14/+0x18` | **Disproved (code)** | Enter writes SDA scratch float to both; zeros `+0x1C` |
| Clean run-boost + energy drain + terminate | **Not yet verified** | Idle/low-LY scripts held B without forward run; no cyan boost ball / drain curve captured |

**Call graph (code):**
- Vtable `@ 0x8075e0a4` → `fn_800888CC` (enter), `@ 0x8075e0a8` → `fn_80088CB8` (tick).
- Enter: `fn_80033A30` / `fn_80033A44` on player (`r4`); `fn_80033920(player, 0x19)` (component lookup via `player+0x28` → `fn_800260B0`); sets flag on subsystem `+0x8`; plays `sn_boost`.
- Tick: branches on plugin `+0x1C` → `fn_80088D28` (0) / `fn_80088F0C` (1), then `fn_8008926C`.
- State-0 (`fn_80088D28`): looks up component `0x1A`; may write plugin `+0x18` and set `+0x1C=1` (visible via `boost:tick`).

**Instrumentation (ready, no extra play loop):** `--boost-debug` logs `boost:enter` / `boost:tick` with `player`, `st1c`, scratch floats, B, LY. Overrides: `BoostPluginSnBoost` `800888CC`, `BoostPluginTick` `80088CB8`.

**Manual one-shot procedure (do once when convenient):**
1. From glass path, open capsule `#46` ≈(−7299.9, 342, 4583.9); wait for B tip + gauge.
2. Stop short of DashPanel #1; stay upright.
3. Hold stick **forward** (LY ≳ 0.5) + **B**; no A; do not touch dash panels.
4. Expect: cyan boost aura/ball, speed, gauge drain while held, stop when empty. Capture 2–3 shots + `boost:tick` float/state lines.
5. If fail: return to code (player component `0x19` / `fn_80088D28` energy), do not re-farm the opening.

### B — Black-screen (Dest/Iron → Spring)

| Claim | Verification | Evidence |
|---|---|---|
| Manual repro (world black, HUD stays; restart recovers) | Previously verified | Prior manual report |
| Scripted repro | Failed (Phase 8) | `out/phase8_black.log` |
| Root cause | **Not identified** | — |
| Permanent workaround / forced render reset | **Not applied** (by design) | — |

**Code notes (no gameplay this phase):**
- Set names present in `stg110_obj_00.orc` string table: `DestBox`, `IronBox`, `Spring` (DOL: `CObjIronBox`, `CObjSpring`).
- Lower-path Y≈−50 object positions near glass Z≈4583 exist in set floats (e.g. ring-line @ x≈−7779…−7699, y≈−50); exact Dest/Iron instance indices still need a proper SOBJ type decode.
- Host GX path of interest for RCA: `ClearEFB` / EFB copy in `runtime/gx/renderer.cpp` (shader-fail already logs black draws). Next RCA step: count draws + ClearEFB around spring bounce without resetting guest state.

**Limitation:** Efficient scripted stomp→spring not achieved; full exploratory search deferred.

### C — TR1 → Act 2 (`stg120`)

| Claim | Verification | Notes |
|---|---|---|
| `stg120` set data in CPK | Previously verified | `out/cpk_extract/set_dec/stg120_*.orc` |
| Normal progression TR1→stg120 | **Not yet verified** | No useful NAND progress save under `~/.local/share/SonicColorsRecomp`; full Act 1 clear is a long play session — deferred per testing-efficiency rules |

### Regression

- Build OK after adding `BoostPluginTick` override (`linux-clang` → `out/SonicColorsRecomp`).
- Phase 8 timing / Wisp collection evidence unchanged.

### Next (code-first)

1. One manual boost run-forward+B capture with `--boost-debug`, or locate gauge on component `0x19` via code.
2. Black-screen: SOBJ type→instance map for Dest/Iron/Spring; optional draw/ClearEFB counters.
3. Act 2: only after a saved clear or a short end-of-act script — not a fresh opening farm.

---

## 2026-11-19 (Phase 8) — Wisp→boost verification, timing gap, compat matrix

### White Wisp collection (verified)

Normal TR1 glass-walkway route (non-booster), `ReleaseBoxSmall #46`:

| Step | Result | Evidence |
|---|---|---|
| Capsule before hit | Intact red/yellow dome, 3 White Wisps, empty gauge | `out/shots/phase8_capsule_before.png`, `phase8_wisp_0166.png` |
| Interaction | Jump / collide opens capsule | `phase8_wisps_released.png` (0167) |
| Wisps | Three White Wisps release + home to Sonic (auto) | 0167–0127 absorb frames |
| Gauge | Magenta/purple fill appears; circular Color Power slot stays empty (expected for White) | `phase8_gauge_after_collect.png`, `phase8_collect_wisps_b_prompt.png` |
| Tutorial | Native **B** boost tip appears | `phase8_b_prompt.png` |

Input: script logical `B` → host `PAD_B` → WPAD `0x0400` (`--input-debug` in `out/phase8_wisp.log` / `phase8_boost.log`).

```bash
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --mute --60fps \
  --input-debug --input-script /tmp/scr_phase8_wisp.txt --shots 15 --shots-start 1800
```

### Boost (partial)

| Check | Result |
|---|---|
| Wii B reaches game after pickup | **Yes** (WPAD `0x0400`; continuous hold logged as single transition) |
| B tutorial after collection | **Yes** |
| Visible high-speed / aura while B held | **Yes** (e.g. `phase8_speed_fx_during_B.png`, `phase8_boost_aura.png`) |
| Clean upright boost + energy drain curve | **Not conclusive** — `DashPanel #1` (~6618,283,4583) sits just past the capsule and forces blue-ball travel that confounds spin vs boost |
| Related symbols | `CPluginStateBoost` `0x80714ba8`; `obj_pixieget` `0x8071721c`; `sn_boost` `0x80714bbc`; `CObjReleaseBoxSmall` xrefs `0x802d5e04` / `0x802d6ed0` |

Cyan Laser / Yellow Drill: not exercised.

### Black-screen bug

| Item | Status |
|---|---|
| Manual repro (prior) | Stomp Dest/Iron box → spring on **lower** path (Y≈−50); world blacks, HUD stays; restart recovers |
| Scripted repro this phase | **Not reproduced** (`out/phase8_black.log`, `out/shots/phase8blk_*.png`) |
| Root cause | **Not identified** — no permanent workaround applied |
| Likely objects | `DestBox` / `IronBox` + nearby `Spring` under glass walkway in `stg110_obj_00.orc` |

### Frame timing — secondary ~60 Hz limiter

`--perf` now reports **in-wait** vs **gap** (time from `FrameLoopWait` exit → next enter):

| Mode | Guest Hz | VI-wait | Spins | In-wait | Gap |
|---|---:|---:|---:|---:|---:|
| `--frame-rate 0` (in-stage) | ~59.7–60 | **0.00 ms** | **0** | ~5–6 ms | **~10–12 ms** |
| Period | ≈16.7 ms | | | in-wait + gap | |

Interpretation: VI EQ-spin remains fully bypassed. The ~16.7 ms period is filled by work/time **outside** that spin (main-loop update + `FrameLoopWait` post-spin path). Other `VIGetRetraceCount` call sites are OSFatal-style (wait 1–2 fields), not the frame loop. Present still ~0.01 ms. **Do not** strip further waits without proving idle time inside the gap; original 60 Hz pacing remains the correct default. 30 / 60 / uncapped modes unchanged.

Log: `out/phase8_perf_uncapped.log`. Code: `runtime/perf.cpp`.

### Full-game preparation

Created `docs/GAME_COMPATIBILITY.md` with stage inventory (`stg110`–`stg160`, `stg190`, `stg210`/`220`, later DOL IDs, Game Land `stgA10`+), Wisp/menu/save rows, and TR1 statuses. Only TR1 Act 1 exercised beyond boot/menus.

### Regression

- Build OK (`linux-clang` → `out/SonicColorsRecomp`).
- Boot → TR1 → movement / rings / HUD / audio path exercised in scripted runs.
- `--60fps` and `--frame-rate 0` still functional; default 30 not re-broken.

### Next milestone

1. Clean boost drain proof **before** `DashPanel #1` (hold B, no A, stop short of dash panels).  
2. RCA black-screen on lower-path box→spring (manual capture + GX/EFB diagnostics).  
3. Progress TR1 → `stg120` via normal play; expand compatibility matrix.

---

## 2026-11-19 (Phase 7) — White Wisp location + true VI-wait bypass

### White Wisp (Priority A — located)

Tropical Resort Act 1 (`stg110`) **does** contain White Wisp pickups.

| Field | Value |
|---|---|
| Stage | Tropical Resort Act 1 (`stg110`) |
| Object | `ReleaseBoxSmall` in `set/stg110_obj_00.orc` (CRILAYLA → BINA/SOBJ) |
| First main-path capsule | Object index **#46**, world ≈ **(-7299.9, 342.0, 4583.9)** |
| Landmark | Glass walkway **before** the WELCOME arch; ~500 units past first `PointMarker` (-7797.7, 342.6, 4583.9) |
| Appearance | Red/yellow glass capsule with **three White Wisps** inside |
| Access | Run forward from spawn along the ring line; jump into the capsule (forced dash/booster paths can skip collision) |
| Expected gauge | Capsule should fill the boost gauge; empty circular Wisp slot is normal for White (boost energy, not a Color Power) |
| Activation | **Hold** Wii **B** (Nunchuk) / script logical `B` → WPAD `0x0400`. Config: `wii_b = X` maps physical X → Wii B for manual play |

Also present: 11× `ReleaseBoxSmall` + 1× `ReleaseBoxBig` in `stg110_obj_00.orc`. `MultiBoostBox` / `BoostBox` appear in Game Land stages (`stgA10`, `stgF*`, …), not TR1. Colored `cmn_obj_rbox_pixy_*` models exist for Laser/Drill/etc.; White uses standard `cmn_obj_rboxS_SD`.

**Evidence:** `out/shots/phase7_wisp_0029.png` (capsule on glass path), `out/shots/phase7c_0045.png` (native **B** boost tutorial prompt after that area), `out/cpk_extract/set_dec/stg110_obj_00.orc`.

### White Wisp collection / boost (Priority B–C — superseded by Phase 8)

| Check | Result |
|---|---|
| Capsule rendered in gameplay | **Yes** (shot 0029) |
| Scripted path consistently collides | **Yes** in Phase 8 (jump into #46 on glass path) |
| Gauge fill after pickup | **Yes** (Phase 8) |
| Boost state (speed/FX/audio/drain) | **Partial** — see Phase 8 (DashPanel confounds clean drain proof) |
| Related symbols | `CPluginStateBoost` @ string `0x80714ba8`; `obj_pixieget` @ `0x8071721c`; `sn_boost` refs `0x80088b00`+; `CObjReleaseBoxSmallInfo` |

OSReport filter logs lines containing pixie/wisp/boost/phantom (`runtime/kernel/hle_os.cpp`).

```bash
# Reproduce: boot to TR1, approach glass path before WELCOME, jump into capsule, hold B
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --60fps \
  --input-debug --input-script /tmp/scr_phase7_wisp3.txt --shots 45 --shots-start 550
```

### Uncapped mode (Priority D)

**VI EQ-spin is genuinely bypassed** when `--frame-rate 0`:

- `FrameLoopWait` sets a thread-local flag; `VIGetRetraceCount` returns `0x7FFFFFFF` during that wait so the `blt` spin exits immediately (`runtime/perf.cpp`, `runtime/kernel/hle_os.cpp`).
- Float frame delta still published as **1 field** via `fn_803E19B0(1)` so sim dt stays defined (fast-forward at fixed 1/60s steps if guest ever exceeds 60 Hz).
- `--60fps` / default 30 unchanged (still real VI waits).

Measured (scale=3, same boot→TR1 move script, `--perf`):

| Mode | Guest updates/s | VI-wait | Spins/guest | XFB/s | Present/s | Avg guest frame |
|---|---:|---:|---:|---:|---:|---:|
| Default 30 | ~29.9 | ~9.8 ms | ~6500 | ~30 | ~30 | ~25–31 ms |
| `--60fps` | ~59.6 | ~11 ms | ~183 | ~60 | ~60 | ~7–15 ms |
| `--frame-rate 0` | ~59.7 | **0.00 ms** | **0** | ~60 | ~60 | ~7–15 ms |

**Interpretation:** VI blocking is gone, but guest∶XFB∶present remain ~60∶60∶60. Another limiter (likely outside `FrameLoopWait` — scheduler/audio/other VI users, or simply guest work + present coupling) still holds the loop near 60 Hz on this host. Not GPU-bound (present ~0.01 ms). True “hundreds of Hz” uncapped needs that secondary limiter identified; do not treat 60 Hz guest as proof of remaining VI wait.

```bash
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --perf --frame-rate 0
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --perf --60fps
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --perf
```

Logs: `out/phase7_perf_30.log`, `out/phase7_perf_60.log`, `out/phase7_perf_uncapped3.log`.

### Cyan / Yellow

Not exercised. TR1 has `EventLaserCancelCollision` / phantom-related collisions (Laser later in act per guides). Yellow Drill is later worlds. `MultiPhantomBox` not in TR1 sets.

### Regression

- Boot / TR1 / movement / rings / pause path unchanged in scripted runs.
- `--60fps` still shows non-zero VI-wait (~15 ms, ~185 spins).
- Default 30 still ~30 Hz.

### Next milestone

1. **Reliable White Wisp collision** on the glass-path capsule (avoid booster skip) → confirm gauge fill → hold-B boost (speed/FX/audio/drain).  
2. Identify the **post-VI ~60 Hz limiter** if higher uncapped rates are required.  
3. Cyan Laser when a TR1/TR2 spawn is deliberately routed.  
4. HOME RSO still deferred.

---

## 2026-11-19 (Phase 6) — Stage performance (true 60 FPS) + Wisp/boost probe

### Bottleneck (measured with `--perf`)

Four rates instrumented separately (`runtime/perf.cpp`, `--perf`):

| Rate | Source |
|---|---|
| Guest simulation | `FrameLoopWait` (`fn_800126EC`) enter/exit |
| VI | `g_viFieldCount` |
| Host XFB / present | EFB→XFB copy + `Video_Present` |
| GX sync wait | `GX_SyncGPU` block time |

**Root cause:** the game caches the VI wait interval after the first calc (`obj+0xC`). Our `FrameRateWait` patch at `80012774` only ran on recalc, so in-stage stayed on wait≈2 (or a stale wait≈1) even with `--60fps` / uncapped. Guest∶XFB∶present stayed **1∶1∶1**. Present itself is ~0.01 ms; GX-sync is ~0 in stage. Not a GPU/Present limiter.

**Fix:** every `FrameLoopWait` call republishes the configured interval via `Write32(obj+8)` + `ppc::fn_803E19B0` (`runtime/perf.cpp`). Default 30 still wait 2; `--60fps` wait 1.

### Performance table (scale=1, TR1 late / in-stage)

| Mode | Guest sim | VI rate | Host present | Notes |
|---|---:|---:|---:|---|
| Default (`frame_rate=30`) | ~30 Hz | ~60 Hz | ~30 Hz | Accurate original pacing (menus also ~30 now) |
| `--60fps` | ~60 Hz | ~60 Hz | **~60 Hz** | **Real 60 FPS achieved** (also verified at scale=3) |
| `--frame-rate 0` | ~60 Hz | ~60 Hz | ~60 Hz | Superseded by Phase 7: VI EQ-spin bypassed (0 ms wait); guest still ~60 Hz from a secondary limiter |

Present time ≪ 0.1 ms; stage guest work sits outside the VI spin and clears 60 Hz on this host (RTX 3080 + Ryzen).

### Wisp / boost

- DOL strings confirm `CPluginStateBoost`, `sn_boost`, `AIRBOOST`, `pixy_*`, `obj_laser` / `CPosturePhantomLaser` / `CPosturePhantomDrill`.
- Scripted TR1 run with repeated host **B** → WPAD **B** (`0x0400`) verified in `out/phase6_boost.log`.
- Boost gauge stayed empty; no White Wisp pickup on the scripted path → boost correctly unavailable (not a mapping failure).
- Cyan Laser / Yellow Drill: assets present in DOL; **not** exercised in TR1 this phase.
- Next: locate White Wisp capsules in TR1 (or a known early stage) and confirm gauge fill → boost state.

### Regression

- Build OK; TR1 playable at 30 and 60.
- Pause still works (Phase 5).
- Evidence: `out/phase6_perf_*.log`, `out/phase6_boost.log`, `out/shots/phase6_60fps_tr1_*.png`

```bash
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --perf --60fps
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --perf   # default 30
```

### Next milestone

1. White Wisp collection → boost activation in normal gameplay.  
2. Optional: true uncapped (skip VI EQ-spin without breaking guest VI counters).  
3. Cyan Laser / Yellow Drill when a legitimate stage spawn is available.  
4. HOME RSO (`hbm_moduleD.rso` + MEM2 dump).

---

## 2026-11-19 (Phase 5) — Frame pacing, pause, DPD, Wisps/boost status

### Frame rate

**Timing architecture (SNCP8P):** fixed VI-retrace pacing in `fn_800126EC` (`80012774`). Steady-state was `addi r0,2` (wait 2 fields ≈ 30 Hz on 60 Hz VI). Catch-up path keeps wait 1. Interval is stored at frame-object `+0x8` and published through `fn_803E19B0` → SDA global read by `fn_803E19E4` in the VI spin.

**Config (default remains original 30):**
| Value | Meaning |
|---|---|
| `frame_rate = 30` (default) | Wait 2 VI fields |
| `frame_rate = 60` / `--60fps` | **Superseded 2026-11-20:** wait=2 (spring-safe). Wait=1 only with `--guest-60`. |
| `frame_rate = 0` / `--frame-rate 0` | Wait 0 (uncapped VI spin) |

Patch: `FrameRateWait` in `tools/recomp.py` + `tools/game_addrs.txt` (`code 80012774`); publishes via `fn_803E19B0`. Status overlay: `status: N fps (target 30|60|uncapped), VI …`.

**Measurements (Tropical Resort Act 1):**
| Mode | Menus / boot | In-stage present rate |
|---|---|---|
| target 30 | ~60 fps | ~30 fps |
| target 60 (`--60fps`) | ~60 fps | ~30 fps |
| uncapped (`--frame-rate 0`), scale 1 | ~60 fps | ~30 fps |

In-stage stays ~30 fps even when uncapped at `scale=1` → host performance ceiling for the recompiled stage loop (not only the VI wait). Menus already clear 60. **True 60 Hz simulation/render in-stage is not achieved yet**; the wait option is wired and safe (does not double sim). No separate render-thread interpolation yet.

### Pause and HOME

- **In-game pause:** WPAD **PLUS** / host **START** opens CONTINUE / RESTART / EXIT. Background blur + HUD retained. Resume via CONTINUE works. Evidence: `out/shots/phase5_pause_menu_tr1.png`, `phase5_pause_resumed_tr1.png`; log `out/phase5_pause.log` (PLUS transitions under `--input-debug`).
- **HOME menu / `hbm_moduleD.rso`:** still deferred. Needs MEM2 dump after OSLink (`SCR_DUMPMEM2` / `tools/rso.py`), then optional static recomp. Host Back+Start still synthesises HOME button; RSO UI not linked.

### DPD / pointer / motion

- **`WPADControlDpd` `803A1AE0`:** HLE override; enable/disable logged; completes callback.
- **IR:** `Motion_FillStatus` only emits sensor-bar dots when `WPAD_DpdEnabled(chan)`; no fabricated pointer when DPD off. Mouse / right stick aim when enabled.
- **`WPADIsDpdEnabled`:** not in SNCP8P SEL exports; address unproven → remains `PPC_OVERRIDE_TODO` (body ready).
- Motion (accel / nunchuk) unchanged from prior HLE; no new camera overrides.

### Wisps and boost

- HUD boost gauge + 5 Wisp slots render in TR1; gauge can show a purple charge sliver.
- Scripted **B** during TR1 did not demonstrate a full boost burst (likely needs White Wisp / more gauge — not a missing HLE stub identified yet).
- Cyan Laser / Yellow Drill: not verified; no game-specific runtime stubs added (original DOL logic already present).
- Priority next: gather White Wisps in TR1 and confirm boost activation, then Cyan.

### Build and regression

- Builds: `./scripts/cmake.sh --build build/linux-clang`
- TR1 still playable (move, rings, score, timer, audio, pause).
- Logs: `out/phase5_60fps.log`, `phase5_60_scale1.log`, `phase5_uncapped.log`, `phase5_pause.log`
- Shots: `out/shots/phase5_*.png`

```bash
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --verbose
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --60fps
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --frame-rate 0 --scale 1
```

### Next milestone

1. In-stage performance (why present rate caps ~30 even uncapped) so optional 60 Hz is meaningful.  
2. Verify boost after White Wisp pickup; then Cyan Laser.  
3. HOME RSO when a MEM2 dump is available.  
4. Avoid START-mash tip UI softlocks noted in Phase 4.

---

## 2026-11-19 (Phase 4) — First playable level (Tropical Resort Act 1)

### Input (START / PLUS)

- Title **PRESS START** expects GC `PAD_BUTTON_START` (`0x1000`) and/or WPAD **PLUS** (`0x0010`).
- Mappings were already correct in `pad_hle.cpp` / `motion.cpp` (`PAD_START` → both). Phase 3 scripts only sent **A**.
- Verified under `--input-debug`: host `START`, wii `PLUS`, pad `START` fire together; A/B unchanged.
- Stick (`LY`) drives movement via Nunchuk axes in `Motion_FillStatus` and GC stick in `PADRead`.

### Save system

Already implemented via IOS `/dev/fs` → host directory (`runtime/ios/dev_fs.cpp`).

| Guest path | Host |
|---|---|
| `/title/00010000/534e4350/data/` | `<nand>/title/00010000/534e4350/data/` |

Files created by the game: `system.sav`, `game_0.sav`…`game_5.sav`, `banner.bin` (write to `/tmp/` then rename).

Default NAND root is now **`userdata/`** (repo layout when exe is in `out/`); override with `--nand`. Legacy `out/nand` still used if it exists and `userdata/` does not.

Persistence verified across relaunch (existing saves reused; no broken validation).

### Stage loading / gameplay

Normal flow after Start reached **Tropical Resort Act 1**:

1. Wisp loading icon  
2. “ACT 1 / Tropical Resort” card  
3. Stage geometry + HUD (lives, rings, timer, score, boost, red-star slots)  
4. Sonic rendered; timer running  
5. Stick movement + ring collection (rings `0→7`, score `1700` at ~1:16)

No extra DOL overlays required for this stage. DVD/ISFS loads succeeded; GX shader count ~307 in stage. Host present rate ~30 fps in-stage with default `frame_rate=30` (original); boot/UI often nearer 60 VI.

### Evidence

- `out/shots/stage_tropical_resort_act1_loading.png`
- `out/shots/stage_tropical_resort_act1.png`
- `out/shots/gameplay_tr1_start.png`
- `out/shots/gameplay_tr1_moved_rings.png`
- Logs: `out/phase4_start.log`, `out/phase4_gameplay.log`, `out/phase4_persist.log`

```bash
cd /home/volt/Decomp/SonicColorsRecomp
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --verbose
# optional: --nand userdata --input-debug --input-script …
```

Furthest verified: **playable Tropical Resort Act 1** (move + collect rings).

### Next milestone

Improve in-stage feel / completeness: optional 60 fps config, pause/HOME (RSO still deferred), camera/DPD TODOs, boost/Wisps, further acts, any remaining softlocks in empty tip UI boxes when Start is mashed.

---

## 2026-11-19 (Phase 3) — Title screen reached

### Input investigation

Controller “Current Setting” UI shows a **GameCube** pad; the game uses **both** paths:

| API | Address | Role |
|---|---|---|
| WPAD / KPAD (existing HLE) | `803A****` / `KPADReadCore 803B7F70` | Wii Remote + Nunchuk; still used for boot + menus |
| `PADRead` | `80357660` | GC `PADStatus[4]`; called from pad-manager vtable `803C02CC` (data xref `8079F684`) |
| `SIGetType` | `8038AAA0` | PAD type probe (`fn_80357B20`); SI MMIO previously always “no response” |

No `PADRead`/`PADInit` names in decomp symbols — IDs from SIGetType call graph + `PADStatus.err` at `+0xA` (−1/−2) in `803C02CC`.

**Root cause:** SI HLE reported no GC devices, so `PADRead` never delivered buttons while the menu’s current setting was GC. WPAD A alone was insufficient for reliable confirm; empty-input runs can still timeout past some screens, but scripted A via **both** WPAD and PAD advances cleanly (skips intro → title).

**Not** an SDL3 south-button mapping bug: host `PAD_A` → WPAD `0x0800` and GC `0x0100` both fire under `--input-debug`.

### Implementations

- `runtime/input/pad_hle.cpp` — `PPC_OVERRIDE(PADRead)` + `SIGetType` (chan0 = `SI_GC_CONTROLLER 0x09000000`); feeds `Gamepad_Poll`
- `runtime/input/input_debug.cpp` + `--input-debug` — transition logs for host / WPAD / PAD button masks
- `tools/game_addrs.txt` — `PADRead`, `SIGetType`; regenerates `game_addrs.inc` + recomp trampolines
- WPAD/KPAD HLE unchanged and still active

### Testing

```bash
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --verbose --mute \
  --input-debug --input-script /tmp/scr_title.txt --shots 90 --shots-start 200
```

- Navigation/confirm: A reaches game (`host A` + `wii A` + `pad A` in `out/phase3_title.log`)
- **Title screen renders:** `SONIC COLOURS` logo, Wisps, Sonic, **PRESS START**, `© SEGA`
- Audio ~60 fps / VI stable; GX ~94 shaders on title; no new fatal warnings (WC24 ENOENT unchanged)
- Title still waits for **Start** (`+` / GC Start); script used A only

### Evidence

- `out/shots/title_screen.png` / `title_screen_press_start.png`
- `out/phase3_title.log` — `PAD: HLE read active`, dual-path A transitions
- Furthest verified: **title attract (PRESS START)** after normal boot → controller setting → (skippable) intro

### Next milestone

Press **Start** on the title screen → save / main menu → load first stage. Likely blockers: Start/Plus mapping under the selected pad type, save/NAND profile, stage DVD reads, any remaining WPAD DPD TODOs for pointer UI.

---

## 2026-11-19 (Phase 2) — First native boot verified

### Build

- `perl-json` was already installed; full `linux-clang` link succeeded after fixing `SCR_MODS_TEST_DATA` in `tools/mods_test/main.cpp` and regenerating vkd3d ExternalProject stamps.
- **Executable:** `out/SonicColorsRecomp` — ELF 64-bit LSB pie, x86-64, ~273 MiB, debug info.
- Runtime libs beside exe: `libSDL3.so.0`, `libdxvk_d3d11.so.0`, `libdxvk_dxgi.so.0` (no unresolved `ldd` deps).
- `ppcrecomp` + runtime + installer all link.

### WPAD

Identified from SEL + KPAD→WPAD call graph (not BKR addresses):

| Symbol | Address | Evidence |
|---|---|---|
| `WPADInit` | `803A0060` | Sole KPAD caller; init-flag + setup |
| `WPADGetStatus` | `803A0110` | KPAD compares result to `3` (SETUP) |
| `WPADGetAccGravityUnit` | `803A1220` | KPAD `(chan,0,&acc)` after Read |
| `WPADSetSamplingCallback` | `803A1480` | Between Probe and SetConnect |
| `WPADGetDataFormat` | `803A1600` | KPAD stores into `status+0x40` after Read |
| `WPADSetDataFormat` | `803A1650` | Follows GetDataFormat |
| `WPADRead` | `803A1D80` | KPAD `(chan, status*)` then memcpy body |
| `KPADReadCore` | `803B7F70` | `fn_803B7F70`; GetStatus/Probe poll loop |

SEL-confirmed overrides (unchanged): Probe, Disconnect, Connect/Extension callbacks, motor/speaker, stream, radio.

**Still `PPC_OVERRIDE_TODO`:** `WPADIsDpdEnabled`, `WPADControlDpd`, `WPADControlExtension` (addresses not yet proven).

Input backend: existing BKR SDL3 gamepad → WPAD/KPAD HLE. Controller 0 connects at boot (`data format 4`).

### First launch (verified)

```bash
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --verbose --mute
```

Furthest **verified** milestone: **interactive pre-title menu UI** (controller “Current Setting” screen), after:

1. Native process start  
2. Entry `0x80004050`  
3. Full RVL OS / IOS / NAND / DVD init (OSReport banners)  
4. Engine heaps + NW4R G3D/EF  
5. GX display (60 fps, shaders, textures) + AX/DSP audio HLE  
6. Wii safety warning → SEGA logo → controller config menu  

Screenshots: `out/shots/shot_0001.png` (safety), `shot_0005.png` (SEGA), `shot_0010.png` (controller menu).

Not yet verified: title-screen confirm, menu navigation with input, level load, gameplay.

Non-fatal noise: WiiConnect24 `/dev/net/kd/*` ENOENT (expected without network IOS).

### RSO (`hbm_moduleD.rso`)

- HOME Button Menu module (`nw4hbm` / `homebutton::*`); ~882 KiB; 7137 export-table entries (mostly DWARF).
- DOL strings reference `hbm_module.rso` / `/hbm.arc`.
- Decomp exposes `RSOStaticLocateObject`; not required for the boot path observed so far (safety → SEGA → controller menu without linking it).
- **Approach:** keep optional; recompile from MEM2 dump when HOME menu is needed (same as BKR `hbm_part.rso`).

### Next concrete task

Drive past the controller-confirm prompt into the title screen / opening:

1. Ensure Classic/GCN pad HLE or WPAD buttons map so “CONFIRM (A)” advances (`runtime/input/gamepad.cpp`, `wpad_hle.cpp`, possibly PAD SI path).
2. Optionally identify the three remaining WPAD TODOs.
3. Re-test with `--input-script` / manual pad; capture title-screen shot.

```bash
cd /home/volt/Decomp/SonicColorsRecomp
./scripts/cmake.sh --build --preset linux-clang -j$(nproc)
./out/SonicColorsRecomp --data game/SNCP8P --skip-launcher --nobox --verbose
```

---

## 2026-11-19 — Milestone 1–3 (prior session)

- Project established; BlackKnightRecomp foundation; DOL extracted/SHA-1 verified.
- 38,506 functions → 313 C++ TUs; DolRecomp 0 unknown opcodes.
- Full exe link was blocked on `perl-json` (resolved this session).
