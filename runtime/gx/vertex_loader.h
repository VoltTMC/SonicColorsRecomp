#pragma once
#include "gx_state.h"
#include "../render/native_vertex_layout.h"
#include <vector>

// Canonical vertex fed to the host vertex shader (D3D11 legacy + A7h pack oracle).
struct HostVertex
{
    float pos[3];
    float nrm[3];
    float bin[3];
    float tan[3];
    uint32_t col[2];        // RGBA8, R in the low byte
    float tex[8][2];
    uint32_t mtx[3];        // packed 8-bit matrix indices: pos,t0,t1,t2 | t3..t6 | t7
};

// Which components the current vertex format provides (part of the VS key).
enum : uint32_t
{
    VC_POS3 = 1 << 0,
    VC_NRM = 1 << 1,
    VC_NBT = 1 << 2,
    VC_COL0 = 1 << 3,
    VC_COL1 = 1 << 4,
    VC_POSMTX = 1 << 5,
    VC_TEX0 = 1 << 8,       // 8 bits: texcoord i present
    VC_TEXMTX0 = 1 << 16,   // 8 bits: per-vertex tex matrix index i present
};

uint32_t VertexLoader_Components(const VertexLayout& l);

// A92: capture CP array bases/strides + XF default matrix indices into InputSnapshot.
// Copies `layout` (already VCD/VAT-resolved) by value; does not re-decode VAT.
void VertexLoader_CaptureInputSnapshot(int vat, const VertexLayout& layout,
                                       NativeVertex::InputSnapshot& out);

// Decodes `count` vertices into HostVertex[] (D3D11 / oracle). Marks skip for
// position index 0xFF/0xFFFF when indexed.
void VertexLoader_Decode(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                         HostVertex* out, std::vector<uint8_t>& skip);
// Compat: captures arrays/mtx from live g_gx then decodes (tests / legacy).
void VertexLoader_Decode(const VertexLayout& l, const uint8_t* src, uint32_t count, HostVertex* out,
                         std::vector<uint8_t>& skip);

// Specialised HostVertex decode for common layouts. Returns false when the
// layout stays on DecodeInto. Writes the same fields and skip flags as DecodeInto.
bool VertexLoader_DecodeHostFast(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                                 HostVertex* out, std::vector<uint8_t>& skip);
void VertexLoader_DecodeHostSlow(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                                 HostVertex* out, std::vector<uint8_t>& skip);

// Frame profile: layouts that missed the s16 decoder. key0/key1 pack the VAT fields.
// why bits: 1 no pos, 2 posFmt!=s16, 4 NBT, 8 nrmFmt!=s16, 16 some texFmt!=s16.
void VertexLoader_SlowLayoutTake(uint64_t& s16Verts, uint64_t& slowVerts, uint64_t key0[3], uint64_t key1[3],
                                 uint32_t why[3], uint64_t verts[3]);

// A7i/A92: decode GX attributes directly into a packed NativeVertex::Layout stream
// using a sealed InputSnapshot (no live g_gx array/mtx reads).
// `outBytes` must hold native.stride * count bytes. No HostVertex array is built.
bool VertexLoader_DecodePacked(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                               const NativeVertex::Layout& native, void* outBytes,
                               std::vector<uint8_t>& skip);
// Compat: captures from live g_gx then DecodePacked.
bool VertexLoader_DecodePacked(const VertexLayout& l, const uint8_t* src, uint32_t count,
                               const NativeVertex::Layout& native, void* outBytes,
                               std::vector<uint8_t>& skip);
