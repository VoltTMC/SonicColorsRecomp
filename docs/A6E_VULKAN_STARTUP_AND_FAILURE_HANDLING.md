# A6e — Vulkan Startup and Failure Handling

## Startup sequence (Vulkan selected)

1. Log `renderer backend: vulkan (A6e default=vulkan; no silent D3D11 fallback)`.
2. `Window_Create` — on failure: **FATAL** `renderer=vulkan: window create failed (no D3D11 fallback)`.
3. `Vk_Init` (instance, device enum, `SCR_VK_DEVICE` preference, surface, swapchain) — on failure: **FATAL** with `err` from Vulkan init.
4. `VkGx_Init` (EFB, pipelines, shader cache load as implemented) — on failure: **FATAL** with stage `err`.
5. Log active device name; **D3D11 is not initialised**.

Ordinary launches never call `Video_Init` / D3D11 `InitDevice` when Vulkan is selected.

## Failure policy

- Errors are fatal process exits via `FATAL` / `Fatal` (log + message box when enabled).
- Messages name the failed stage and state that there is **no D3D11 fallback**.
- The process must not claim Vulkan is active if init failed.
- Explicit `--renderer d3d11` / `renderer = d3d11` / `SCR_RENDERER=d3d11` remains the only intentional non-Vulkan path.

## Diagnostics

| Tool | Use |
|---|---|
| `--list-vulkan-devices` | Enumerate GPUs |
| `--vk-smoke [N]` | Clear+present smoke without full GX |
| `SCR_VK_DEVICE=` | Prefer device name substring (e.g. `3080`) |
| `SCR_VK_VALIDATION=1` | Enable validation layers when available |

## Outstanding visual issues (not A6e regressions)

A5q TR1 outdoor character / HUD correctness remains **not visually signed off**. Record defects under A5q docs; do not treat them as renderer-selection failures.
