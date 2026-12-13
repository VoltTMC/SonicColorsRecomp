#pragma once
// Decoded HostVertex reuse for unchanged GX arrays. Key is layout, array
// addresses/strides, index bytes, and matrix *slot* indices — not XF matrix values.
// Default off (SCR_HOST_VTX_CACHE=1). The a2g heavy gate missed the 40% hit bar.
#include "vertex_loader.h"
#include "../render/native_vertex_layout.h"

#include <cstdint>
#include <vector>

bool HostVtxCache_Enabled();
void HostVtxCache_Clear();
// True: `out` and `skip` filled from a cache hit.
bool HostVtxCache_TryCopy(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                          HostVertex* out, std::vector<uint8_t>& skip);
void HostVtxCache_Store(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                        const HostVertex* verts, const std::vector<uint8_t>& skip);
// Window counters. Hits/misses/evictions are cleared. `bytes` is the live store size.
void HostVtxCache_Take(uint64_t& hits, uint64_t& misses, uint64_t& bytes, uint64_t& evictions);
