# A6e — Renderer Configuration Migration

## Goal

Users must not delete `config.ini` to get Vulkan. Missing or invalid renderer keys must not keep an **implicit** pre-A6e D3D11 default.

## Rules

| Prior state | After A6e |
|---|---|
| No `renderer` key (all pre-A6e configs) | Effective renderer = **Vulkan**; next `Config_Save` writes `renderer = vulkan` |
| `renderer = vulkan` | Unchanged |
| `renderer = d3d11` / `d3d` / `dx11` | Unchanged (explicit diagnostic choice) |
| `renderer = <unknown>` | Treated as Vulkan; canonicalised to `vulkan` on load/save |
| `renderer =` (empty) | Vulkan |

## Persistence

- Field: `Config::renderer` (default `"vulkan"`).
- Written under `[Video]` in `Config_Text` and video profiles.
- Launcher / in-game Settings combo updates `g_config.renderer` and saves like other video options (restart required to apply).

## Precedence (unchanged shape, new default)

1. `--renderer` (this process; not auto-written unless Settings save)
2. `SCR_RENDERER`
3. `config.ini` `renderer=`
4. Built-in default → Vulkan

## Non-goals

- No forced rewrite of every existing ini on load (avoid surprising diffs); runtime already selects Vulkan when the key is absent.
- No removal of D3D11 code paths.
- No change to NAND / save / ISO paths.
