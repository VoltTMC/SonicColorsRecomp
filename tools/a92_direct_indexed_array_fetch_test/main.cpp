// A92: direct vs indexed fetch via sealed InputSnapshot; fractional scale; packed bytes.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/kernel/memory.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

GXState g_gx{};
static uint8_t g_mem1[0x20000];
uint8_t* g_base = nullptr;

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static void WriteBE32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}
static void WriteBEF(uint8_t* p, float f)
{
    uint32_t u;
    std::memcpy(&u, &f, 4);
    WriteBE32(p, u);
}
static void WriteBE16(uint8_t* p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static const void* AttrInPacked(const NativeVertex::Layout& lay, const uint8_t* vert,
                                NativeVertex::Semantic sem)
{
    for (uint32_t i = 0; i < lay.attrCount; i++)
        if (lay.attrs[i].semantic == sem) return vert + lay.attrs[i].offset;
    return nullptr;
}

int main()
{
    g_base = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(g_mem1) - 0x80000000ull);
    std::memset(g_mem1, 0, sizeof(g_mem1));
    std::memset(&g_gx, 0, sizeof(g_gx));

    // Indexed f32 position from array slot 0
    VertexLayout ix{};
    ix.pos = 2;
    ix.posCnt = 1;
    ix.posFmt = 4;
    ix.size = 1;
    uint8_t* arr = PhysPtr(0x1000);
    WriteBEF(arr + 0, 1.5f);
    WriteBEF(arr + 4, 2.5f);
    WriteBEF(arr + 8, 3.5f);
    WriteBEF(arr + 12, 9.f);
    WriteBEF(arr + 16, 8.f);
    WriteBEF(arr + 20, 7.f);

    uint32_t bases[12]{};
    uint32_t strides[12]{};
    bases[0] = 0x1000;
    strides[0] = 12;
    NativeVertex::InputSnapshot snap{};
    NativeVertex::CaptureInputSnapshotFromParts(0, ix, bases, strides, 0, 0, snap);

    // Poison live g_gx — decode must use snapshot
    g_gx.cp[CP_ARRAY_BASE + 0] = 0xDEAD;
    g_gx.cp[CP_ARRAY_STRIDE + 0] = 99;

    uint8_t stream[1] = {1}; // index 1 → second vertex
    NativeVertex::Layout lay{};
    Expect(NativeVertex::FromHostComponents(VertexLoader_Components(ix), lay), "lay");
    const NativeVertex::Layout* intern = NativeVertex::Intern(lay);
    std::vector<uint8_t> packed(intern->stride);
    std::vector<uint8_t> skip;
    Expect(VertexLoader_DecodePacked(snap, stream, 1, *intern, packed.data(), skip), "ix decode");
    const float* p = (const float*)AttrInPacked(*intern, packed.data(), NativeVertex::Semantic::Position);
    Expect(p && p[0] == 9.f && p[1] == 8.f && p[2] == 7.f, "ix pos");

    // Direct s16 position with shift 8 → /256
    VertexLayout dir{};
    dir.pos = 1;
    dir.posCnt = 1;
    dir.posFmt = 3;
    dir.posShift = 8;
    dir.size = 6;
    NativeVertex::InputSnapshot ds{};
    NativeVertex::CaptureInputSnapshotFromParts(0, dir, bases, strides, 0, 0, ds);
    uint8_t dstream[6];
    WriteBE16(dstream + 0, (uint16_t)256);  // 1.0
    WriteBE16(dstream + 2, (uint16_t)512);  // 2.0
    WriteBE16(dstream + 4, (uint16_t)768);  // 3.0
    NativeVertex::Layout dlay{};
    Expect(NativeVertex::FromHostComponents(VertexLoader_Components(dir), dlay), "dlay");
    const NativeVertex::Layout* di = NativeVertex::Intern(dlay);
    std::vector<uint8_t> dp(di->stride);
    Expect(VertexLoader_DecodePacked(ds, dstream, 1, *di, dp.data(), skip), "dir decode");
    const float* dpv = (const float*)AttrInPacked(*di, dp.data(), NativeVertex::Semantic::Position);
    Expect(dpv && dpv[0] == 1.f && dpv[1] == 2.f && dpv[2] == 3.f, "frac scale");

    // Default colour when col disabled
    HostVertex hv{};
    VertexLoader_Decode(ds, dstream, 1, &hv, skip);
    Expect(hv.col[0] == 0xFFFFFFFFu && hv.col[1] == 0xFFFFFFFFu, "default col");

    if (g_fails) return 1;
    std::printf("scr_a92_direct_indexed_array_fetch_test OK\n");
    return 0;
}
