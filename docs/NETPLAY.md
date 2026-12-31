# Netplay — player-state sync (proof of concept)

Experimental: every build has it (CMake `SCR_ONLINE`, on by default), and it does nothing until
the player turns it on (`[Netplay] enabled = 1`, or `SCR_NET_MODE` in the environment). `mode`
alone, for example from an older `config.ini`, does not start it.

SMOO-style: each player runs their own game and only **player state** goes over the
network. Nothing received is written into the game yet, and other players are not drawn
in the world. They appear only in a text panel at the top right.

Code: [`runtime/net/netplay.cpp`](../runtime/net/netplay.cpp).

## What is sent (up to 60×/s, once per game frame, UDP, 108-byte state packet, protocol v7)

| Field | Source |
|-------|--------|
| position | player body `+0x58` (shell `+0x28` → `+0x84`; `fn_80033C08`, ~111 callers) |
| orientation | body `+0x74` 3×4 matrix, rows; `fn_80053BB0` reads its column 2 as forward |
| stage | `MusicMod_CurrentStage()` (`stg110`, …) |
| in-stage flag | a player hook (mainly `PlayerGetPosPtr` `fn_80033C08`) fired in the last 60 sim frames |
| name, random session id, sequence, sim frame | — |
| colour | `[Netplay] color`: 0xRRGGBB with bit 24 set; 0 = automatic (a hue from the session id) |
| session key | FNV-1a of `[Netplay] password`, 0 = none |

Topology: one game **hosts** (binds the UDP port, relays every client's packets to the
other clients). The others **join** it. Players silent for 5 s are dropped. Only the
host needs a reachable port (port-forward UDP for internet play).

### Body layout corrections (from the decomp, `text_8003061C.c` / `text_80046CB8.c`)

FRAME_RATE.md A1b treats `+0x168` as position and `+0x0C` as a 3×4 world matrix. Both are wrong:

- `+0x168` is what `fn_80033C34` copies, and it reads (0, 1, 0) on flat ground: an up vector.
  That function only runs during jumps.
- `+0x0C` is a Vec3: `fn_800533E8` stores `fn_800197B4(+0xA4, +0xB0)`, which is a
  paired-single vector add, through `fn_800165BC`, a Vec3 copy.
- `+0x74`…`+0xA3` is a 3×4 matrix: `fn_803C056C(out, body+0x74, col)` reads one column.

## Settings

Player-facing setup and connection help: [MULTIPLAYER.md](MULTIPLAYER.md). The Online tab
shows the host's LAN address (`Netplay_LanAddress`: a UDP `connect` to TEST-NET-1 picks the
default route's local address, and sends no packet) and a short how-to-connect guide.

Settings → **Online** in the launcher, and in the in-game settings menu, where changes apply
on the next start: mode, name, host address, port and your colour (presets or any colour).
The colour is your marker and your Sonic's fur colour in everyone else's game. Your own
ghost (`SCR_NET_GHOST=1`) uses it too, and so does your own Sonic on your
screen. With an automatic colour, your own Sonic stays blue.

`config.ini`:

```ini
[Netplay]
; experimental online play: 0 (default) or 1
enabled = 1
; mode: off | host | join (client works too)
mode = host
; address (join only): host name or IP, optionally host:port
address =
port = 27020
name = Player
; RRGGBB hex, or auto
color = auto
```

Environment overrides (for a second copy on the same PC): `SCR_NET_MODE`, `SCR_NET_ADDR`,
`SCR_NET_PORT`, `SCR_NET_NAME`, `SCR_NET_COLOR` (RRGGBB or auto).

## Testing two copies on one PC

```bash
SCR_NET_MODE=host SCR_NET_NAME=Host ./out/SonicColorsRecomp
SCR_NET_MODE=join SCR_NET_ADDR=127.0.0.1 SCR_NET_NAME=Guest ./out/SonicColorsRecomp
```

Expect: each panel lists the other player. In the same stage, you should see their
position change, a facing angle, and the distance between you. Log lines start with `[NET]`.

## World markers

Other players in the same stage get a coloured dot with their name and distance, drawn
over the game image. When they are off screen or behind the camera, the dot sits on the
image edge, pointing their way.

- **View matrix**: from Sonic's own model, the A3n `V̂` derivation:
  `ViewPos[0] · inverse(World[0])` of the `ScnMdlSimple` (+0xEC World, +0xF4 ViewPos,
  +0x101 slot, +0x102 count). The model is picked in the `ScnMdlSimpleCalcWorld` hook: the
  skinned model (32–256 bones) whose root bone is nearest the local player. It is read at sim
  frame end and must be a rigid rotation.
- **Projection**: the last perspective `XF_PROJECTION` write (`Render_OnXF`). Orthographic
  (HUD) writes are ignored.
- **Screen**: NDC → `Present_ComputeLetterbox` rectangle. This assumes the 3D viewport fills
  the image, which is true in gameplay.
- `SCR_NET_MARK_SELF=1` draws a white ring and cross on your own Sonic, to check the
  alignment.
- The panel's `camera:` line shows whether the view and projection were found.

## Puppets (animated)

Code: [`runtime/net/netplay_puppet.cpp`](../runtime/net/netplay_puppet.cpp).

- **Draw hook:** nw4r `DrawResMdlDirectly` `fn_805B07D0`. Arguments: r3 &ResMdl,
  r4 ViewPos[] 3×4, r5 ViewNrm[] 3×3, r6 ViewEnv[] 3×4, r7/r8 opa/xlu bytecode,
  r9 replacement, r10 draw mode. It is reached only by 6 plain `bl` calls. Each local
  player-model draw caches its arguments per model and pass. Once per pass per frame, each
  puppet's models are drawn through the original with the puppet's own palettes. The display
  lists fetch bones by indexed XF, so the game renders them with its own materials and lights.
- **Player models:** the body (193 matrices, 78 bones) plus any model whose root lies
  within 1.5× the body's bone extent of the player: the spin ball, two 1-matrix models about
  5 units up (likely the eyes), and a 1-matrix model at the feet.
  - Keys are the FNV-1a hash of the ResMdl name (nw4r rev 11: s32 at +0x48 → length-prefixed
    string; other header offsets are scanned as a fallback), with the low 4 bits set to the
    instance index among same-name models, ordered by root X in player space.
  - Layout keys (`matrices | bones`) collided (three 1-matrix models). Mixing their cached draw
    arguments crashed the draw in `fn_805AC270`. A cached call is now used only while its
    model still has the same ResMdl.
- **Palette sizes:** +0x102 (193 for Sonic) counts the draw/ViewPos matrices only. Node
  mtxIDs go past it (Sonic: up to 212, 20 hierarchy-only nodes), so the World palette
  (and attribs) a puppet copies covers max(mtxID) + 1 entries. Copying only 193 made the
  skin pass read garbage: an "explosion of triangles".
- **Placement reference** of a model is its root bone's palette entry, not entry 0 (which
  can be a hidden bone).
- **Draw order:** a puppet model is drawn right after the same local model in the same pass,
  so the game's material and light state matches. Models the local game is not drawing
  (it drew them last frame) go after the biggest local model of that pass.
- **Camera V = ViewPos[i] · World[i]⁻¹** must use bone (node) entries; two of them must
  agree. Palette entry 0 gave a V that turned with the animation, so the whole puppet turned.
  The panel shows entry 0's error against the bone-derived V.
- **Camera for puppets and markers:** from the largest multi-matrix player model drawn so far
  this frame, else the body's active palette slot. Never from a 1-matrix model: the one at
  the feet gave an offset view, which put the ghost in the floor.
- **Pose packet** (type 2, protocol v4): the body's bone World matrices relative to the player
  (`W_player⁻¹ · World[mtxID]`, ResMdl node-dict order: ResMdl +0x14 → ResDic, ResNode
  +0x10 mtxID), as 12 half floats each. Split so each packet fits one MTU: 24-byte header
  (first, total) + 24 × up to 56 bones, so Sonic's 78 go as 56 + 22. The limit is 128 bones;
  the first build capped it at 60, so no bones were sent at all.
- **Models packet** (type 3, protocol v5): the keys of the player models drawn that frame,
  each with its root relative to the player (12 half floats) and its node-visibility bits
  (16 bytes: ResNode flags +0x14, bit 0x100, node-dict order). It is 16 + 44 × models bytes.
- **Stale models:** a player model whose CalcWorld did not run (this or last frame) is not
  reported as drawn: its palettes are stale. The log prints `[NET] my drawn models: …` on
  changes, with `(stale)` marks.
- **Camera only from current models:** a stale model's ViewPos is from an older camera (your
  body during the ball keeps the take-off frame's). Using it drew puppets where the camera
  was at take-off, so the ghost body vanished whenever you balled up.
- **Replacement (r9):** the vis pointer is at +4 (+0 is 1). Reading +0 by mistake made the
  vis copy a no-op, and the ghost body stayed hidden while you were balled. The body is drawn twice per frame in pass 1,
  with r10 = 2 and r10 = 4. A puppet is drawn once per pass, with the last cached r10.
- **Anchors for models this game is not drawing** (the ghost's body while you are balled):
  "companion" player models, those drawn in frames where the body is shown (body, eyelids,
  mouth), whether shown or hidden this frame. Your hidden body's draw counts: the game sets
  up the character's lighting before it every frame. The first anchor of the frame draws the
  model, with no wait based on last frame's draws, which left one-frame gaps on ball/uncurl. The ball and spin effect leave additive glow state that the next draw
  inherits: the ghost body came out white. With no companion shown, a scene draw is used.
- **Draw mode (r10):** the body is drawn twice per frame, with r10 = 2 and r10 = 4. Bit 4 is
  nw4r DRAWMODE_IGNORE_MATERIAL: it re-draws the mesh with the loaded material. Cached calls
  skip it. Caching it made the ghost body take the previous draw's material: fine after your
  body, white after the spin effect, cyan after the ball.
- **Material snapshot** (`SCR_NET_MATSNAP=1`, off by default; written while suspecting that
  the game changes the body's instance materials during the spin, which turned out to be the
  draw mode): the replacement (r9) also points at the instance's own material copies. On every shown draw, the region those arrays point into (≤ 64 KiB) is
  snapshotted per model. Puppet draws use a per-frame copy in the puppet arena, with every
  pointer into the region relocated, plus their own vis array. The panel shows
  "material-snapshot draws".
- **Scene anchors:** when no player model is drawn (spin ball), the camera comes from a scene
  model (≥ 8 matrices, CalcWorld'd last frame) drawn with its own ViewPos slot, so with the
  main camera. Puppet models this game is not drawing are drawn after such a draw too.
- **Spin ball:** the ball is two separate models, `chr_homing_SD` and
  `eff_sonic_ya_m_spinattack`. The body `chr_Sonic_SD` keeps being drawn, but stale (no
  CalcWorld) and hidden through the draw's replacement argument (r9, nw4r
  DrawResMdlReplacement: +4 u8* vis array, one byte per node id, read by fn_805B0660;
  +0 is 1). A memory diff showed nothing else shared changes (ScnMdl +0x13C goes 0 → 3). The ResNode visibility
  flags never change.
- **Visibility:** the bits sent per model combine ResNode flags (+0x14 & 0x100) and the
  replacement vis byte. Each puppet draw gets a copy of the cached replacement (0x40 bytes)
  whose vis array holds that player's bits. Without it, the ghost's body vanished whenever
  you were in the ball. The ResNode flags are also swapped around the draw. Those flags are in the ResMdl shared by every instance, so
  each puppet draw sets its own bits and restores the local ones afterwards. Without that,
  the ghost's body vanished when you balled up, and showed a stale pose when it did. The log
  prints `[NET] body visible nodes: a -> b` on changes (first 20).
- Both are sent with each state packet (up to 60 Hz) and relayed by the host like state packets.
- **Rebuild:** for each puppet model, copy the local World palette.
  - Body with bones: replace each bone entry with `W_puppet · bone`.
  - Other models: carry the palette rigidly, `W_puppet · rel · World[0]⁻¹ · World`, so the
    root lands where the sender had it (eyes on the head).
  
  - Then, when the model's NodeMix pointer (ScnMdlSimple +0x10C) is set, run the game's
    envelope pass `fn_805AF500` (`EnvelopeWorld`: r3 World, r4 attribs, which it writes,
    so a copy is passed; r5 &ResMdl; r6 NodeMix). CalcWorld runs it after the node pass.
    It rebuilds the skin-blend palette entries (193 − 78 for Sonic) from the bones. Without
    it, those entries kept the local pose and the puppet's limbs twisted.

  Then call the game's CalcView CPU fallback `fn_805AE000` (`CalcViewCpu`: r3 ViewPos, r4
  ViewNrm, r5 World, r6 attribs +0xF0, r7 count, r8 view MTX34*, r9 &ResMdl, r10 ViewEnv).
  It runs `PSMTXConcatArray(V, World)` and then the envelope (skin-blend) step, so the skin
  is computed by the game itself. V comes from this frame's first local player-model draw.
- **Limitations:**
  - A remote model this game has not drawn yet (the other player's ball before you have
    jumped) is a "virtual" model:
    - It is found by name hash in the BRRES files of your own player models (ResMdl +0xC →
      "bres"; root block → "3DModels(NW4R)" dict).
    - It is drawn from the ResMdl alone: "DrawOpa"/"DrawXlu" bytecode from the ResMdl +0x10
      dict, no replacement, rest pose from ResNode +0x70 placed at the sender's root, the
      envelope pass, then CalcView.
    - It has no animation (the ball doesn't spin), until this game draws the model itself;
      from then on it uses the real draw arguments.
    - The panel counts "not-drawn-here draws"; the log names each one once.
  - Bones update at up to 60 Hz; position is smoothed (~30 ms).
- **Smoothing:** bone updates carry their send sequence. Each puppet shows the previous update
  blending into the latest over the measured gap between updates (one update of delay), so
  the animation is continuous at any frame rate. Model roots (drawnRel) blend the same way.
- **Tint** (`SCR_NET_TINT=0` turns it off): each puppet draw is wrapped in writes to BP 0x5D
  (`kBpHostTint`, unused by GX), sent through the gather pipe so they stay in order with the
  game's commands: the player's marker colour as 0xRRGGBB, then 0.
  - `FillPSConstants` puts it in `PSConstants::tint`, mirrored in the native/Vulkan
    `FragmentParams` and `GpuFragmentUbo`, now 592 bytes.
  - Both shader generators recolour blue-dominant pixels (Sonic's fur). Blueness is
    `smoothstep(0.06, 0.2, (b − max(r, g)) / b)`: relative, so shaded fur counts fully
    (an absolute difference left dark and purple-ish fur half blue under a white tint), and the colour moves towards the tint's hue at the
    pixel's own brightness (max channel). Skin, gloves, shoes and eyes keep their colours.
    A plain multiply made a blue Sonic under a yellow tint dark navy.
  - It is part of the constants, so batching and DL-replay matching keep tinted and untinted
    draws apart.
- **Memory:** `0x93D00000`, 3 MiB = 3 frames × 1 MiB (8 puppets at ~45 KiB each; it was 1 MiB at
  `0x93F00000` for 4), bump-allocated per frame. This is high
  MEM2, above the game arena (`0x935E0000`) and the IOS range, which the runtime does not use
  (IOS is emulated on the host).
- `SCR_NET_GHOST=1`: a puppet replaying your own position, bones and models from 1 s ago
  (one-copy test). `SCR_NET_PUPPETS=0` turns puppets off.

### Crash: CalcView jumping through a garbage matrix attribute (fixed)

`FATAL: indirect call to invalid address … (lr=805ae0fc)` in an online session, after a
respawn. CalcView (`fn_805AE000`) calls a per-matrix function from `lbl_807476D0` by each
attribute word's low byte. That table has types 1–6; entries 0 and 7 are null.

Three faults together:
- **Bad player models:** "player models" were picked by distance alone, so rings, dash
  panels, benches, pots and an Egg Pawn near Sonic were counted and sent as drawn models.
  Now only `chr_*` and `eff_sonic*` models count.
- **Stale caches:** every address-keyed cache (ResMdl names, nodes, bone ids, cached calls,
  virtual models, model files, …) outlived the respawn that freed those models, and a stale
  virtual model's NodeMix wrote garbage attributes. Now `ResetModelCaches` runs whenever the
  local body address or Sonic's model changes (the player is lost, body 0, during every reload,
  so this also catches a reload with the same body address), and a cached virtual model's name is checked again before use.
- **No guard:** now `AttribsOk` checks every attribute byte is ≤ 6 before CalcView, and a
  failure skips that puppet model.
- **Second report (old build, other player):** a SIGSEGV in the game's own ScnMdl update
  (`fn_805B74A0` → `fn_805B6B40` → `fn_805B5F50`) after stage changes, with `stg120_sky`, pots
  and MotSpots among his "player models". Most likely the same stale draws corrupting memory
  (garbage display lists can trigger EFB copies to arbitrary addresses). Not proven.

### Audit fixes (2026-12-21)

- In-game Online tab: text fields, the port and the colour picker save on every change but
  offer the restart only when the edit is finished (`IsItemDeactivatedAfterEdit`). The
  "Restart needed" popup used to open after the first character.
- Packets from another protocol version are still dropped, but now logged (once a minute per
  version) and shown in the netplay panel for 10 s.
- Join status reads "connecting to …" until a packet from the host arrives, then
  "connected to …", or "lost the host …" after 5 s of silence. It used to say "joined" at once.
- Up to 8 puppets (was 4), with the arena enlarged to 3 MiB.

Follow-up fixes (protocol v7):
- **Teleports snap:** a move in one update over `kSnapMinDist` (600 units) and over 10× the
  player's average move snaps the puppet instead of gliding.
- **Turning:** whole-puppet turns use quaternion slerp (`netmath::SlerpRot`). Bones and model
  roots blend rotation by slerp and scale and translation linearly (`netmath::BlendM34`); a
  zero, mirrored or sheared matrix falls back to element blending.
  `runtime/net/netplay_math.h` was unit-tested: exact round trips, 180° halfway stays a
  rotation, 90° halfway = 45°, scaled blends exact.
- **Password:** an optional session password (`[Netplay] password`, `SCR_NET_PASSWORD`). The
  state packet carries its FNV-1a hash (`key`; 0 = none). Not encryption.
- **Admission:** the host admits a new address only with a state packet whose key matches,
  while it has fewer than 8 clients, and with a player id not already in the session.
  - It answers a refusal with a reject packet (type 4, 8 bytes; reason 1 wrong password,
    2 full), at most once a second per address. The joiner's panel shows the reason.
  - It processes and relays only admitted clients' packets, each locked to the id it joined with.
  - Joiners accept packets only from the host's address.
- **Sonic's body** (camera and bones) must be a `chr_` model; a skinned enemy at the
  player's feet could qualify before.

Second audit (2026-12-22):
- **Stale Sonic after a respawn:** the puppet code got the last Sonic model the camera was
  derived from, even on frames where it came from the draw hook instead, so right after a
  respawn it re-adopted the old, freed body. Now only a model found that frame is passed, and
  a new player body forgets the old one.
- The password is trimmed the same way from `SCR_NET_PASSWORD` as from config.ini.
- A refusal reason this build doesn't know shows as "refused", not "the session is full".
- A not-yet-drawn model whose file moved is looked up again (it used to stay hidden until the
  next respawn). Its name check uses the same reader as `ModelName`.
- Node visibility uses one node-id rule everywhere: ids under 256 (the puppet's vis copy).

## Not done yet

- Wisp forms, and models that are separate from Sonic's body (if any).
- IPv6, any security or authentication beyond the packet magic.

## Deleted models

The spin ball (`chr_homing_SD`) and its effect (`eff_sonic_ya_m_spinattack`) are created and
deleted with every spin, without a new body or stage. Draw arguments cached from them point into
the model itself (the replacement is ScnMdl +0x144), so they must go when the model does:
`ScnMdlSimpleDtor` (fn_805BA4B0, runs for every nw4r model) calls `ForgetModel`. Before that, a
player still spinning after your own effect was deleted could crash your game (v0.5.9 and older).
Until the game makes the model again, puppets draw it from its ResMdl.
