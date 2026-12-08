# A188 — NativeBP mat/pipe generation skip under A187

When `SCR_A188_BP_GEN_SKIP` is on (default follows A187; A187 itself default OFF),
`NativeBP::CommitReg` still updates register values and semantics but does **not**
bump `materialGeneration` / `pipelineGeneration`.

Flush under A187+A188:

- Rebuilds pipeline/material snaps + shader keys from **live** BP (A111 gen reuse
  disabled while gens are frozen).
- May reuse A140 **tex** sticky when tex gen + cache identity match.

`SCR_A188_BP_GEN_SKIP=0` restores always-bump (needed if forcing A187 without
wanting frozen gens).

Gate: landed with A187; mid≥60 not held — see `A187_GX_IMMEDIATE_VULKAN.md`.
