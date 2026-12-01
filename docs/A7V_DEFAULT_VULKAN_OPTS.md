# A7v — Default-On Vulkan Optimisations

A5l–A5p gates in `vulkan_backend.cpp` default **on** (`!= '0'`). Set the env var to `0` to disable:

- `SCR_A5L_VULKAN_DRAW_OPT`
- `SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT`
- `SCR_A5N_VULKAN_XF_UPLOAD_OPT`
- `SCR_A5O_VULKAN_SHADER_PIPE_OPT` / `SCR_A5O_VULKAN_GEOMETRY_COPY_OPT`
- `SCR_A5P_VULKAN_SHADER_LOOKUP_OPT` / `SCR_A5P_VULKAN_PIPELINE_CACHE_OPT`

Experimental hang-prone present-chain flags (e.g. `SCR_A4N_PRESENT_ASYNC`) stay off unless explicitly enabled.
