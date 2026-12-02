// A92: mutating CP/XF after capture must not change decoded vertices.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/kernel/memory.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdio>
#include <cstring>
#include <vector>

GXState g_gx{};
static uint8_t g_mem1[0x20000];
uint8_t* g_base = nullptr;

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static void WriteBEF(uint8_t* p, float f)
{
    uint32_t u;
    std::memcpy(&u, &f, 4);
    p[0] = (uint8_t)(u >> 24);
    p[1] = (uint8_t)(u >> 16);
    p[2] = (uint8_t)(u >> 8);
    p[3] = (uint8_t)u;
}

int main()
{
    g_base = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(g_mem1) - 0x80000000ull);
    std::memset(g_mem1, 0, sizeof(g_mem1));
    std::memset(&g_gx, 0, sizeof(g_gx));

    WriteBEF(PhysPtr(0x1000), 10.f);
    WriteBEF(PhysPtr(0x1004), 20.f);
    WriteBEF(PhysPtr(0x1008), 30.f);
    WriteBEF(PhysPtr(0x2000), 99.f);
    WriteBEF(PhysPtr(0x2004), 98.f);
    WriteBEF(PhysPtr(0x2008), 97.f);

    g_gx.cp[CP_ARRAY_BASE + 0] = 0x1000;
    g_gx.cp[CP_ARRAY_STRIDE + 0] = 12;
    {
        uint32_t matA = 4;
        NativeTransform::WriteRegWords(0x1000u + XF_MATINDEX_A, 1, &matA);
    }

    VertexLayout ix{};
    ix.pos = 2;
    ix.posCnt = 1;
    ix.posFmt = 4;
    ix.size = 1;

    NativeVertex::InputSnapshot snap{};
    VertexLoader_CaptureInputSnapshot(0, ix, snap);
    if (!snap.sealed || snap.arrayBaseEa[0] != 0x1000 || snap.defaultMtx[0] != 4)
        return Fail("capture");

    // Mutate live state after seal
    g_gx.cp[CP_ARRAY_BASE + 0] = 0x2000;
    g_gx.cp[CP_ARRAY_STRIDE + 0] = 24;
    {
        uint32_t matA = 55;
        NativeTransform::WriteRegWords(0x1000u + XF_MATINDEX_A, 1, &matA);
    }
    g_gx.cp[CP_VCD_LO] = 0xFFFFFFFF;

    uint8_t stream[1] = {0};
    HostVertex hv{};
    std::vector<uint8_t> skip;
    VertexLoader_Decode(snap, stream, 1, &hv, skip);
    if (hv.pos[0] != 10.f || hv.pos[1] != 20.f || hv.pos[2] != 30.f) return Fail("pos stale");
    if ((hv.mtx[0] & 0xFF) != 4) return Fail("mtx stale");

    // Fresh capture sees new arrays
    NativeVertex::InputSnapshot snap2{};
    VertexLoader_CaptureInputSnapshot(0, ix, snap2);
    if (snap2.arrayBaseEa[0] != 0x2000 || snap2.defaultMtx[0] != 55) return Fail("fresh");
    HostVertex hv2{};
    VertexLoader_Decode(snap2, stream, 1, &hv2, skip);
    if (hv2.pos[0] != 99.f) return Fail("fresh pos");

    if (NativeVertex::Hash(snap) == NativeVertex::Hash(snap2)) return Fail("hash diverge");

    std::printf("scr_a92_snapshot_isolation_test OK\n");
    return 0;
}
