# A175 — Skip redundant vkCmdBindDescriptorSets

## Change

Under A5l bind-skip, remember the last bound descriptor set + dynamic offsets in
the recording CB. If `AllocDrawDescriptors` returns the same set and offs (typical
when A128 sticky-full + A164 xf gen-skip), skip the bind command.

Cleared with sticky on every new CB (`InvalidateStickyDesc`).

## Stats

`A175-present: descSkip=… draws=… descSkipPct=…`
