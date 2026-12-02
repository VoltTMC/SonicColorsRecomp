// A92: DecodePacked with sealed snapshot after zeroing g_gx still yields correct bytes.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/kernel/memory.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdio>
#include <cstring>
#include <vector>

GXState g_gx{};
static uint8_t g_mem1[0x10000];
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

    WriteBEF(PhysPtr(0x800), 4.f);
    WriteBEF(PhysPtr(0x804), 5.f);
    WriteBEF(PhysPtr(0x808), 6.f);

    g_gx.cp[CP_ARRAY_BASE] = 0x800;
    g_gx.cp[CP_ARRAY_STRIDE] = 12;
    {
        uint32_t matA = 2;
        NativeTransform::WriteRegWords(0x1000u + XF_MATINDEX_A, 1, &matA);
    }

    VertexLayout ix{};
    ix.pos = 2;
    ix.posCnt = 1;
    ix.posFmt = 4;
    ix.size = 1;

    NativeVertex::InputSnapshot snap{};
    VertexLoader_CaptureInputSnapshot(0, ix, snap);

    // Wipe all GX vertex state
    std::memset(&g_gx, 0xA5, sizeof(g_gx));

    NativeVertex::Layout lay{};
    if (!NativeVertex::FromHostComponents(VertexLoader_Components(ix), lay)) return Fail("lay");
    const NativeVertex::Layout* intern = NativeVertex::Intern(lay);
    std::vector<uint8_t> out(intern->stride), skip;
    uint8_t idx = 0;
    if (!VertexLoader_DecodePacked(snap, &idx, 1, *intern, out.data(), skip)) return Fail("decode");

    HostVertex hv{};
    // Compat path would read poisoned g_gx — use snapshot path again for oracle
    VertexLoader_Decode(snap, &idx, 1, &hv, skip);
    if (hv.pos[0] != 4.f || hv.pos[1] != 5.f || hv.pos[2] != 6.f) return Fail("pos");
    if ((hv.mtx[0] & 0xFF) != 2) return Fail("mtx");

    float packedPos[3];
    // Position is first attr in packed layout
    std::memcpy(packedPos, out.data() + intern->attrs[0].offset, 12);
    if (packedPos[0] != 4.f || packedPos[1] != 5.f || packedPos[2] != 6.f) return Fail("packed");

    std::printf("scr_a92_decode_no_live_gx_test OK\n");
    return 0;
}
