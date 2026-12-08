# A177 — Display-list structured replay

## Goal

Match DX11-class unique by cutting nestDecode `CallDisplayList` re-parse cost.
Heavy TR re-executes the same DL bytes many times (`dlDecoded` ≫ top-level FIFO).

## Change

`SCR_A177_DL_REPLAY` (default **ON**):

1. On `CallDisplayList(addr,size)`: FNV-1a hash the guest bytes (skipped once a
   list is marked volatile).
2. **States** (4096 slots, 16-probe): Fingerprint → Ready (compile on 2nd identical
   call) → hit replay; hash mismatch → Volatile (always `RunCommands`, no compile).
3. **Ready hit**: replay IR of CP / XF / indexed XF / BP runs / draws — no opcode scan.
4. Nested `0x40` ignored; unknown opcodes refuse compile.

Apply/Draw semantics unchanged. High hit rate alone does not yield unique60 — BP/draw
work inside replay remains.

## Stats

`A177-present: hitPct=… compiles=… hashMs=… compileMs=… replayMs=…`

## Opt-out

`SCR_A177_DL_REPLAY=0`
