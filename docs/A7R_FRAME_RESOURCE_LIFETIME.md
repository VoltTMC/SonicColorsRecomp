# A7r — Frame Resource Lifetime

- Open frame merges command retains into `Frame::retains` (A7q identities).
- Sync execute copies GPU-needed data during `VkGx_*`; CPU packet/geom may be overwritten on the next seal (unchanged vs A7l).
- Frame-level retains document what the frame referenced; GPU destroy remains A5q fence-aware (`s_texRetire` / `WaitAllFrameFences`).
- `EndFrame` / `CancelFrame` drop CPU command storage; they do not destroy Vk images.
- Shutdown still `DeviceWaitIdle` + retire drain (A7q).
