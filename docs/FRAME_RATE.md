# Frame rate — Sonic Colors Recomp

Guest VI wait fields and derived `dt` (`fn_803E19B0` → SDA `0x808F2D98` / `lbl_808F2D98`).

| Config | Wait fields | Simulation rate | Presentation | Notes |
|--------|-------------|-----------------|--------------|-------|
| `frame_rate=30` | 2 | 30 Hz | ~1∶1 with sim | Original pacing |
| `frame_rate=60` / `--60fps` | 1 | 60 Hz | ~1∶1 with sim | Spring cooldown gate on by default |
| `--guest-60` / `SCR_GUEST_60=1` | 1 | 60 Hz | ~1∶1 with sim | Forces wait=1 even if `frame_rate` is 30 |
| `frame_rate=0` (Unlocked) | 1 published, VI waits skipped | **One step per host frame**, dt = measured frame time | 1∶1 with sim, paced to `host_fps_cap` or display refresh | Experimental. Spring gate on |
| `frame_rate=0` + `SCR_UNLOCKED_LEGACY=1` | 0 (VI waits skipped) | **60 Hz fixed** | Latest-frame re-Present at display refresh | Old uncapped mode; decoupled-present experiments force it |

`SCR_SPRING_CD_GATE=0` disables the WideSpring activate hold.

CLI: `--vsync` / `--no-vsync` override config for one run.

## Metrics (read carefully)

| Metric | What it measures |
|--------|------------------|
| `simulation_hz` | Guest `FrameLoopWait` / simulation steps per second |
| `unique_xfb` | Unique guest XFB copies (new game images from EFB→XFB) |
| `unique_frames_presented` | First Present of each new XFB (never counts re-Presents) |
| `present_calls` | Host `IDXGISwapChain::Present` invocations (may re-show the **same** XFB) |
| `guest_vi_hz` | Emulated Wii VI field rate (~60 Hz NTSC) |
| `display_refresh_hz` | Physical monitor mode from the OS (`Window_DisplayRefreshHz`) |
| `vsync` | `Present(1)` vs `Present(0[, ALLOW_TEARING])` |

**`present_calls` is not unique game FPS.** On a 120 Hz panel with 60 Hz `unique_xfb`, ~120 `present_calls` means each image may occupy two refreshes — not 120 distinct rendered game frames.

**`unique_frames_presented` ≈ `unique_xfb` today** (each XFB Present is immediate). Re-Presents from `Renderer_RepeatLastXfb` inflate `present_calls` only.

Actual panel refreshes are not counted separately (compositor feedback is unavailable / unreliable across Wayland + DXGI/vkd3d). We report `display_refresh_hz` from the OS mode instead of inventing a “displayed FPS.”

## Semantics of `lbl_808F2D98` (SDA float dt)

From the SNCP8P decomp (`fn_803E19B0` / `fn_800115BC`):

- Integer wait fields `N` are stored at SDA `0x808F2D94`.
- Float `dt = N / 60` (seconds per guest step) at `0x808F2D98`.
- Many guest systems still advance **once per loop iteration**; wall-clock dt alone does not make the engine frame-rate independent.

## Pipeline (why unique XFB stays ~60 Hz)

```
Guest VI (~60 Hz)
    → FrameLoopWait (pace / skip VI barriers when uncapped)
    → guest update + draw (fn_800115BC → fn_80014AA8 → fn_80014BD0)
    → GX FIFO consume (not retained for replay)
    → EFB → XFB copy (BP 0x52)     ← unique_xfb++
    → Host Present                   ← unique_frames_presented++ (first time)
PaceUncappedHost (uncapped, VSync off)
    → re-Present same XFB at display_refresh_hz   ← present_calls only
```

| Stage | Behaviour |
|-------|-----------|
| VI / `FrameLoopWait` | Uncapped skips VI EQ/flush/retrace but **holds sim to 60 Hz** with `dt=1/60` |
| Guest update | One update+draw dispatch per wait — no separate render-only entry |
| GX | FIFO is consumed on the GPU thread; no safe retained stream to replay |
| XFB | One unique copy per guest EFB copy; host blit cannot invent new game images |
| Prior VI-bypass without 60 Hz pace | Sim ran at Present rate → **accelerated gameplay**; pacing must stay |

VI bypasses, fixed `dt`, and the sim/present split are **necessary** for correct wall-clock gameplay and audio. Removing them without a new architecture reintroduces speedup or re-locks presentation to VI.

## Unlocked mode (`--frame-rate 0`) — variable timestep (2026-12-18)

The default for `frame_rate = 0`. The guest runs one update + one picture per host frame
and is told how long that frame took, so unique game frames rise above 60.

```
each FrameLoopWait (unlocked):
  publish wait=1 (obj+8, SDA 0x808F2D94) and skip VI EQ / flush / retrace waits
  PaceUnlocked: hold to the target rate below (guest OSSleepTicks, then a short host wait)
  dt = wall time since the previous loop, clamped to [1/500, 1/30] s
  write SDA 0x808F2D90 (dt divisor, 60.0 natively) = 1/dt
  → next MainFrameUpdate (fn_800115BC) runs E19B0(obj+8=1) → lbl_808F2D98 = dt
```

Pacing target (`UnlockedTargetHz`), never above 480 Hz so no step is shorter than the
1/500 s dt floor (a faster loop would run the game fast):

| VSync | Target |
|-------|--------|
| off | `host_fps_cap`, else display refresh, else 120 Hz if the refresh rate is unknown |
| on | `host_fps_cap` if below the refresh rate; otherwise 1.1 × refresh (480 if unknown). `Present(1)` paces, and the software pacer only guards a swapchain that does not block. Pacing both at the refresh rate drifted against the real refreshes (Windows rounds 59.94 Hz to 59) and skipped one now and then |

The pacing wait sleeps in the guest's own `OSSleepTicks` (`fn_80344200`) for all but its
last 0.5 ms, then a host wait finishes the deadline. The locked modes block the main thread
in `VIWaitNextRetrace` / `VIFlushAndWait` for part of every frame, and the lower-priority
guest threads (CRI Sofdec movie decode, ADX, CRI file system) run then. The unlocked
`FrameLoopWait` skips those waits, so a host-only sleep kept the main thread RUNNING and
those threads only ran when it blocked on the GX thread. Sofdec cutscenes (`movie/ev*.sfd`)
froze and stuttered at 240 FPS while the frame counter held steady. With the guest sleep
they play smoothly (user run, 2026-12-20). `SCR_UNLOCKED_GUEST_SLEEP=0` restores the
host-only wait.

`SCR_CUTSCENE_DIAG=1` logs, once a second, `cutscene-diag:` (steps, dt, VI fields, XFBs,
pacing wait, time a guest thread sat READY during it, guest sleeps and how late they woke,
hitches, `.sfd` KiB/s) and `cutscene-threads:` (run ms/s per guest thread with priority).
`cutscene-hitch:` lines report host frames over `SCR_CUTSCENE_DIAG_HITCH_MS` (25).

The refresh rate is cached by the window thread (re-read on move, resize, display-mode
change), not queried per frame. In game overrides, `Perf_CurrentGuestDt()` is the running
step's dt; `Perf_LastGuestDt()` is the previous step's.

Renderer caches age in wall time, not frames: GPU textures and EFB copies unused for 10 s
(HD replacements 20 s) are released, checked about once a second. A frame count (600)
was 10 s at 60 FPS but 2.5 s at 240.

Why the divisor: `fn_803E19B0` computes `dt = wait / lbl_808F2D90`, and `lbl_808F2D90`
is read nowhere else (decomp). `fn_800115BC` passes `{dt, frames=wait}` to the whole
update tree, so this is the single place the step length enters the game.

What still scales with the step rate: anything that counts updates (`frames`, one-shot
flags, per-update collide→activate) rather than using dt — the same class of bug 60 FPS
already has, now at the host rate. Known fixes:

| System | Fix |
|--------|-----|
| WideSpring re-activate soft-lock | `spring_60.cpp` hold is 0.5 s of **game time** (`Perf_GuestSimSeconds`), gate on in unlocked |
| Particles (NW4R EF) ran at the host rate | `effect_60.cpp`: EffectManager_Scene update (`fn_800B425C`) runs `EffectSystem::Calc` once per whole 1/60 s of game time (remainder carried). `SCR_EFFECT_60=0` disables |
| AP1 opening loop fling (`stg510`) | `path_correct_60.cpp`: the path lateral correction `fn_80187880` sets lateral velocity = offset / dt, which overshoots and diverges at small dt; it now runs with dt = 1/30 (same position fix, 30 FPS lateral speed, band timer still advances by real dt). Not for the Cyan Laser posture's call (return address 0x80284348): there it only sets the lateral velocity, which the laser needs at full e / dt to follow its path. (This was first blamed for the PW Act 4 laser stopping short; the log showed the cancel trigger below was the cause.) `SCR_PATH_CORRECT_30=0` disables |
| Cyan Laser prism loop (TR Act 4) | `laser_prism_60.cpp`: after a reflection the laser ignores that prism for 0.1 s (`fn_8020DA60`, ignore kind 2, one slot), but the prism re-sends its reflect message every step while Sonic overlaps it, so above 30 FPS a step lands after the 0.1 s while he is still inside and the prism catches him again. The ignore is now 0.1 s + 2 × (1/30 − dt), and the prism before the last one is ignored for 0.5 s of game time (`fn_8020DAE0`). `SCR_LASER_PRISM_30=0` disables, `SCR_LASER_DIAG=1` logs reflections |
| Cyan Laser stops short of the dash panel (PW Act 4, `stg430`) | `laser_cancel_60.cpp`: a cancel trigger sends the laser message 0x6023, which zeroes the Wisp time (`fn_8020B4E8`); the laser moves one more step and ends. At 30 FPS that step is ~25 units and lifts Sonic onto the ledge; at 250 FPS it is ~4 units and he falls. The cancel is held and applied after the laser flew 1/30 + 1/60 s of game time past the trigger (where 30 FPS ends on average). `SCR_LASER_CANCEL_30=0` disables, `SCR_LASER_DIAG=1` logs every laser step, message, wall hit and the cancel |
| Rainbow ring throws Sonic over the next coaster (Asteroid Coaster Act 6) | `launch_arc_60.cpp`: rings and springs send message 0x6004 (velocity, out-of-control time, keep-velocity time). After the straight keep-velocity part, the air step adds gravity to the velocity and then moves (`fn_8005448C`, then `fn_8004BAE8`). That is the exact parabola started a × dt / 2 faster, so at 30 FPS Sonic sinks a × dt / 2 × t below the arc a short step flies. Above 30 FPS he lands higher and farther (about 2.5% of the fall height after 1 s at 144 FPS). On the first gravity step after a 0x6004 launch, a × (1/30 − dt) / 2 is added to the velocity (a = body +0x150, the step's acceleration), which gives the 30 FPS arc. Ordinary jumps are unchanged. `SCR_LAUNCH_ARC_30=0` disables, `SCR_LAUNCH_DIAG=1` logs the launch and 2 s of flight |
| Rail chase robot punches Sonic (Aquarium Park Act 4, `enmBigChaser`) | `bigchaser_60.cpp`: the chase move (`fn_801E77E8`) aims at Sonic's rail distance minus a trailing distance of 50, but reads it before Sonic moves that step, so the robot trails by 50 + v × dt. At 30 FPS (v ≈ 450) that is 65 units and the punch misses; at 480 FPS it is 51 and the punch hits and kills him. During the move the trailing distance is raised by v × (1/30 − dt) (v from Sonic's last two rail readings), which gives the 30 FPS gap. That alone still left a hit: the fist's pose in the step its hit box comes on is about one step further into the swing at 30 FPS, and the hit box is tested every step. Above 30 FPS, from the punch warning (arm event 0/1) until the hit box goes off, a clock counts the robot's game time in 1/30 s marks, 0.025 s after the warning (where a 30 FPS run's steps fall in the animation); the robot still updates and animates every step, but the hit box is in the physics world (`fn_80115330`) only on steps that cross a mark, and the fist bone callbacks (`fn_801E87B8` / `fn_801E88A8`) place it at the fist's pose from the previous mark. A 30 FPS hit test sees the pose placed the step before, so the swing's closest pose (21.7 from Sonic at 30 FPS) falls in the step the box goes off and is never tested. `SCR_BIGCHASER_30=0` / `SCR_BIGCHASER_PUNCH30=0` disable, `SCR_BIGCHASER_DIAG=1` logs the chase, states, arm events and Sonic's state changes |
| Sonic stuck in the tube after the last dash panel (Aquarium Park Act 4) | `path_resync_60.cpp`: an `EventPathHolding` plane in the tube locks Sonic onto the tube's path at a distance about 20 units behind him. Each held step ends with `fn_8004C03C`, which moves the path follower to the point nearest the body but searches only within max(\|distance change this step\|, 1). At 30 FPS that is about 16 units and the first step all but closes the gap; at 480 FPS it is 1, the body is put 19 units back up on the stale point, which lifts it out of the plane, the plane lets go, and Sonic falls into it again for ever. Above 30 FPS the follower may reach as far from its old distance as a 30 FPS step does (its advance plus an equal search, 2 × \|change\| × (1/30) / dt), so the first held step moves Sonic on and he leaves the plane through its far side (leaving through the entry side makes it let go, and the lock resets him). Not for the Cyan Laser posture. `SCR_PATH_RESYNC_30=0` disables, `SCR_DASH_DIAG=1` logs dash panel launches, path-hold planes and each re-sync after a launch |

Evidence (TR1 `tools/a5q_tr1_enter.txt`, RTX 3080, 120 Hz panel, `--no-vsync --scale 2`):

| Mode | simulation_hz | unique_xfb | draws/xfb | underruns |
|------|--------------:|-----------:|----------:|----------:|
| `--frame-rate 60` | 60.0 | 60.0 | ~2100 | 0 |
| `--frame-rate 0` (unlocked) | ~120 | ~120 | ~1850 | 0 |

Game speed: HUD stage timer advances 20.0 s per 20 s wall in both modes, and Sonic
reaches the same spots on the wall-clock input script (screenshots every 10 s at
matching wall time). Not yet covered: VSync on (scripted vsync runs stall on Wayland
when the fullscreen window is not shown, in 60 mode too), rates above 120, other
stages, boss fights, and every gimmick in the 60 FPS audit.

## Legacy uncapped mode (`SCR_UNLOCKED_LEGACY=1`)

### Architecture (presentation uncapped only)

```
each FrameLoopWait (uncapped):
  publish N=1, dt=1/60
  skip VI EQ / flush / retrace waits
  PaceUncappedHost:
    until next 60 Hz sim deadline:
      pump Sched_RunDue + ppc_check_irq   # audio
      Present latest XFB at display_refresh_hz (or host_fps_cap)  # VSync off only
```

| Setting | Present cadence |
|---------|-----------------|
| VSync on | One `Present(1)` per unique XFB (synced to **host** refresh edges). Pace loop pumps audio only — no re-Present(1) (would starve AI/AX). Compositor holds the image across refreshes (e.g. 60 Hz content on 120 Hz). |
| VSync off | `Present(0)` + tearing if supported; latest-frame re-Present paced to ≈ display refresh |
| `host_fps_cap` > 0 | Cap `present_calls` when VSync is off (still not unique_xfb) |

**Honest claim today:** uncapped / high-refresh = up to `display_refresh_hz` presentations of ~60 Hz unique content, with correct sim/audio timing. **Not** genuine unique game frames above 60 Hz.

## Approach A1 — Renderer feasibility (2026-11-21)

Investigation only: can we emit **>60 unique XFBs/s** while sim/audio stay at 60 Hz?  
**Verdict:** not with a safe short prototype. Recommended long-term path is **host-side pose capture → interpolated second render**, after FIFO-archive + matrix instrumentation. Guest redraw and blind FIFO replay are blocked.

### Pipeline map (source references)

```
fn_800123A0                          # main frame driver (decomp text_800113C0.c)
  → fn_800115BC                      # one game step: dt + phase globals
       → fn_803E19B0                 # wait → lbl_808F2D98 dt
       → fn_80014AA8                 # update dispatch (fn_80043F1C, r4=0)
            → fn_80014BD0            # NOT draw-only: may call update slot 3
                 → fn_8053E8C0       # vtable +0x18, r4=3
                 → fn_8053F07C → fn_8053FCA4   # render walk, draw vtables
  → fn_80012670                      # GX/VI housekeeping
  → FrameLoopWait (fn_800126EC)      # runtime/perf.cpp override
       → PaceUncappedHost            # re-Present only (Renderer_RepeatLastXfb)

Guest GXFIFO MMIO
  → GPFifo_Write* (runtime/hw/mmio.cpp)
  → Gather → s_ring (runtime/gx/gx_fifo.cpp)
  → GpuThread → ProcessFifo → RunCommands
       → LoadXF / LoadBP / Render_Draw
  → BP 0x52 → DoEFBCopy (runtime/gx/renderer.cpp)
       → s_xfbTex + Video_Present     # unique_xfb++ / unique_frames_presented
```

| Stage | Files / symbols | Sync / ownership |
|-------|-----------------|------------------|
| Sim step | `fn_800115BC`, `lbl_808F2D98`, `lbl_808F3360` phase | Once per `FrameLoopWait` |
| Update+draw | `fn_80014AA8`, `fn_80014BD0`, `fn_8053FCA4` | Coupled; draw path can still hit update slot 3 |
| FIFO ingest | `gx_fifo.cpp` `Gather`, `s_ring` 32 MiB | CPU publishes; GPU consumes |
| FIFO lifetime | `ProcessFifo` **erases** consumed bytes | **No host replay buffer** |
| GX registers | `g_gx` in `gx_state.h` | Persist across frames; cleared only in `GX_Init` |
| Geometry batches | `s_verts` / `s_indices` in `renderer.cpp` | Cleared in `Flush()` — not retained |
| EFB/XFB | `s_efbColor`, `s_xfbTex` | XFB blit = last completed image |
| Re-present | `Renderer_RepeatLastXfb` | Present only; **zero new draws** |
| Display lists | Opcode `0x40` `CallDisplayList` | Guest RAM only; nested DL ignored |
| PE interrupts | `GX_PE_Finish` / token on BP `0x45`/`0x47`/`0x48` | Replay would risk double IRQs |

### A/B/C/D comparison

| Approach | Feasible? | Unique frames? | Evidence |
|----------|-----------|----------------|----------|
| **A. Re-render retained guest state** | **No (unsafe)** | Would, if redraw were pure | `fn_80014BD0` still calls `fn_8053E8C0` (update slot 3). `fn_8053FCA4` walks registries and `bctrl`s draw vtables — second call can double FIFO traffic / advance draw-tied anim/FX. No render-only entry in the chain. |
| **B. Capture & replay GX FIFO** | **Not today** | Identical replay ≠ new image; patched matrices could | `ProcessFifo` erases `s_fifo`; ring advances `s_ringR`. No archive API. Replay of identical commands reproduces the same pixels. PE finish/token IRQs must be suppressed on replay. Vertex data often lives in guest RAM (still valid) but draw list is gone. |
| **C. Host frame interpolation** | **Long-term yes, hard** | Yes (new images) | No motion vectors/depth export for a full warper. `g_gx` XF projection/viewport (`XF_PROJECTION`/`XF_VIEWPORT`) are readable at XFB time (`LoadXF` → `g_gx`). Player/camera world matrices are **not** in `game_addrs.txt`; need actor lookup (`lbl_808F3378` / type `0x88C0` leads). Particles/UI/transparency break simple warp. |
| **D. Alternatives** | Partial | — | (1) Host debug XF capture — **shipped as A1 groundwork**. (2) Future FIFO ring archive + matrix patch — prerequisite for B→A hybrid. (3) Temporal XFB blend — unique pixels but not game-correct; rejected as “FPS”. (4) Approach B sim Hz — **rejected**. |

#### Terminology (not equivalent)

| Phrase | Meaning here |
|--------|----------------|
| Re-present existing framebuffer | `Renderer_RepeatLastXfb` — inflates `present_calls` only |
| Same sim state drawn again | Guest `fn_8053FCA4` twice, or FIFO replay without matrix change — unsafe / identical |
| Interpolate between sim states | Host blends poses from two captures, then renders — Approach A target |
| Higher-frequency guest drawing | Extra `fn_80014BD0` / full steps — rejected without side-effect audit |

### Recommendation

**Safest practical architecture:** keep **60 Hz guest sim + audio**; build **Approach A** as:

1. **Capture** (A1+): XF projection/viewport every XFB; then player/camera world matrices from guest actors.  
2. **Archive** (prerequisite): optional ring of FIFO bytes between XFB copies (debug flag), with PE IRQ suppression on replay.  
3. **Second XFB** (A3): either (preferred) host/patched replay with **interpolated** camera/player XF writes, or a narrow host path that only moves known matrices — **never** blind guest redraw.  
4. Promote only after TR1 timing / audio / HUD checks (A4).

**Genuine 120 unique FPS** is **not** achievable with the existing “consume FIFO → one XFB → re-Present” path. It needs **substantial renderer instrumentation** (capture + archive + safe second pass), not a present-loop tweak. It does **not** require raising simulation frequency.

### A1 groundwork shipped (not a unique-frame prototype)

| Item | Detail |
|------|--------|
| Code | [`runtime/debug/a1_xf_capture.cpp`](../runtime/debug/a1_xf_capture.cpp) |
| Enable | `SCR_A1_XF_CAPTURE=1` |
| Behaviour | On each `Perf_OnXfbCopy`, snapshot `XF_PROJECTION` (7 floats) + `XF_VIEWPORT` (6). FPS overlay shows snap count / proj change. |
| Does **not** | Change sim Hz, emit extra XFBs, replay FIFO, or alter Present when disabled |

**Blocked for a unique-frame prototype this phase:** no safe way to emit a *visually distinct* second XFB without either (unsafe) guest redraw, (identical) FIFO replay, or (not yet built) pose interpolation into a new render pass.

### Approach A1b — guest pose / camera-state capture (2026-11-21)

Opt-in immutable snapshots at completed sim-frame boundaries for future host interpolation. **No extra unique XFBs, no guest redraw, no FIFO replay.**

| Item | Detail |
|------|--------|
| Code | [`runtime/debug/a1b_pose_capture.cpp`](../runtime/debug/a1b_pose_capture.cpp) |
| Enable | `SCR_A1B_POSE_CAPTURE=1` (default off); `SCR_A1B_POSE_DUMP=1` for log lines |
| Ring | `A1bPoseSnap` current + previous; `seq` ++ once per `Perf_OnGuestFrameEnd` |

#### Guest sources (decomp-verified)

| Field | Source | Notes |
|-------|--------|-------|
| Player shell | `PlayerGetPos` `fn_80033C34` **r4**; also `PlayerGetWorldMtxPtr` `fn_80033C78` **r3**; `BoostPluginTick` **r4** | MEM1/MEM2 (`0x8…` / `0x9…`) |
| Body | shell `+0x28` → `+0x84` | Same walk as `fn_80033C78` |
| World mtx | body `+0x0C` (3×4 GC MTX) | Pointer from `fn_80033C78`; may need `fn_80053718` refresh before translation is non-zero |
| Position | body `+0x168` | `fn_80033C34` |
| Camera mgr | `CameraManagerTick` `fn_80571720` **r3** | Contains `PushWorldUpVector` @ `0x80571B44` |
| Camera node | mgr`+0xBC`→`+0x20`→`+0xC068`, else list head mgr`+0xC0` | Tick’s r27 path / `fn_805C1540` |
| Cam pos | node `+0x90` / alt `+0xA8` | Written/read in `fn_80570FF0` / Tick |
| View mtx | First XF LoadXF into pos-mtx 0 each GPU frame | Via `Render_OnXF` → `A1b_OnXfPosMtx0` |
| Projection / viewport | `XF_PROJECTION` / `XF_VIEWPORT` at XFB | Reuses A1 registers |

**Not the player shell:** `PlayerSingletonPtr` / `lbl_808F3378` (type `0x88C0` from `fn_80015E84`) — `+0x28` is not the shell chain.

#### Matrix / coordinate conventions

- Guest matrices are GameCube **3×4 row-major** `MTX`: rows `[r0 r1 r2 tx]`, `[r3 r4 r5 ty]`, `[r6 r7 r8 tz]`.
- Handedness / multiply order match GX (right-handed view, column vectors on the right when expanded to 4×4).
- Host D3D expects conversion at draw time (existing renderer path); capture stores **guest** floats unmodified.
- `XF_VIEWPORT` is **not** a view matrix (A1); use `viewMtx` / `gxPosMtx0` for orientation.

#### Scene-wide interpolation requirements (not implemented in A1b)

| Category | Status |
|----------|--------|
| Sonic root / body pose | **Capturable** (this phase) |
| Gameplay camera / view / projection | **Capturable** (mgr + XF view + A1 proj) |
| Enemies / NPCs | **Needs guest instrumentation** (actor registry walk / per-type hooks) |
| Animated props / moving platforms | **Needs instrumentation** (object update vtables) |
| Skeletal bones | **Needs instrumentation** (`cPoseAccumulator::GetNodeMatrix` paths; not yet typed) |
| Particles / FX | **Unsuitable** for pure transform interp (spawn/lifetime/GPU state) |
| Transparent sorting | **Unsuitable** without re-submitting draw order |
| HUD / menus | **Unsuitable** (2D / screen-space; keep at sim rate or separate pass) |

**What still blocks a full interpolated scene pass:** no FIFO archive, no safe second draw, no actor/bone capture, particles/UI not transform-warpable, and player body `+0x0C` translation may stay identity until the guest refresh path is hooked read-only.

#### Validation (TR1 path, `userdata` NAND + input script)

- Capture **off**: no `A1b:` logs; normal 60 Hz present.
- Capture **on**: `player=ok` after stage entry; `camMgr`/`view` live; `seq` tracks `sim`; `pair=yes` with `prevSeq=seq-1`; `xf=ok` on XFB dump; `simulation_hz`≈60; underruns≈0 in-stage; A1 XF still works when co-enabled.
- **No unique-frame claim.**

### Approach A roadmap

| Phase | Goal | Exit criteria | Status |
|-------|------|---------------|--------|
| A0 | Honest metrics + docs | No claim of unique>60 | Done |
| A1 | XF / camera capture investigation + XF snap groundwork | Overlay shows XF snaps; zero gameplay change; docs of A–D | Done |
| A1b | Resolve player/camera world matrices in guest RAM | Stable addresses or type-walk; debug overlay poses | **Done** |
| A1c | Scene-wide GX pos-mtx + body refresh capture | Bounded opt-in dumps; coverage/correspondence report | **Done** |
| A2 | Debug-only host warp/composite from two captures | Visual check; **not** counted as `unique_xfb` | Later |
| A2b | Opt-in bounded FIFO archive (no replay) | Exact pre-`ProcessFifo` bytes + resource inventory; dumps/compare | **Done (archive only)** |
| A2c | Resource closure + isolated scratch-EFB replay | Replay-ready gate; PE-suppressed scratch replay; no live XFB | **Done (experiment)** |
| A2d | EFB initial-state + host-state closure | Live-vs-scratch pixel MATCH for selected pass | **Done (experiment)** |
| A2e | Second independent static/UI pass MATCH | Two structurally different families both MATCH | **Done (experiment)** |
| A2f | Controlled EFB→tex feedback replay | Scratch-sourced copy chain MATCH | **Done (experiment)** |
| A2g | Cross-frame EFB texture retain/replay | Sequential scratch retain MATCH | **Done (experiment)** |
| A2g-Natural | Live cross-frame EFB sample discovery | Trace-only; 0 natural next/multi (title/menu) | **Done (report)** |
| A2g-StageCoverage | Isolated NAND + TR1 natural search | TR1 entered; 0 natural next/multi in gameplay | **Done (report)** |
| A3a | Draw-level PNMTXIDX attribution + scratch mtx override | Attribution + TestA/B; interp feasibility | **Done (experiment)** |
| A3b | Camera-pose interpolation + scratch view delta | Math + FORCE_DX / TR1 pose ring | **Done (experiment)** |
| A3c | Coherent TR1 env capture + natural camera interp | Env MATCH + natural mid DIFF | **Done (experiment)** |
| A3c.1 | Endpoint reference semantics + depth classification | Labeled A–D/Mid; depthClass | **Done (experiment)** |
| A3d | Full-scene archive coverage audit | Category matrix + obs/cap/complete | **Done (audit)** |
| A3e | Dense-frame archive scalability + player palette | Raised caps + soft-arm; palette stable; A3e-dense MATCH | **Done (experiment)** |
| A3f | Player draw ownership + skeletal-palette provenance | Guest chain + eye-near skeletal PROVEN; 66308a11 REJECTED | **Done (experiment)** |
| A3g | Multi-draw pose aggregation + hierarchy reconstruction | Nearest eye-near draws → pose; view/body known; bone parents unresolved | **Done (experiment)** |
| A3h | Guest skeleton hierarchy + GX palette provenance | nw4r ResNode parents; indexed XF→EA; A3g 646/768; player ScnMdl PARTIAL | **Done (experiment)** |
| A3i | Live Sonic ScnMdl + CalcWorld provenance | CalcWorld `this`; ViewPos join; twin pal PARTIAL | **Done (experiment)** |
| A3j | Ownership + dual-palette (ViewPos/ViewEnv) | Group A+B → `809882e0`; call-time own; `M=V·W` open | **Done (experiment)** |
| A3 | Interpolated second XFB without guest update | `unique_xfb` >60 behind debug flag | Later |
| A4 | Quality gate; promote to uncapped | Honest unique>60 in production | Later |

### Approach A1c — scene-wide GX transform capture (2026-11-21)

Instrumentation only: observe the position matrices the GX pipeline actually uses, plus guest body world-mtx refreshes. **No interpolation, FIFO replay, or extra XFBs.**

| Item | Detail |
|------|--------|
| Code | [`runtime/debug/a1c_gx_capture.cpp`](../runtime/debug/a1c_gx_capture.cpp) |
| Enable | `SCR_A1C_GX_CAPTURE=1`; `SCR_A1C_GX_DUMP=1` for periodic logs |
| Bounds | ≤128 pos-mtx loads stored/frame; 10 PNMTX slots tracked; ≤48 body EAs |

#### Player transform investigation (`fn_80053718`)

| Fact | Evidence |
|------|----------|
| Role | `BodyGetWorldMtx(body)`: if `body+0x2DD8` bit0 set → `fn_800533E8` composes `+0xA4`/`+0xB0` into `+0x0C`, clears bit0; **returns `body+0x0C`** (`text_80046CB8.c`) |
| Timing | Called by many systems when they need a world mtx; after guest returns, `+0x0C` is authoritative |
| Why A1b saw T≈0 | `PlayerGetWorldMtxPtr` returns `+0x0C` **without** refresh; even after natural `BodyGetWorldMtx`, **translation at `+0x0C` often stays 0** while rotation/hash changes |
| Position space | `PlayerGetPos` / `body+0x168` is a separate Vec3 (not the MTX translation) |
| Capture rule | Hook `BodyGetWorldMtx` **after** `PPC_ORIGINAL` — never call `fn_80053718`/`fn_800533E8` ourselves |

**Layers:** shell → body; `+0x168` position; `+0x0C` body world mtx (orientation-heavy); GX PNMTX loads = **rendered** modelview (full T). Do not treat these as one interchangeable matrix.

#### GX position-matrix pipeline

```
Guest GXLoadPosMtxImm / indexed XF
  → FIFO opcode 0x10 LoadXF  / 0x20–0x38 LoadIndexedXF
  → gx_fifo LoadXF / LoadIndexedXF → g_gx.xfmem[addr..]
  → Render_OnXF(addr, count, indexed)
       → A1c_OnXfLoad (slots addr/12 for addr<120)
  → draws use CP_MATINDEX_A / per-vertex pos mtx index
```

- Slots **GX_PNMTX0..9** = XF words `0..119` (12 floats each).
- First slot-0 load ≠ always camera (menus often identity / 2D; A1b still snapshots first slot-0 separately).
- Slot index is a **draw-time register**, not a stable object id.

#### Scene coverage (TR1, `userdata` + input script)

| Category | Classification |
|----------|----------------|
| Sonic body via `BodyGetWorldMtx` | **Captured and identifiable** (stable `bodyEa`; hash moves across frames) |
| Sonic `+0x0C` translation | Often 0 — **not** the rendered world T; use `+0x168` / GX |
| Sonic skeletal bones | **Requires separate instrumentation** (not this accessor) |
| Enemies / other actors (guest body API) | **Sparse / absent** in TR1 window (often only player EA) — **needs more guest hooks** |
| Dynamic scene geometry (GX slots 1–9) | **Captured but correspondence unresolved** (slot hashes change every frame; T moves with gameplay) |
| Moving env / platforms | Appear as GX slot traffic — **not EA-tagged** |
| Particles / transparency / HUD | **Unsuitable** for object-transform interp (slot0 UI/2D noise; particles not body mtx) |

#### Architecture decision (A1c → A2)

1. **Cross-frame object identity via slot index alone: no.** Slots are reused; hashes churn even when T is similar.
2. **Skeletal via same BodyGetWorldMtx path: no.** Need pose-accumulator / bone hooks.
3. **Camera vs object:** A1b view/first-slot0 + A1c slot change masks help; not a hard classifier yet.
4. **Missing dynamics:** Most non-player actors never hit `BodyGetWorldMtx` in the measured TR1 path; GX still sees their draws.
5. **FIFO archive must preserve:** raw XF load bytes (addr/count/payload), indexed XF source addresses, CP mat-index, DL nesting, and preferably a guest-side object tag when available.
6. **Minimum before A2:** optional FIFO ring of XF+draw ops between XFBs (debug flag); PE IRQ suppression plan; do **not** rely on PNMTX slot as object id.

**Verdict:** GX matrix capture is a **viable observation layer** for proving live scene motion and for designing archive contents. It is **not** by itself a complete object-stable pose stream for scene-wide interpolation. Proceed to **A2b FIFO archive** next (A2 warp can stay later).

### Approach A2b — bounded GX FIFO archive (2026-11-21)

Capture/validate the GPU command stream **before** `ProcessFifo` consumes it. **No replay, no guest redraw, no second XFB, no unique-FPS claim.**

| Item | Detail |
|------|--------|
| Code | [`runtime/debug/a2b_fifo_archive.cpp`](../runtime/debug/a2b_fifo_archive.cpp) |
| Enable | `SCR_A2B_FIFO_CAPTURE=1` (default off) |
| Dump | `SCR_A2B_FIFO_DUMP=1` (periodic logs + curr/prev delta); `SCR_A2B_FIFO_DUMP_DIR=<path>` for `.bin`/`.txt`/ `_res.bin` exports |
| Bounds | ≤4 MiB cmd/frame; ≤512 coalesced subs; ≤256 KiB/sub; ≤96 resources; ≤1 MiB resource copies (≤64 KiB each) |

#### FIFO lifecycle (actual)

```
Guest GX* → GPFifo_Write* → Gather
  ├─ RecordingToRAM (PI≠CP): write guest DL buffer; not archived as FIFO
  └─ else: 32 MiB ring (GPU thread) or direct s_fifo (single-core)
       → GpuThread copies ring → s_fifo
       → A2b_OnFifoSubmission(new bytes)   ← archive point (before erase)
       → ProcessFifo → RunCommands → erase consumed prefix of s_fifo
CallDisplayList(addr,size) → A2b_OnDisplayList (copy DL bytes)
LoadIndexedXF → A2b_OnIndexedXf (copy indexed XF payload)
Perf_OnXfbCopy → finalize frame (GX snap + A1b/A1c context + CP inventory)
```

| Property | Behaviour |
|----------|-----------|
| Wrap | Guest PI FIFO wrap is emulated for SDK progress; host ring is linear modulo `RING_SIZE` |
| Partial cmds | `ProcessFifo` may leave incomplete trailing bytes in `s_fifo`; next drain appends — archive preserves drain order |
| Multi-sub/frame | Many ring drains per XFB; A2b **coalesces** consecutive drains into ≤256 KiB submissions (exact bytes, order preserved) |
| External refs | DLs + indexed XF copied when sized; CP array bases inventoried (extent unknown → unresolved); TMEM/EFB marked unresolved |

Overflow never silently truncates a submission: whole chunk is skipped and `A2bFrame_Incomplete` is set (`skippedSubs` / `skippedBytes`).

#### Archive contents

| Layer | Captured | Gap |
|-------|----------|-----|
| Command bytes | Yes (pre-erase), hashed per sub + whole frame | None for frames under 4 MiB |
| Submission order | Yes (coalesced drain groups) | Not 1:1 with each 32 B gather publish |
| XF inline loads | Inside cmd bytes; A1c correlation via `SnapContext` | Full XF mem beyond PNMTX0–9 only hashed at XFB |
| Indexed XF / DL RAM | Copied when under caps | Large DLs truncated (`A2bRes_Truncated`) |
| Vertex/index arrays | CP base+stride inventory only | Contents **not** copied (size unknown) |
| Textures / TMEM | Placeholder unresolved | Must snapshot or bind-track for replay |
| EFB / BP copy | BP sample + unresolved marker | Framebuffer contents not archived |
| Guest tags | A1b player/cam + A1c load/body counts when those flags on | Matrix slot ≠ object id (unchanged) |

#### Validation (TR1 + boot)

| Check | Result (`out/phase18_a2b_*.log`) |
|-------|----------------------------------|
| Capture off silent | No `A2b:` lines |
| Capture on | Dumps + optional `out/a2b_dumps*` exports; bin size == `totalBytes` |
| sim / unique_xfb | ≈60 with capture on/off; underruns ≈0 in-stage |
| Busy frames | Resource cap (96) → `Incomplete` common; **cmd bytes complete** (no skip after coalesce) |
| Context | `a1b=yes` / `ply=yes` / high `a1cLoads` when A1b/A1c also enabled |

#### Readiness for replay (A2c) — not claimed safe

1. Command stream: **complete** under 4 MiB (typical TR1 ~10–300 KiB).
2. External resources: **partial** — DLs/indexed XF often copied; vertex arrays/textures/EFB **unresolved**.
3. Lifetimes: frame-local; RAM may change before a deferred pass.
4. GX state: end-of-frame snap + bytes in stream; mid-frame BP/CP evolution is in the stream only.
5. Boundaries: coalesced subs reconstructable; PE finish / XFB still via BP opcodes in stream.
6. Non-repeatable ops: EFB copies, PE tokens/IRQs, clears, texture invalidates — need isolation.
7. Side effects: naive replay would re-raise PE IRQs and rewrite EFB/XFB paths.
8. Isolation needed: shadow EFB, suppress PE IRQs, resolve/copy vertex+texture deps, patch matrices from A1b/A1c.
9. Smallest safe experiment: replay **one** archived UI/static DL into a scratch EFB with IRQs off — not production.

**Verdict:** A2b archive is **useful groundwork** for a future render pass (ordered cmd bytes + DL/XF copies + guest correlation). It is **not** sufficient alone for safe FIFO reuse. Next: **A2c** resource-complete replay spike behind a separate flag.

### Approach A2c — resource closure + scratch-EFB replay (2026-11-21)

Experimental milestone: close dependencies for a **selected title/boot pass**, then replay into an isolated scratch EFB. **No second game XFB, no interpolation, no unique-FPS claim.**

| Item | Detail |
|------|--------|
| Code | [`runtime/debug/a2c_scratch_replay.cpp`](../runtime/debug/a2c_scratch_replay.cpp) (+ A2b resource extensions) |
| Capture | Same `SCR_A2B_FIFO_CAPTURE=1` (closure hooks active with A2b) |
| Replay | `SCR_A2C_SCRATCH_REPLAY=1` (default off); requires replay-ready gate |
| Selected pass | Title/boot idle frames ≈5.5 KiB cmds, ~70 draws, 1 DL (64 B) + 1 texture (~150 KiB) |

#### Why this pass

- Clear submission boundary: coalesced frame cmds up to first **toXFB** BP `0x52`.
- Manageable size; no player/enemy motion dependency.
- Reproducible on boot without TR1 input.
- Still not assumed fully self-contained for pixel parity (see DIFF).

#### Resource closure (vs A2b)

| Resource | A2c behaviour |
|----------|---------------|
| Vertex/index arrays | Draw-time index walk → sized `A2bRes_VertexArray` copies |
| Textures | `GetTexture` snapshots source RAM (`A2bRes_Texture`) |
| TLUT / TMEM | CI paths snapshot TMEM window + optional TLUT RAM |
| Display lists / indexed XF | Required + copied (deduped, refcounted) |
| Unique capacity | 256 resources / 4 MiB res bytes / 256 KiB per copy |
| Placeholders | Removed bogus unresolved CP×16 / empty TMEM markers |

#### Replay-readiness gate

Per archived frame: `A2cPassReport` with bitflags for cmd/subs/gxStart/vertex/texture/DL/overflow/selection. **`replayReady` only if every required dependency is fully copied** and the pass is selected. Incomplete archives are never replayed.

#### Isolation

- Separate scratch color/depth RTVs; `SetEFBTarget` redirects while `Render_SetReplayIsolation`.
- `GX_SetPeSuppress` blocks PE finish/token IRQs.
- `DoEFBCopy` toXFB returns immediately under isolation (no Present / no `Perf_OnXfbCopy`).
- Guest RAM regions for copied resources saved/restored; full `g_gx` + TMEM + tev konst restored.
- Texture cache cleared for replay so loads use restored RAM.

#### Validation (`out/phase19_a2c_*.log`)

| Check | Result |
|-------|--------|
| Capture off | No `A2c` / `A2b` lines |
| Ready title frames | `ready=yes`, `reqUnres=0`, texture copied |
| Scratch replay | `det=1` (two identical scratch hashes), `drew=1` (≠ cleared black) |
| Live vs scratch fingerprint | **DIFF** (full-EFB hash) — not pixel-parity yet |
| Sim / unique_xfb | ≈60 with replay; underruns ≈0 after settle |
| Live XFB path | Unchanged; replay never presents |

**Pixel MATCH blocker:** scratch starts cleared; live EFB may retain prior content / host blend-sampler residual; gxStart is post-previous-XFB but not a perfect world-state clone. Treat DIFF as expected until A2d.

#### Architecture next (A2d / A3)

1. Selected title pass is **resource-closed and isolatable**, not proven pixel-identical.
2. Full TR1 scenes still exceed practical unique-resource budgets / readiness.
3. Hardest leftovers: EFB-as-texture chains, mid-frame copies, residual host cache state.
4. GX isolation is workable for an experiment; not yet a general second pass.
5. Recommend **A2d**: EFB start snapshot + host-state dirtying + region fingerprint until MATCH; only then consider matrix-patched replay toward A3.

**Verdict:** A2c **succeeds as an isolation/closure experiment** (deterministic non-empty scratch from archive-only deps). It does **not** prove scene-wide replay or pixel-identical reconstruction.

### Approach A2d — EFB initial-state + host-state closure (2026-11-21)

Close the A2c DIFF by seeding scratch from the live pass-entry EFB and comparing at a matched boundary. **Still opt-in, still no second XFB / no interpolation / no unique-FPS claim.**

| Item | Detail |
|------|--------|
| Code | `renderer.cpp` EFB slots + compare; `a2b_fifo_archive.cpp` `A2b_OnPassEntryEfb`; `a2c_scratch_replay.cpp` |
| Enable | `SCR_A2B_FIFO_CAPTURE=1` + `SCR_A2C_SCRATCH_REPLAY=1` (default off) |
| Selected pass | Same title/boot idle (~5504 B, ~70 draws, 1 DL + 1 tex) |

#### Comparison boundary

| Point | Definition |
|-------|------------|
| Pass commands | `[0, passEnd)` — first **toXFB** BP `0x52` is the terminator (**excluded**) |
| Mid-pass EFB copies | Non-toXFB `0x52` remain **inside** the pass (scanner skips only toXFB) |
| Pass entry (incoming EFB) | After post-XFB `ClearEFB` (or immediately after toXFB when clear bit off) via `A2b_OnPassEntryEfb` |
| Pass exit (live reference) | EFB after archived draws, sampled inside `A2b_OnXfbCopy` / `A2c_OnArchivedFrame` **before** post-XFB clear |
| Scratch exit | After `GX_ReplayCommands(passBytes)` into scratch RTVs seeded from incoming |

Do not compare a cleared scratch against a carry-in live EFB, or a post-clear live sample against a pre-clear scratch result.

#### Incoming EFB snapshot

- Lossless GPU `CopyResource` of live colour (`R8G8B8A8_UNORM`) + depth (`R32_TYPELESS` / `D32_FLOAT` DSV) into refcounted slots (independent of live EFB).
- Records dimensions, colour/depth hashes (`everyPixel` mode), validity.
- Scratch seeds via `CopyResource` into scratch colour/depth — **no clear after seed**.
- Bounded slots with steal-on-overflow; payloads stay off the 4 MiB command archive.

#### Host graphics-state coverage (D3D11 backend)

| State | Source on replay |
|-------|------------------|
| RTV/DSV | Scratch targets while isolation on; restored to live after |
| Viewport / scissor / cull | Derived each `Flush` from `g_gx` XF/BP |
| Blend / depth-stencil / raster | Built from BP; object cache keyed by register values |
| Shaders / input layout | From VAT/TEV keys + vertex data |
| XF constants | `s_xfDirty` forced; uploaded from restored `g_gx.xfmem` |
| Textures / samplers | Replay drops tex + EFB-copy caches; rebuild from restored guest RAM |
| PE IRQs | Suppressed for the replay window |
| Sticky host leftovers | Avoided by `gxStart` restore + `Render_ResetHostDrawState` + cache drop |

#### Completeness dimensions

| Dimension | Title/boot pass |
|-----------|-----------------|
| Command completeness | Yes (`reqUnres=0`, selected size) |
| Resource completeness | Yes (DL + texture copied) |
| Initial-state completeness | Yes (incoming colour+depth seeded) |
| Host-state completeness | Yes for this backend path (state realised from `g_gx` + archives) |
| Replay determinism | Yes (`det=1`, two identical scratch colour hashes) |
| Live-vs-scratch pixel equivalence | **MATCH** (colour + depth exact; `colorMis=0`, `depthMis=0`) |

#### EFB feedback (this pass only)

- Pass **reads** pre-pass EFB pixels (incoming seed required — proven by A2c DIFF without seed).
- No evidence of EFB-as-texture / prior-copy dependency beyond archived RAM texture: ready with `deps=2`, and MATCH without extra EFB-copy capture.
- Depth is preserved through the pass (`inD == liveD == scrD` on idle frames); colour is rewritten by draws.
- General mid-frame EFB feedback for gameplay scenes remains **unsolved** and out of scope.

#### Validation (`out/phase20_a2d_*.log`)

| Check | Result |
|-------|--------|
| Capture off | No A2b/A2c/A2d lines; sim/unique_xfb ≈60 |
| Ready + seed | `efbIn=yes`, `seed=1`, `flags=1ff` |
| Pixel compare | `dCmp=1 MATCH` — `liveC==scrC`, `liveD==scrD` |
| Isolation | PE suppress; scratch-only draws; `g_gx`/TMEM/tev/guest RAM restored |
| Audio | Underruns ≈0 after settle |
| `regression_smoke` | OK |

#### Next milestone (after A2d)

Answered by **A2e** below (second independent family MATCH).

**Verdict:** A2d **achieves pixel-identical scratch replay** for the selected title/boot pass under equivalent initial conditions. Not a licence for scene-wide replay or unique-FPS claims.

### Approach A2e — second independent static/UI pass (2026-11-21)

Prove the A2c/A2d archive→seed→scratch path is not a one-pass special case. Same infrastructure; structural family classification only (no hard-coded EAs).

| Item | Detail |
|------|--------|
| Code | `a2c_scratch_replay.*` family classify + per-family results; shared A2b/A2d path |
| Enable | `SCR_A2B_FIFO_CAPTURE=1` + `SCR_A2C_SCRATCH_REPLAY=1` (default off) |
| Boundary | Identical to A2d: `[0, first toXFB 0x52)`; incoming after post-XFB clear; live at `OnXfbCopy` |

#### Why the second pass is independent

| | A2d-idle | A2e-multitex |
|--|----------|--------------|
| Role | Title/boot idle HUD | Richer static/UI layer (multi-texture) |
| Cmd bytes | ~5.4–5.8 KiB | ~12.1–12.5 KiB |
| Draws | ~70–71 | ~80–82 |
| Required deps | 1–3 (typically 1 DL + 1 tex) | 8–10 (**all textures**) |
| Classification | bytes 4–7 KiB, draws 60–75, deps 1–3 | bytes 10–16 KiB, draws 75–100, deps ≥6 |

Not the same pass at another frame: different size, draw count, and dependency mix.

#### Comparison table (`out/phase21_a2e_boot.log`)

| Family | passBytes | draws | deps | efbIn | seed | det | colorMis | depthMis | dCmp | Result |
|--------|----------:|------:|-----:|:----:|:---:|:---:|---------:|---------:|:----:|:------:|
| A2d-idle | 5387–5595 | 70–71 | 1–2 | yes | 1/1 | 1 | 0 | 0 | 1 | **MATCH** |
| A2e-multitex | 12100–12480 | 80–82 | 8–10 | yes | 1/1 | 1 | 0 | 0 | 1 | **MATCH** |

`liveC==scrC`, `liveD==scrD`, `reqUnres=0` on replayed ready frames. A2d still MATCH after A2e runs (ordering/isolation).

#### Generality answers

1. **Generic now:** FIFO archive, DL/tex/vert/TMEM deps, incoming EFB colour+depth, scratch seed, host state from `g_gx`, PE suppress, restore, everyPixel MATCH gate, family classify.
2. **Pass-specific:** Only structural family thresholds for scheduling/logging — not addresses or rendering hacks.
3. **Multi-pass sequence:** Yes — per-family reports/replays; A2d then A2e without state leak.
4. **EFB initial-state:** Consistent (`seed=1/1` both families).
5. **Host-state determinism:** Holds across idle HUD and multi-tex UI workloads.
6. **Third static/UI pass:** Needs another distinct profile (e.g. pause) still without actors/EFB-feedback; classification can grow.
7. **Gameplay complications:** Moving actors, skeletal/matrix interp, EFB-as-texture chains, resource-budget overflow, PE timing.
8. **Next milestone:** Prefer a **controlled EFB-feedback** experiment (non-toXFB copy → sample) over broad UI spray — still no scene-wide / no interpolation.

#### Isolation notes

- Capture/replay **off**: silent; sim/unique_xfb ≈60 (`out/phase21_a2e_off.log`).
- Capture/replay **on**: full EFB CPU compare on the GPU thread temporarily lowers uncapped sim Hz (~33–36 while actively replaying); after both families MATCH, replay backs off (10s). Not a guest-timing change — diagnostic cost only.
- `regression_smoke` OK. Windows: source compiles via existing mingw preset (no native GPU A2e run in this phase).

**Verdict:** Two genuinely different static/UI passes independently MATCH on the same archive/replay architecture. **Not** arbitrary GX replay; **not** unique-FPS.

### Approach A2f — controlled EFB-feedback capture/replay (2026-11-21)

Extend A2d/A2e so mid-pass **EFB→texture** feedback is archived, reconstructed on scratch, and still MATCHES live.

| Item | Detail |
|------|--------|
| Selected pass | Title/boot idle HUD **mip-chain** (same ~5.5 KiB / ~70 draws as A2d) with **5 sampled EFB copies** |
| Evidence | `out/shots/capture.txt`: `ctl=010063` copies 640×480→160×120→80×60→40×30→20×15 then sample |
| Enable | `SCR_A2B_FIFO_CAPTURE=1` + `SCR_A2C_SCRATCH_REPLAY=1`; `SCR_A2C_COMPARE_SYNC=1` forces sync everyPixel |

#### Dependency chain

1. Producer draws into EFB (scratch under isolation).
2. Non-toXFB BP `0x52` copies regions into host `s_efbCopies[dest]` (**from scratch EFB when isolated** — was incorrectly reading live before A2f).
3. `GetTexture` hits those dests → `A2b_OnEfbCopySampled`.
4. Consumer draws sample the scratch-produced copies.
5. Pass ends at first toXFB `0x52` (excluded).

Archive: `A2bRes_EfbCopy` metadata (dest, region, fmt, ctl, Sampled). Copy **result** is reproduced by replaying the BP ops into scratch, not by substituting live textures.

#### Gate / family

- `A2cReady_EfbFeedback`: no copies, or ≥1 sampled with metadata-complete copies.
- Family `A2f-efbfb`: idle-scale + `efbC sampled≥1`.
- Flags `3ff` when fully ready.

#### Async compare (Phase 1)

- `Render_CompareBeginAsync` / `Poll`: staging CopyResource + event query; Map/CPU walk deferred.
- Status: pending / completed / skipped / failed — **skipped ≠ MATCH**.
- First N attempts + mismatch + `SCR_A2C_COMPARE_SYNC=1` force sync everyPixel.
- Bounded queue (2 slots).

#### Results (`out/phase22_a2f_*.log`)

| Check | Result |
|-------|--------|
| A2f-efbfb | `efbC=5/5`, `seed=1/1`, `det=1`, `colorMis=0`, `depthMis=0`, `dCmp=1` **MATCH** |
| A2e-multitex under A2f | `pass=12112`, `efbC=5/5`, same everyPixel **MATCH** (`phase22_a2f_long.log`) |
| Scratch-sourced copies | Proven: MATCH after DoEFBCopy reads scratch under isolation |
| Capture off | Silent; sim/unique_xfb ≈60 (`phase22_a2f_off.log`) |
| Capture+replay async | ~35–37 Hz sim while validating; underruns≈0 after settle (`phase22_a2f_async.log`) |
| Capture+replay sync | ~33–37 Hz sim (`phase22_a2f_long.log`); async does not fully remove capture/replay cost |
| Queue | `q=0/0` in MATCH lines; skipped ≠ MATCH |
| `regression_smoke` | OK |
| Windows GPU A2f | MinGW links (`out-windows/SonicColorsRecomp.exe`); native GPU replay unverified |

#### Evaluation answers

1. EFB copy from archived inputs? **Yes** — via scratch EFB + archived BP copy cmds.
2. Consumer samples correctly? **Yes** (`efbC=5/5` sampled + MATCH).
3. Producer→copy→consumer generic? **Yes** (metadata + Sampled flag; no hard-coded EAs).
4. Pass-specific addresses? **No** — structural family only.
5. Unsupported modes: exotic depth-copy consumers, EFB copy as persistent cross-frame texture without in-pass sample, multi-frame feedback.
6. Depth copies: infrastructure flags `DepthSrc`; this pass uses colour mip path (`pf=0`).
7. Multiple copies/pass: **Yes** (5 in the mip chain).
8. Gameplay blockers: actors/matrices, cross-frame EFB textures, resource caps, PE timing.
9. **Next:** third static/UI **or** smallest cross-frame EFB-texture lifetime test — still no scene-wide / no interp.

**Verdict:** A2f proves isolated scratch **generates and samples its own EFB-derived textures** with exact live MATCH on the title mip-chain pass.

### Approach A2g — cross-frame EFB texture persistence (2026-11-21)

Prove scratch can **retain** EFB→tex generations produced in guest/present frame N and **sample them** in frame N+1 without live fallback.

| Item | Detail |
|------|--------|
| Lifetime audit | Host `s_efbCopiesLive` persists across presents (age/cap eviction only); GetTexture reuses when RAM hash matches |
| Live observation | Title/menu: **0** cross-frame samples in >200k EFB hits — game always re-copies in the same present before sampling |
| Controlled test | Consecutive A2f idle passes; producer replay fills `s_efbCopiesScratch`; consumer begins with **retain**; consumer non-toXFB copies are no-ops under isolation (`Render_SetScratchSkipEfbTexCopy`) so draws sample retained gens |
| Identity | `genId` + canonical dest key; multi-frame `A2b_ClonePreviousPacket` + `A2bCrossEfbEdge` |
| Gate | `A2cReady_CrossFrame`; family `A2g-cross`; sequence ready only when every edge resolves to a producer copy |

#### Results (`out/phase23_a2g_selftest2.log`)

| Check | Result |
|-------|--------|
| A2g-cross | `edges=5/5`, `copyH=5/5`, `retain=1`, `self=1`, `colorMis=0`, `depthMis=0`, `dCmp=1`, `liveC==scrC` **MATCH** (e.g. xfb `4←3`) |
| A2f / A2e under A2g | Still **MATCH** |
| Natural live cross-sample | Not observed on title/menu (blocker for non-selftest path) |
| Capture off | ~60 Hz (unchanged) |
| Capture+replay on | Still ~33–37 Hz (workload cost; async compare alone insufficient) |

#### Evaluation answers

1. Host EFB copies survive frame boundaries? **Yes** (map persistence); title **replaces** before sample.
2. Archive lifecycle? **Yes** — genId, createXfb, edges, prev/curr packets.
3. Multiple generations? **Yes** — gen counter; same dest ≠ same gen.
4. Longer history? Ring is prev+curr; extend later.
5. Persistent effects reconstructible? **Scratch retain proven**; natural live cross-sample still needed for non-selftest.
6. Unsupported: depth-copy consumers, true multi-frame history buffers, gameplay actors.
7. Gameplay: need a scene that samples an unrecreated prior-frame EFB tex.
8. **Next:** find natural live cross-frame sample **or** longer history chain — still no scene-wide / no interp.

**Verdict:** A2g proves scratch **independently generates, retains across a frame boundary, and samples** EFB-derived textures with exact MATCH (controlled dual-frame idle selftest).

### Approach A2g-Natural — live cross-frame discovery (2026-11-21)

Opt-in `SCR_A2G_NATURAL_TRACE=1` observes unmodified live EFB→tex create / replace / GetTexture-bind (draw sample) / invalidate. **Does not** suppress copies or force retention. Distinct from `SCR_A2G_SELFTEST` synthetic retain.

| Classification | Meaning |
|----------------|---------|
| Same-frame | Sample present == create present |
| Next-XFB | First sample on the next present |
| Multi-XFB | First sample ≥2 presents later |
| Replacement | New gen at same canonical dest |

**Sampling event:** `GetTexture` returning a live `s_efbCopiesLive` SRV for a draw bind (not a bare cache poke).

#### Scenes / evidence (`out/phase24_nat_*.log`)

| Scene | Presents | Creates | Samples (binds) | Same-frame gens | Next-XFB | Multi-XFB | CROSS lines |
|-------|--------:|--------:|----------------:|----------------:|---------:|----------:|------------:|
| Title idle (~35s) | ~1600 | ~24k | ~110k | all | **0** | **0** | **0** |
| TAS title→menu mash (~150s) | ~8600 | ~129k | ~593k | all | **0** | **0** | **0** |

Final TAS snapshot: `presents≈8600`, `creates≈129058`, `samples≈593331`, `sameFrame≈111787`, `nextXfb=0`, `multiXfb=0`, `replacements≈129041`, `crossEdges=0`. Trace overhead: sim stays ~60 Hz. Capture off remains silent.

**Natural producer/consumer:** **none found** on inspected title/menu paths. Host copies persist in the map but are **replaced every present before any later-frame sample**. Title/menu alone is **not** evidence about gameplay.

**Synthetic selftest** (`SCR_A2G_SELFTEST=1`, default with scratch replay): still `edges=5/5 retain=1 MATCH` — labeled synthetic, not natural.

### Approach A2g-StageCoverage — TR1 natural search (2026-11-21)

Isolated disposable NAND + verified save fixture + deterministic TR1 entry; then natural trace on real gameplay. See `docs/NAND_SAVE_AUDIT.md`.

| Piece | Detail |
|-------|--------|
| NAND isolation | `--nand out/test_nand` / `SCR_TEST_NAND_DIR`; boot log `ISOLATED test override` |
| Fixture | `tools/setup_a2g_test_nand.sh` copies verified `userdata/…/data` → `out/test_nand/` (gitignored); **no** invented save flags |
| Stage entry | `tools/a2g_tr1_enter.txt` (phase8-proven timing); marker `A2g-Stage: entered 'stg110'` + `[MUSIC] stage context 'stg110'` |
| Trace | `SCR_A2G_NATURAL_TRACE=1` `SCR_A2G_SELFTEST=0` — no forced retention / no copy suppression |

#### TR1 evidence (`out/phase25_tr1_nat_full.log`)

| Coverage | Result |
|----------|--------|
| Stage entry | **Yes** — `stg110` via normal menus + input script |
| Activities | Walk/run, jump, boost (B), camera RX, pause/resume, sustained movement |
| Presents (full run) | ~8000 (~2000 menu + ~6000 in/near TR1) |
| Creates / samples | ~130k / ~564k |
| Same-frame gens | ~114k |
| Next-XFB / multi-XFB | **0 / 0** |
| CROSS edges | **0** |
| Longest life (XFB) | **0** (replaced before later-frame sample) |
| Live `efbCopies` | ~6 concurrent (replaced each present) |
| Userdata SHA | Unchanged before/after test NAND runs |

**Natural producer/consumer on TR1:** **none found.** Generations are created and sampled in the same present, then replaced. Synthetic multi-frame history stress was **not** added — A2g retain selftest already covers cross-frame MATCH; natural TR1 shows no lifetime window that would need a longer synthetic chain.

**Reproduce:**

```bash
./tools/setup_a2g_test_nand.sh
SCR_A2G_NATURAL_TRACE=1 SCR_A2G_SELFTEST=0 ./out/SonicColorsRecomp \
  --data game/SNCP8P --skip-launcher --nobox --mute --perf --scale 3 --60fps \
  --nand out/test_nand --input-script tools/a2g_tr1_enter.txt --music-debug
```

**Next:** Other stages / effects-heavy scenes if TR1’s mip-chain-dominated EFB pattern is not representative — still no scene-wide / no interp / no unique-FPS. Do **not** treat synthetic retain as natural.

### Approach A3b — camera-pose interpolation + scratch rendering (2026-11-21)

Opt-in only. **No second XFB, no unique-FPS claim, no skeletal interpolation.**

| Switch | Role |
|--------|------|
| `SCR_A3B_CAMERA_INTERP=1` | Capture consecutive camera poses; scratch-only view delta |
| `SCR_A3B_CAMERA_ALPHA` | Interpolation α ∈ [0,1] (default **0.5**) |
| `SCR_A3B_FORCE_VIEW_DX` | When live views are identical, synthesize +X camera translation for midpoint proof (default off) |

Prefer `SCR_A1B_POSE_CAPTURE=1` together with A3b so seq/proj/view pairing uses A1b.

#### View-matrix semantics

- Captured view = A1b first XF `LoadXF` of **PNMTX0** in the XFB frame (fallback: live XF row 0 at XFB).
- Convention: guest **3×4 world-to-view**, row-major, column vectors (`out = R·p + t`). Camera-to-world = rigid inverse.
- Model-view matrices in XF are typically `View * Model`. Camera change uses left-multiply:
  - \(V_\alpha\) = interpolate via camWorld TRS (lerp T + quat slerp), then invert
  - \(D = V_\alpha · V_0^{-1}\)
  - \(M' = D · M\) for GX_PNMTX0..9 (rows 0,3,…,27)
- Projection / viewport: captured; **projection changes invalidate** interpolation (`fail` incl. `ProjChange`).
- Do **not** element-wise lerp view matrix entries. Fail closed on shear / reflection / non-uniform scale / cuts / missing poses.

#### Scratch path

1. Primary A2f live-vs-scratch MATCH runs with camera suspended (like A3a).
2. Probes: α=0 (identity delta → MATCH), α=1, α=configured.
3. Archived matrices immutable; live guest XF / camera / EFB untouched; PE IRQs suppressed.

#### Validation

| Test | Result |
|------|--------|
| Math unit (`scr_a3b_camera_math_test`) | OK |
| A — α=0 endpoint | MATCH + exercised (`phase27_a3b_force_dx.log`) |
| B/C — FORCE_VIEW_DX=8 | α=1 DIFF; α=0.5 midpoint distinct |
| TR1 pose ring | Smooth `viewT` motion with `fail=000`; large jumps `fail=020` Cut (`phase27_a3b_tr1_view.log`) |
| A2d/A2e/A2f | Still MATCH; capture-off ~60 Hz |

**Coverage:** GX_PNMTX0..9 only. Full TR1 scene archive still incomplete without A3c budgets — natural 3D midpoint on env geometry is A3c.

**Not claimed:** full-scene camera interp readiness; intermediate XFB; unique FPS.

### Approach A3c — coherent TR1 environment capture + natural camera interp (2026-11-21)

Opt-in only. Extends A3b to a **bounded, camera-sensitive TR1 environment subset**. **No second XFB, no unique-FPS claim, no skeletal / player-body work.**

| Switch | Role |
|--------|------|
| `SCR_A3C_ENV_CAPTURE=1` | Classify env/UI/skinned draws; env row mask; readiness |
| `SCR_A3C_ENV_INTERP=1` | Natural-pose scratch probes on `A3cEnv` archives (no `FORCE_VIEW_DX`) |
| `SCR_A3C_PROBE_LIMIT` | Cap expensive probe sets (default **4**) |
| (+ A2b/A2c/A3a/A3b/A1b) | FIFO archive, scratch replay, draw attr, camera ring |

#### Selected environment group

- **Kind:** static / single-matrix world geometry (`A3cKind_Env`) — DL or larger non-UI draws; excludes HUD (`vat≥5` tiny quads), skinned multi-row actors, player candidates.
- **Family:** `A2cFamily_A3cEnv` — raised select bounds (≤800 draws, ≤512 KiB pass) when A3c flags on.
- **Budgets (A3c-justified):** cmd 8 MiB, resources 2048 / 24 MiB. A3a store raised to **1536** in A3d (overflow tallied); still far below busy TR1 ~30k draws. Default A2d–A2f paths unchanged when A3c off.
- **Coherence:** pass is a contiguous archived GX submission with closed deps (`reqUnres=0`), EFB seed, and exact live/scratch MATCH before probes.

#### Transform rules

| Matrix class | Rule |
|--------------|------|
| Guest model-view (env / PNMTX0..9) | \(M' = D · M\) with \(D = V_\alpha · V_{\mathrm{base}}^{-1}\) |
| Archive base pose | TR1 archives embed **current** view → `baseIsPrev=false` (\(V_{\mathrm{base}}=V_{\mathrm{curr}}\)); α=1 is identity |
| A3b FORCE_DX / prev-pose archives | `baseIsPrev=true` (\(V_{\mathrm{base}}=V_{\mathrm{prev}}\)) |
| XF LoadXF during scratch | Re-apply δ **once per load** via `A3b_OnXfLoadIsolation` (archived bytes immutable) |
| Skinned / unknown / UI | Not in env group; probes use PNMTX0..9 so XF reloads are covered |
| Projection | Unchanged; proj/cam-id/cut/invalid → fail closed |

#### A3c.1 — endpoint reference semantics (2026-11-21)

**Root cause of apparent α=0 “asymmetry”:** the archive is frame \(N{+}1\) (embeds \(V_{\mathrm{curr}}\)). Comparing α=0 (previous camera on that archive) to the archive’s own live image **must DIFF** — camera-only experiment on unchanged geometry, **not** a failed previous-frame endpoint vs live \(N\).

Logs label `archive_frame` / `reference_frame` / `camera_frame` / `alpha`.

| Test | Semantics | Expectation |
|------|-----------|-------------|
| **A** identity | Same archive, camera suspended | Exact colour+depth MATCH vs live |
| **B** α=1 | Current pose on archive (\(D=I\)) | Exact MATCH; `applies=1`, XF hooks once each |
| **C** α=0 | Previous camera on **current** archive | DIFF from archive baseline when `geomUnchanged`; **not** vs live \(N\) |
| **D** prior identity | Previous A3cEnv archive’s Test A | Exact MATCH when that archive was accepted |
| **Mid** α=0.5 | Natural midpoint | Colour and/or depth DIFF+deterministic; `depthClass` |

**Depth classes:** `expected_camera_motion`, `depth_only_camera_motion`, `color_moved_depth_stable`, `geom_changed_inconclusive`. Mid depth need not equal either endpoint.

#### Validation (`out/phase28_a3c1_tr1b.log`)

| Result | Evidence |
|--------|----------|
| Test A/B MATCH | xfb=926 identity + α=1; `applies=1 xfHooks=8` |
| Test C camera-only DIFF | `geomUnchanged=1 camDist≈3.08` — explicit non-live-\(N\) |
| Test D | Prior archive 926 identity retained |
| Test Mid | `depthClass=expected_camera_motion`, `camLerp=1`, `viewMidFracX≈0.49` |
| Depth-only mid | `depth_only_camera_motion` classified (not a failure) |
| Math | base=\(V_{\mathrm{curr}}\) identity / α=0 / double-apply in unit test |
| Perf | Flags-off ~50–56 Hz; probe sets ~15–22 Hz; `SCR_A3C_PROBE_LIMIT` + skip A3b on A3cEnv |

**Not claimed:** full TR1 scene; player/skeletal interp; second XFB; unique FPS; native Windows GPU.

### Approach A3d — full-scene GX archive coverage audit (2026-11-21)

Opt-in diagnostics. Establishes **how much** of a real frame A2/A3 can observe, archive, and (where selected) exact-match replay. **No second XFB, no unique-FPS claim, no skeletal interpolation.**

| Switch | Role |
|--------|------|
| `SCR_A3D_SCENE_COVERAGE=1` | Per-XFB coverage report + category histogram + overlay |
| (+ `SCR_A3A_DRAW_ATTR`) | Draw store / overflow categories / PNMTXIDX attribution |
| (+ `SCR_A2B_FIFO_CAPTURE`) | Archive completeness (`reqUnres`, trunc, flags) |
| (+ `SCR_A2C_SCRATCH_REPLAY`) | Optional `A3d_NoteReplay` when a family MATCH/ready |

#### Coverage vocabulary

| Term | Meaning |
|------|---------|
| Observed | Draws/resources seen this XFB (`A3a drawCount`, A2b inventory) |
| Captured | Retained in A3a `draws[]` / A2b buffers (may still be incomplete) |
| Complete | Captured with `reqUnres=0` and no Incomplete/trunc |
| Replayable | A2c selected a ready pass (family-specific) |
| Exact-match validated | Live vs scratch colour+depth MATCH for that family |
| Interpolatable | Stable transform attribution suitable for future interp |

#### Category matrix (evidence)

| Category | Title/menu | Early TR1 (quiet) | Busy TR1 |
|----------|------------|-------------------|----------|
| Static environment | rare | ~45 single-mtx, often `SameObject` | Dominant; many uncapped |
| Moving environment | rare | present on first appear frames | Present; needs corr |
| Player (skinned cand.) | 0 | **1** (`skinP`, plyCand) | Many candidates; ID unstable |
| Other skinned | 0 | **~51** multi-row | Overflow + uncapped |
| Particles / tiny | ~1–7 | ~1–51 | Large uncapped set |
| Transparency / order | archived in FIFO order when complete | same | Order preserved only while A2b complete |
| HUD / UI | **~69** vat≥5 quads | **~69** | Present; A2e MATCH on selected multitex |
| EFB feedback | seed + copies when `efbIn` | same | A2f MATCH on selected; natural cross-frame still 0 (A2g) |
| Other GX state | CP/XF/BP/TEV via A2b when complete | same | Resource **cap 2048** → incomplete on densest frames |

**Quantitative (A3d live):** title ~70/70 (100%) complete; early TR1 **167/167** complete with skinned mix; busy prior peak **~31k** observed with A3a store drop and A2b `deps=2048` — **not** full-scene complete.

**Exact MATCH logs:** `out/phase29_a3d_exact_title.log`, `out/phase29_a3d_tr1_cover.log` (A2e/A2f). A3c env identity remains `phase28_a3c1_tr1b.log`.

**Perf:** `SCR_A3D_SCENE_COVERAGE` alone ≈ flags-off (~60 Hz). Cost is A2b/A3a capture under load. Dumps bounded; disabled → quiet.

**Not claimed:** full-scene coverage; player bone interp; second XFB; unique FPS; native Windows GPU (**UNVERIFIED**).

### Approach A3e — dense-frame archive scalability + player palette (2026-11-21)

Opt-in only. Raises A2b/A3a heap budgets for busy TR1, soft-arms capture to avoid stage-load hangs on slow GPUs, and captures a stable player bone-palette identity across consecutive frames. **No interpolation, no second XFB, no unique-FPS claim.**

| Switch | Role |
|--------|------|
| `SCR_A3E_DENSE=1` | Dense A2b/A3a caps (`res` 16384 / 128 MiB, cmd 16 MiB, A3a draws 16384); A2c family `A3e-dense` |
| `SCR_A3E_ARM_ON_DRAWS=N` | Soft-arm A2b until a frame observes ≥N draws (default 150); stage enter also arms |
| `SCR_A3E_PLAYER_PALETTE=1` | Consecutive-frame palette snap for one skinned cand draw (`identityKey`); needs A3a (+A1b when body EA available) |
| `SCR_A2B_MAX_*` / `SCR_A3A_MAX_DRAWS` | Per-budget overrides (still apply when dense) |

**Completeness:** Hitting a hard cap sets `Incomplete` + `rejectedResources` (never silent). Stratified/sampled modes must not report `complete=1`.

**GPU note (Linux/DXVK):** Cursor/agent shells can pollute `LD_LIBRARY_PATH` and break NVIDIA `CreateDevice`. Use [`tools/run_nvidia_clean.sh`](../tools/run_nvidia_clean.sh) (`env -i` + `VK_ICD_FILENAMES=nvidia_icd.json`). Do not fall back to RADV/iGPU for validation.

#### Evidence (RTX 3080 clean env)

| Item | Result | Log |
|------|--------|-----|
| Device | NVIDIA GeForce RTX 3080 | `phase30_a3e_tr1_nv2.log` |
| Early complete | 167/167 draws, 356 res, `complete=1`, A3e-dense MATCH | same |
| Busy complete | cover peak **632/632** @ 651 res; ready/MATCH peak **deps=6933–6934**, pass≈256 KiB, `rej=0`, A3a drop=0 | same + `phase30_a3e_tr1_nv.log` |
| A3e-dense MATCH | colour+depth exact (`colorMis=0` `depthMis=0`) incl. deps≈6933 | `phase30_a3e_tr1_nv*.log` |
| Player palette | `id=66308a11` stable **31** consecutive XFBs; `mtxN=4`; matrices change (`changed=1`); body EA still 0 (PARTIAL ownership) | `phase30_a3e_tr1_nv2.log` |
| Soft-arm / watchdog | Armed at draws=167; **0** watchdog hangs on NVIDIA | same |
| Flags-off perf | ~60 Hz sim/xfb on RTX 3080 | `phase30_a3e_perf_off_nv.log` |
| Exact title MATCH | A2f-efbfb MATCH preserved | `phase30_a3e_exact_nv.log` |

**Limits:** Peak observed draws under dense soft-arm still below prior ~31k uncapped peaks (soft-arm + host cost); body/shell EA often unset without A1b latch; denser-than-cap scenes still Incomplete (honest). Native Windows GPU **UNVERIFIED**.

**Not claimed:** full ~31k-draw busy completeness; skeletal interpolation; second XFB; unique FPS.

### Approach A3f — player draw ownership + skeletal-palette provenance (2026-11-21)

Opt-in only. Establishes an evidence-backed link from the guest player instance to draw-time XF bone matrices. **No interpolation, no second XFB, no unique-FPS claim.**

| Switch | Role |
|--------|------|
| `SCR_A3F_PLAYER_TRACE=1` | Staged ownership report (candidate / guest / body / draw / space / …) |
| `SCR_A3F_PALETTE_CAPTURE=1` | 64-deep draw-time palette ring (`structKey` + body EA) |
| `SCR_A3F_DUMP=1` | Denser bounded logs |
| (+ `SCR_A3A_DRAW_ATTR`, A1b auto-on) | Draw PNMTXIDX + shell→body identity |

#### Ownership chain

```
PlayerGetPos / PlayerGetWorldMtxPtr / BoostPluginTick(r4)
  → shell → +0x28 → +0x84 → body
  → BodyGetWorldMtx (fn_80053718): refresh body+0x0C if dirty; pos at +0x168
  → GX draw: per-vertex PNMTXIDX → XF 3×4 model×view at draw time
  → A3f: prefer posMtxDir + mtxN≥2 nearest to V·playerPos (eye space)
```

#### Evidence (RTX 3080, `tools/run_nvidia_clean.sh` + `a2g_tr1_enter.txt`)

| Item | Status | Notes |
|------|--------|-------|
| Device | PASS | NVIDIA GeForce RTX 3080 |
| Guest player shell/body | PASS | `80b58b00` / `90f9c6c0`; `BodyGetWorldMtx` refreshes >0 |
| Candidate `66308a11` | **REJECTED** | Pre-gameplay only; not eye-nearest skeletal in `stg110` |
| Draw→player ownership | PASS | bestDist≈0.4–1.0; body EA + refresh + multi-row direct |
| Matrix rows / PNMTXIDX | PASS | e.g. 0/3/6/9/12 (stride-3 bone indices); used by verts |
| Coordinate space | PASS | `modelViewBone` (GX model×view); not world `+0x0C` |
| Palette complete (per draw) | PASS | All PNMTXIDX of that draw stored; **not** full Sonic skeleton |
| Consecutive correspondence | PASS/PARTIAL | `structKey`+body (`identityKey` churns with geomSig) |
| Animation coverage | PASS | walk/jump/boost/camera via input script |
| Flags-off / A3f+A3a title | PASS | ~60 Hz; underruns≈0 after settle |
| A2f exact MATCH | PASS | preserved |
| Native Windows GPU | UNVERIFIED | |

Log: `out/phase31_a3f_tr1_dense_nv.log`. Use dense A3a caps for busy TR1 or player meshes may miss the 1536 store.

**Not claimed:** complete character skeletal palette; single stable mesh ID for all Sonic draws; interpolation.

### Approach A3g — player multi-draw pose aggregation + hierarchy (2026-11-23)

Opt-in. Aggregates **all** eye-near multi-row direct PNMTX draws for the verified A3f player instance into one per-frame pose. Reconstructs what hierarchy evidence allows (view + body); does **not** invent a bone tree. **No interpolation / second XFB / unique-FPS.**

| Switch | Role |
|--------|------|
| `SCR_A3G_POSE_AGGREGATE=1` | Multi-draw aggregation ring (**768** draws / **2048** obs as of A3h) |
| `SCR_A3G_HIERARCHY_TRACE=1` | View invert → modelApprox; View×BodyWorld root probe |
| `SCR_A3G_POSE_DUMP=1` | Denser bounded logs |
| (+ A3a / A1b / dense A3a) | Draw store + shell→body identity |

#### Identity scheme

| Layer | Key |
|-------|-----|
| Player instance | `hash(shellEa, bodyEa)` — primary; survives geomSig churn |
| Draw | `structKey` (VCD/array/prim/vat/vtx/rows — **no** geomSig) |
| Transform obs | `obsKey = hash(structKey, rowIdx)` — temporal correspondence |
| Geometry | `geomSig` recorded but **not** used as identity |

Membership: `posMtxDir && mtxN≥2` and view-space bone T within **12** of `V·playerPos`. When candidates exceed the draw cap, **nearest** draws are kept; overflow counted.

#### Duplicate policy

| Signal | Meaning |
|--------|---------|
| Same XF `rowIdx` in different draws | `DuplicateRow` — slot reuse, not proof of same bone |
| Same `contentHash` across draws | `DuplicateHash` — values match; still not sufficient alone |
| Same `obsKey`, different hash | `Conflict` — retained separately |

#### Hierarchy (PARTIAL)

```
View V (A1b first PNMTX0) — PASS
Body world W (body+0x0C) — present; T often ~0 — PARTIAL as root
ModelApprox ≈ inv(V)·M for each obs — PASS when V invertible
Bone parent links — UNRESOLVED (no guest skeleton tree)
RootCandidate (M ≈ V·W) — typically 0 in TR1 (body T mismatch)
```

GX convention: 3×4 row-major, column vectors; draw-time M is **model×view**.

#### Evidence (RTX 3080, `a2g_tr1_enter.txt`, dense A3a)

| Item | Status | Notes (`phase32_a3g_tr1_nv4.log`) |
|------|--------|-----------------------------------|
| Device | PASS | NVIDIA GeForce RTX 3080 |
| Multi-draw association | PASS | 128 nearest of ~646 eye-near skeletal; ovf reported |
| Unique obsKeys | PARTIAL | ~334–369 stored (cap 384); more exist beyond overflow |
| Consecutive same instance | PASS | `samePrev=1` for settled frames |
| Interp-ready (decompose) | PARTIAL | High READY after match; some UNSUP (non-rigid) |
| Full bone hierarchy | FAIL / N/A | Parents unresolved — explicit |
| Flags-off | PASS | ~60 Hz |
| A2e/A2f MATCH | PASS | preserved |
| Native Windows GPU | UNVERIFIED | |

**Not claimed:** complete Sonic skeleton; interpolation-ready full pose; zero overflow on densest frames.

### Approach A3h — guest skeleton hierarchy + GX palette provenance (2026-11-23)

Opt-in. Connects A3g observations to **nw4r::g3d** `ScnMdlSimple` / `ResNode.toParentNode` and indexed-XF guest EAs. **No interpolation.** Full report: `docs/A3H_SKELETON_PALETTE_PROVENANCE.md`.

| Switch | Role |
|--------|------|
| `SCR_A3H_SKELETON_TRACE=1` | ScnMdlSimple + ResNode parent capture |
| `SCR_A3H_PALETTE_MAP=1` | Indexed XF → guest EA / mtxID / row maps |
| `SCR_A3H_HIERARCHY_DUMP=1` | Denser bounded logs |

| Item | Status | Notes (`phase33_a3h_tr1_nv21.log`) |
|------|--------|-------------------------------------|
| ResNode parents (resolved ScnMdls) | PASS | `toParentNode` @ +0x5C; node stride 0xD0 |
| Player Sonic ScnMdl ownership | PARTIAL | High-hit pals often backref-miss; primary often 6/7-node |
| Indexed XF → guest EA/mtxID | PASS | mapped obs up to 1869/XFB |
| A3g completeness | PASS | **646/768+ovf0** (was 128+≈518) |
| `M = V·W` root | UNRESOLVED | unchanged from A3g |
| Flags-off ~60 Hz | PASS | dense diag ~6–8 Hz |
| A2e/A2f MATCH | PASS | |
| Native Windows GPU | UNVERIFIED | |

**Host bug fixed:** `GuestOk` must not authorize `Read32` on non-canonical EAs (e.g. `0x4011fc14`); was misreported as `CameraManagerTick` SIGSEGV.

### Approach A3i — player ScnMdl ownership + CalcWorld/ViewPos provenance (2026-11-23)

Opt-in. Hooks Colors nw4r `ScnMdlSimple` **CalcWorld** (`805B87D0`); joins A3h pals to `this+0xEC`/`+0xF4`. **No interpolation.** Full report: `docs/A3I_PLAYER_MODEL_PROVENANCE.md`.

| Switch | Role |
|--------|------|
| `SCR_A3I_MODEL_OWNERSHIP=1` | CalcWorld `this` ↔ live shell/body |
| `SCR_A3I_CALC_WORLD=1` | WorldMtxArray capture |
| `SCR_A3I_CALC_VIEW=1` | ViewPos join evidence |
| `SCR_A3I_PALETTE_PROVENANCE=1` | A3h pal → ScnMdl/stage |

| Item | Status | Notes |
|------|--------|-------|
| G3dProc @ `805B8DC0` identified | PASS | task1→CalcWorld; task5 ViewPos; **not hooked** |
| CalcWorld `this` under live player | PASS | |
| Body→ScnMdl* pointer | PARTIAL | PaletteMatch only so far |
| High-hit ViewPos→ScnMdl | PARTIAL | e.g. `8098afe0`→`809882e0`; ~624 twin unresolved |
| `M = V·W` | UNRESOLVED | |
| Flags-off ~60 Hz | PASS | |
| Interp readiness | **No** | |

### Approach A3j — dual-palette + ownership provenance (2026-11-23)

Opt-in. Observes via existing CalcWorld hook only (no View/G3dProc override). Joins A3h pals to ViewPos **and** ViewEnv (`+0xFC`) with double-buffer slots. Full report: `docs/A3J_PLAYER_MODEL_AND_PALETTE_PROVENANCE.md`.

| Switch | Role |
|--------|------|
| `SCR_A3J_PLAYER_MODEL_OWNER=1` | Call-time association + CModelImpl/BFS search |
| `SCR_A3J_PALETTE_A_TRACE=1` | ViewPos multi-buffer |
| `SCR_A3J_PALETTE_B_TRACE=1` | ViewEnv / ViewNrm |
| `SCR_A3J_ROOT_COMPOSITION=1` | Body/world/view T samples |

| Item | Status | Notes |
|------|--------|-------|
| Group A `8098afe0`/`8098d420` | PASS | ViewPos slots of `809882e0` |
| Group B `80992ee0`/`80995320` | PASS | ViewEnv slots of **same** ScnMdl |
| Call-time player↔ScnMdl | PASS | Stored body pointer still UNRESOLVED |
| `M = V·W` | UNRESOLVED | closed in A3k via \(\hat{V}\) |
| Flags-off ~60 Hz | PASS | dense ~30 Hz |
| Interp readiness | **No** | superseded by A3k gate |

### Approach A3k — ownership lifecycle + root/view composition (2026-11-23)

Opt-in. Create-wrap registry (`803C6920`); CalcWorld `this+0x3C` root; `ViewPos=V̂·World`. **No interpolation.** Full report: `docs/A3K_PLAYER_OWNERSHIP_AND_TRANSFORM_COMPOSITION.md`.

| Switch | Role |
|--------|------|
| `SCR_A3K_OWNER_LIFETIME=1` | ModelImpl create + reverse search |
| `SCR_A3K_BODY_TRANSFORM=1` | body `+0x0C` / `+0x168` |
| `SCR_A3K_MODEL_ROOT=1` | ScnMdl `+0x3C` |
| `SCR_A3K_WORLD_VIEW_COMPOSE=1` | World/ViewPos/V̂ residuals |

| Item | Status | Notes |
|------|--------|-------|
| Call-time ownership `809882e0` | PASS | Sufficient for pose ID |
| `CModelImpl+0x1C` | PASS factory / REJECTED for player ScnMdl | |
| Visual root | PASS | `ScnMdl+0x3C`; ≠ body `+0x0C` |
| `ViewPos = V̂·World` | PASS | residual ≈0.002; A1b \(V\) rejected |
| Flags-off ~60 Hz | PASS | instr ~60 Hz TR1 |
| Interp readiness | ownership/transform/temporal PASS; capture PARTIAL | |

### Approach A3l — production-bounded pose capture (2026-11-23)

Opt-in. Coherent World+ViewPos snapshots for the live player model. **No interpolation / no extra XFBs.** Full report: `docs/A3L_PRODUCTION_POSE_CAPTURE.md`.

| Switch | Role |
|--------|------|
| `SCR_POSE_CAPTURE=1` | Bounded 3-slot ring; CalcWorld associate + XFB publish |

| Item | Status | Notes |
|------|--------|-------|
| Call-time ownership | PASS | Same A3k mechanism; no body-stored ScnMdl |
| Visual root `ScnMdl+0x3C` | PASS | Copied into snap |
| Hierarchy | PASS | ResDic 78; in-palette 58; parents A3h |
| `ViewPos = V̂·World` | PASS | `relMax` ≈0.001–0.004 |
| Ring / publication | PASS | Complete-only; wrap tested |
| Capture-on ~60 Hz TR1 | PASS | avg ≈59.9 on RTX 3080 |
| Interp | **Not in A3l** | Snapshot pipeline only |

### Approach A3m — pose qualification + interp readiness design (2026-11-23)

Opt-in validation only. **No interpolation / no extra XFBs.** Full report: `docs/A3M_INTERPOLATION_READINESS_AND_DESIGN.md`.

| Switch | Role |
|--------|------|
| `SCR_POSE_QUALIFY=1` | Pair + matrix-class counters (enables A3l capture) |

| Item | Status | Notes |
|------|--------|-------|
| Pair OK rate TR1 | PASS | 5564/5581 |
| Matrix class | PASS | World Rigid; badCls=0 |
| Camera separation | PASS | World canonical; \(V̂\) separate; A3b XF ≠ \(V̂\) |
| Timing | PASS | XFB-tied; guest ~60 Hz |
| Capture+qualify ~60 Hz | PASS | RTX 3080 |
| Interp implementation | **Not started** | Design READY for separate milestone |

### Approach A3n — first live TR1 Sonic pose interpolation (2026-11-23)

Opt-in. Rigid World + \(V̂\) SLERP → ViewPos' → GX indexed XF. **No extra XFBs / no higher-FPS claim.** Report: `docs/A3N_FIRST_LIVE_POSE_INTERPOLATION.md`.

| Switch | Role |
|--------|------|
| `SCR_POSE_INTERP=1` | Enable consumer + GX override (implies capture) |
| `SCR_POSE_INTERP_ALPHA` | Fixed α (default 0.5 mid-bracket) |
| `SCR_POSE_INTERP_TRACE` / `_VALIDATE` | Bounded diagnostics |

| Item | Status | Notes |
|------|--------|-------|
| 58-node World SLERP | PASS | Rigid only |
| \(V̂\) separate | PASS | Not A3b XF viewMtx |
| ViewPos' = \(V̂'·W'\) | PASS | |
| GX consumption | PASS | CanonAddr ViewPos slots; gxOverrides > 0 |
| Fallback | PASS | Pose_EvaluatePair |
| ~60 Hz guest | PASS | |
| Extra presents / FPS claim | **No** | Same cadence |

### Approach A3o — decoupled presentation + time-driven α (2026-11-23)

Opt-in. Scheduler in `PaceUncappedHost` (`--frame-rate 0`); time-driven α; mid unique via A2b/A2c scratch replay → dedicated mid XFB. **Does not claim production 2× unique FPS.** Report: `docs/A3O_DECOUPLED_PRESENTATION.md`.

| Switch | Role |
|--------|------|
| `SCR_DECOUPLED_PRESENT=1` | Scheduler + time-driven PoseInterp |
| `SCR_DECOUPLED_PRESENT_RATE` | Default 2 |
| `SCR_PRESENT_TRACE` / `SCR_PRESENT_LATENCY_MS` | Diagnostics / delay |
| `SCR_A2B_FIFO_CAPTURE` (+ dense) | Required for unique mid |

| Item | Status | Notes |
|------|--------|-------|
| Guest sim ~60 (no dense A2b) | PASS | Audio/gameplay unchanged |
| Time-driven α | PASS | Bracket `hostTicks`; no extrapolate |
| ~120 present_calls / ~60 unique_xfb | PASS | Extras = duplicate pace when mid unavailable |
| Unique mid render @ 2× | **FAIL** | Path implemented; dense archive eats wait headroom |
| Duplicate ≠ unique | PASS | `Render_PresentScratchUniqueMid` only counts mid |
| Approach A guest redraw | Rejected | Unsafe |
| Win GPU | UNVERIFIED | |

### Approach A3p — production archive throughput (2026-11-23)

Opt-in lean capture (`SCR_A2B_PROD` / auto with decoupled). Restores ~60 Hz sim with armed dense TR1 archives. Unique mid still scheduling-limited. Report: `docs/A3P_PRODUCTION_ARCHIVE_AND_REPLAY.md`.

| Switch | Role |
|--------|------|
| `SCR_A2B_PROD=1` | Lean capture (closure/EFB only when armed; sample-fp cache) |
| `SCR_A2B_PROFILE=1` | Bounded `A2bProf` stage timers |
| `SCR_DECOUPLED_PRESENT=1` | Implies prod capture |

| Item | Status | Notes |
|------|--------|-------|
| Soft-arm without 35 Hz tax | PASS | Closure+EFB gated on `CaptureActive` |
| Armed dense capture @ ~60 Hz | PASS | RTX 3080 TR1 |
| Sustained ~1 unique mid / guest update | **FAIL** | Full-scene replay vs pace wait |
| Distinct mid hashes when UNIQUE | PASS | Sparse samples |
| Full-scene mid camera | PARTIAL | `pose=0` on logged UNIQUEs (see A3q) |
| Win GPU | UNVERIFIED | |

### Approach A3v — production player composite (2026-11-23)

Truncation plan + pre-decode skip + SyncGPU-excluded soft budget. Report: `docs/A3V_PRODUCTION_PLAYER_COMPOSITE.md`.

| Item | Status | Notes |
|------|--------|-------|
| Reusable plan window | PASS | `[fifoOff,playerCmdEnd)`; O(1) |
| Mid CPU vs A3u ~4.5 ms | PASS | **~1.6–1.8 ms** (skip before decode) |
| Soft unique_mid @60 Hz | PARTIAL | **~4–10/s** (peak ~9.7); not 60 |
| 6–8/s diagnosis | PASS | EMA+SyncGPU+residual wait |
| Interleaved occlusion on mid | **FAIL** | ~23k skipped; sample-held |
| 60+60 / full-scene 2× | **FAIL** | env sample-held |
| Win GPU | UNVERIFIED | MinGW link OK |

### Approach A3u — player-only mid compositing (2026-11-23)

Retained pre-player EFB colour+depth + ViewPos-owned Sonic replay for extra mids (sample-held environment/camera). Opt-in `SCR_A3U_PLAYER_COMPOSITE`. Report: `docs/A3U_PLAYER_ONLY_MID_COMPOSITING.md`.

| Item | Status | Notes |
|------|--------|-------|
| Bg without old Sonic + depth | PASS | Capture before first ViewPos XF |
| Mid GPU vs A3t 14–20 ms | PASS | ~1.3–1.9 ms accepted player pass |
| Soft budget sim ~60 | PASS | unique_mid ~6–8/s poseOk+gx |
| Post-player in mid | **FAIL** | ~23k draws after Sonic omitted |
| 60+60 / full-scene 2× | **FAIL** | retained-env + Sonic only |
| Win GPU | UNVERIFIED | MinGW link OK |

### Approach A3t — D3D11 submission optimisation (2026-11-23)

Profiled SCR `Flush()` (host draw submit, not `ID3D11DeviceContext::Flush`). Prep Fill+GetTexture ≈12–15 ms; full scratch GPU ≈14–20 ms (async timestamps). Report: `docs/A3T_D3D11_SUBMISSION_OPTIMISATION.md`.

| Item | Status | Notes |
|------|--------|-------|
| CPU Flush &lt;~8 ms | **FAIL** | prep remains ~12 ms |
| Full-scene GPU measured | PASS | ~14–20 ms mid (≠ blit) |
| Soft budget sim ~60 | PASS | unique_mid ~9–10/s |
| 60+60 unique | **FAIL** | GPU ceiling |
| Win GPU | UNVERIFIED | DXVK Linux evidence |

### Approach A3s — cached / async GX replay (2026-11-23)

Profiled mid `GX_ReplayCommands`: Flush dominates (~14–19 ms); decode ~2 ms. Shipped partial XF + Flush bind-cache + iso lockless pose; declined full predecoded plan / deferred CL / async worker. Report: `docs/A3S_CACHED_AND_ASYNC_GX_REPLAY.md`.

| Item | Status | Notes |
|------|--------|-------|
| Mid critical path &lt;~8 ms | **FAIL** | Still ~17–30 ms dense TR1 |
| Soft budget sim ~60 | PASS | unique_mid ~5/s poseOk+gx |
| Ignore-budget 1:1 | PARTIAL | ~20–27 Hz |
| 60+60 unique | **FAIL** | Flush / full-scene cost |
| Win GPU | UNVERIFIED | MinGW link OK |

### Approach A3r — sustained unique mid throughput (2026-11-23)

Production mid scheduling on the A3q-correct path. Report: `docs/A3R_SUSTAINED_UNIQUE_RENDER_THROUGHPUT.md`.

| Switch | Role |
|--------|------|
| `SCR_MID_IGNORE_BUDGET=1` | Force mid when soft budget would skip (may cut sim Hz) |
| `SCR_MID_HASH=1` | CPU every-pixel mid hash (off; expensive) |
| `SCR_MID_PROFILE=1` | Bounded mid timing |
| `SCR_A3E_MAX_FIFO_DRAWS` | A3e FIFO `drawCount` select ceiling (default 32768) |

| Item | Status | Notes |
|------|--------|-------|
| 16384 FIFO select ceiling | PASS | Was A3e select on `A2b_NoteDraw`; default 32768 |
| Mid without TRACE | PASS | Guest pace enter + soft budget |
| Sim ~60 Hz (default) | PASS | |
| Unique mid ~10/s poseOk+gx | PASS | Dense TR1 RTX 3080 |
| ~60 mid/s @ 60 sim | **FAIL** | Mid ≈17–21 ms replay |
| Ignore-budget 1:1 | PARTIAL | ~30 sim + ~30 mid |
| Win GPU | UNVERIFIED | |

### Approach A3q — mid pose injection + camera consistency (2026-11-23)

Correctness milestone: scratch UNIQUE consumes A3n pose; coherent mid camera policy. Report: `docs/A3Q_MID_REPLAY_POSE_AND_CAMERA.md`.

| Switch | Role |
|--------|------|
| `SCR_MID_POSE_TRACE=1` | Bounded MidPoseTrace; `poseOk` bool; sparse guest force-mid |
| `SCR_MID_CAMERA_TRACE=1` | Same enable as pose trace |

| Item | Status | Notes |
|------|--------|-------|
| `pose=` / `poseOk` meaning | PASS | Bool: BuildForHostTime/BuildAtAlpha published |
| UNIQUE mid poseOk=1 + gx>0 | PASS | nodes=58; ViewPos `8098afe0`; gx=110–220 |
| Env / terrain mid view | PASS (policy) | Archived sample-held; not A3b XF |
| Sonic mid view | PASS | `ViewPos'=V̂'·World'` |
| CamCut / pair reject | PASS | fail-closed `poseOk=0` |
| A3p ~60 Hz capture | PASS | Sparse force-mid ~64 present/s |
| Sustained 2× unique | FAIL | Explicit non-goal |
| Win GPU | UNVERIFIED | |

### Approach A3a — draw-level transform attribution + scratch substitution (2026-11-21)

Opt-in diagnostics only. **No interpolation, no second XFB, no unique-FPS claim.**

| Switch | Role |
|--------|------|
| `SCR_A3A_DRAW_ATTR=1` | Per-draw PNMTXIDX set + XF 3×4 samples + cross-frame identity |
| `SCR_A3A_MATRIX_OVERRIDE=1` | Scratch-isolation XF row rewrite (live XF untouched) |
| `SCR_A3A_OVERRIDE_MODE` | `noop` (identical write) or `tx` (add `SCR_A3A_OVERRIDE_DX/Y/Z`) |
| `SCR_A3A_OVERRIDE_ROW` | PNMTXIDX row (0..63); omit for auto from skinned candidate |

#### GX matrix selection (verified in this runtime)

- VCD bit0 (`posMtxIdx`): each vertex carries a **PNMTXIDX** (0..63).
- Else default = `XF_MATINDEX_A & 63` (not “last LoadXF before draw”).
- PNMTXIDX is a **row index** into XF mem: matrix floats at `xfmem[row*4 .. row*4+11]` (3 rows × 4).
- Hardware slots GX_PNMTX0..9 ↔ rows 0,3,6,…,27. Skinned draws use multiple rows per primitive.
- VS: `pos = mul(xrow(pidx..pidx+2), float4(pos,1))` (`shadergen.cpp`).
- A1c’s 10-slot load log is **insufficient** alone for skinned gameplay; A3a records the **actual referenced row set** per draw.

#### Draw record / correspondence

Identity key = VCD + array base/stride + prim/vat/vtxCount + geomSig + **row pattern** (not matrix hash / slot alone).

| Kind | Meaning |
|------|---------|
| SameObject | Stable identity; matrix contents changed |
| SameStructure | Stable identity; matrices unchanged |
| Ambiguous | Multiple prev hits for one key |
| Appeared / Disappeared | Unmatched |

TR1 evidence (`out/phase26_a3a_tr1_attr2.log`): skinned candidate `id=66308a11` (prim=2, vtx=42, `posMtxDir=1`, `mtxN=4`, array `10b997e0`) persists with `corr=SameObject`; bone rows **9/12/15/18** show frame-to-frame `candΔ`. Busy frames exceed the 256-draw store cap (`drop` tallied).

#### Sonic / camera mapping

- A1b `player=ok` in TR1 (`body=90f9c6c0`) but `body+0x168` stayed ~(0,1,0) and `body+0x0C` identity — matches prior A1b dirty-flag finding; **not** a reliable world translation alone.
- Camera/view: A1b `viewMtx` / first XF PNMTX0 load; `viewT` moves during TR1.
- Best GX link today: **multi-row PNMTXIDX skinned draws** with stable identity + moving bone Ts (e.g. rows 12/15), not a single PNMTX slot index.

#### Scratch substitution

| Test | Result |
|------|--------|
| A — noop row0 | `applies>0`, `xfHooks>0`, base hash == ovr hash, A2f still **MATCH** (`phase26_a3a_testA.log`) |
| B — tx +40 on row0 | Exercised; A2e-multitex base≠ovr (**DIFF** expected); primary live-vs-scratch MATCH unchanged (`phase26_a3a_testB.log`) |

Override applies only under `Render_ReplayIsolationActive`; primary A2f compare suspends it.

#### Interpolation feasibility (no implementation)

| Topic | Assessment |
|-------|------------|
| Element-wise matrix lerp | **Unsafe** for bones (shear / non-rigid); prefer TRS decompose |
| Player | Multi-bone PNMTXIDX set — need consistent bone set across frames |
| Camera | A1b view + XF proj/viewport sufficient for a camera-only prototype |
| Visibility | Draws appear/disappear; ambiguous keys must stay unknown |
| **Smallest A3b** | Camera-only view-matrix scrub on a static/UI or paused TR1 archive — **or** single skinned draw with TRS-interp of one confirmed bone row after world-pos refresh is reliable |

### Audio

`PaceUncappedHost` pumps `Sched_RunDue` / `ppc_check_irq` like VI spins so AI DMA/AX stay fed. Measured boot-path uncapped underruns/repeats stay near zero and are not worse than `--60fps` on the same host (see `docs/PROGRESS.md` 2026-11-21).

## Spring soft-lock (TR1 WideSpring) — FIXED

See `runtime/debug/spring_60.cpp`.

## Aquarium Park Act 1 opening loop (`stg510`) — FIXED (2026-12-19)

Not a spiral pipe: the opening loop is a DashPanel (set id 3, 900 u/s, 4 s OOC) whose path
state calls the shared path lateral correction `fn_80187880` every step. It snaps the body
back into a shrinking band and writes the lateral velocity as `excess / dt`. At 240 FPS the
lateral velocity alternated ±370 → ±1140 over 22 steps at the loop top until Sonic left the
ground; at 30 FPS the corrections stay under 2 units. See `runtime/debug/path_correct_60.cpp`.
Still different above 30: Sonic keeps more speed round the loop (~700 vs ~450 u/s at the top),
since per-step turning on the loop loses less speed with smaller steps.

## Broader 60 FPS compatibility

[`docs/FRAME_RATE_60FPS_COMPATIBILITY_AUDIT.md`](FRAME_RATE_60FPS_COMPATIBILITY_AUDIT.md).
