// A92: DecodePacked path builds no HostVertex[] intermediate (parity with oracle pack).
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/kernel/memory.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdio>
#include <cstring>
#include <vector>

GXState g_gx{};
static uint8_t g_mem1[0x1000];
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

    VertexLayout gx{};
    gx.pos = 1;
    gx.posCnt = 1;
    gx.posFmt = 4;
    gx.col[0] = 1;
    gx.colFmt[0] = 5;
    gx.posMtxIdx = 1;
    gx.size = 1 + 12 + 4;

    uint32_t bases[12]{};
    uint32_t strides[12]{};
    NativeVertex::InputSnapshot snap{};
    NativeVertex::CaptureInputSnapshotFromParts(0, gx, bases, strides, 0, 0, snap);

    std::vector<uint8_t> stream;
    stream.push_back(6);
    size_t o = stream.size();
    stream.resize(o + 16);
    WriteBEF(stream.data() + o, 1.f);
    WriteBEF(stream.data() + o + 4, 2.f);
    WriteBEF(stream.data() + o + 8, 3.f);
    uint32_t rgba = 0xFF112233u;
    std::memcpy(stream.data() + o + 12, &rgba, 4);

    NativeVertex::Layout lay{};
    if (!NativeVertex::FromHostComponents(VertexLoader_Components(gx), lay)) return Fail("lay");
    const NativeVertex::Layout* intern = NativeVertex::Intern(lay);

    std::vector<HostVertex> hv(1);
    std::vector<uint8_t> skip;
    VertexLoader_Decode(snap, stream.data(), 1, hv.data(), skip);
    std::vector<uint8_t> oracle(intern->stride), direct(intern->stride);
    if (!NativeVertex::PackFromHostVertices(*intern, hv.data(), 1, oracle.data())) return Fail("oracle");
    if (!VertexLoader_DecodePacked(snap, stream.data(), 1, *intern, direct.data(), skip))
        return Fail("direct");
    if (std::memcmp(oracle.data(), direct.data(), oracle.size()) != 0) return Fail("parity");

    // Packed stride must be smaller than HostVertex (no full HostVertex in stream)
    if (intern->stride >= sizeof(HostVertex)) return Fail("stride");

    std::printf("scr_a92_packed_no_hostvertex_test OK\n");
    return 0;
}
