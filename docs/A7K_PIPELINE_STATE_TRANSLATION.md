# A7k — Pipeline State Translation

## Static (pipeline identity)

| Source at Flush | Host field |
|---|---|
| A7j `nativeDraw.topology` | `topology` |
| `GfxCull` from GX GEN_MODE | `cull` |
| Fixed Colors convention | `frontFaceClockwise = 1` |
| BP Z mode | `depthTest` / `depthWrite` / `depthCompare` |
| BP 0x41 blend | decoded → enable / subtract / src / dst factors |
| Colour write mask + pixel format | `colorWriteMask` / `hasDestAlpha` |
| A7f program + VSKey/PSKey | `shader` + FNV key hashes |
| A7g layout | `layout` + layout hash |

## Dynamic (command recording)

Viewport and scissor from A7d snapshots — not pipeline variants.

## Unsupported

Depth compare > 7 fails seal. Non-1× MSAA is not emitted.
