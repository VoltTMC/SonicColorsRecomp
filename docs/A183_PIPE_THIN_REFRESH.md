# A183 — PipeGen-only thin refresh

## Flag

`SCR_A183_PIPE_THIN_REFRESH` (default **ON**): when A181 thin keys/tex match but
`pipeGen` differs, `SealPipeline` + thin patch + `VkGx_DrawIndexedImmediate`
instead of full Seal→Assemble.

## Why

Blend/Z/cull changes bump pipeGen without vs/ps/tex identity changes. Full miss
paid Assemble for those draws (~20% thinMiss).

## Evidence

`out/a154_phase/s3_a183_*` / A183-present `pipeThinRefresh=…`.
