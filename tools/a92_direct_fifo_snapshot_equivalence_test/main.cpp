// A92: same VCD/VAT/array/XF words → identical InputSnapshot (SDK vs FIFO-shaped).
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdio>
#include <cstring>

GXState g_gx{};
uint8_t* g_base = nullptr; // vertex_loader.o references PhysPtr

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    const uint32_t lo = (1u << 9) | (1u << 11); // pos+nrm direct
    const uint32_t hi = 0;
    const uint32_t a = 1u | (4u << 1) | (1u << 9) | (1u << 10); // xyz f32, nrm s8
    const uint32_t b = 0, c = 0;
    uint32_t bases[12]{};
    uint32_t strides[12]{};
    for (int i = 0; i < 12; i++)
    {
        bases[i] = 0x4000u + (uint32_t)i * 0x100u;
        strides[i] = 4u + (uint32_t)i;
    }
    const uint32_t matA = 0x01234567u;
    const uint32_t matB = 0x00ABCDEFU;

    // Direct SDK: ComputeLayoutFromWords + CaptureFromParts
    VertexLayout sdkLay{};
    GX_ComputeLayoutFromWords(lo, hi, a, b, c, sdkLay);
    NativeVertex::InputSnapshot sdk{};
    NativeVertex::CaptureInputSnapshotFromParts(1, sdkLay, bases, strides, matA, matB, sdk);

    // FIFO: deposit into g_gx then Capture via VertexLoader (same words)
    std::memset(&g_gx, 0, sizeof(g_gx));
    g_gx.cp[CP_VCD_LO] = lo;
    g_gx.cp[CP_VCD_HI] = hi;
    g_gx.cp[CP_VAT_A + 1] = a;
    g_gx.cp[CP_VAT_B + 1] = b;
    g_gx.cp[CP_VAT_C + 1] = c;
    for (int i = 0; i < 12; i++)
    {
        g_gx.cp[CP_ARRAY_BASE + i] = bases[i];
        g_gx.cp[CP_ARRAY_STRIDE + i] = strides[i];
    }
    NativeTransform::WriteRegWords(0x1000u + XF_MATINDEX_A, 1, &matA);
    NativeTransform::WriteRegWords(0x1000u + XF_MATINDEX_B, 1, &matB);
    VertexLayout fifoLay{};
    GX_ComputeLayoutFromWords(g_gx.cp[CP_VCD_LO], g_gx.cp[CP_VCD_HI], g_gx.cp[CP_VAT_A + 1],
                              g_gx.cp[CP_VAT_B + 1], g_gx.cp[CP_VAT_C + 1], fifoLay);
    NativeVertex::InputSnapshot fifo{};
    VertexLoader_CaptureInputSnapshot(1, fifoLay, fifo);

    if (sdk != fifo) return Fail("snap");
    if (NativeVertex::Hash(sdk) != NativeVertex::Hash(fifo)) return Fail("hash");
    if (sdk.layout.size != fifo.layout.size || sdk.layout.nrmFmt != fifo.layout.nrmFmt)
        return Fail("layout");

    std::printf("scr_a92_direct_fifo_snapshot_equivalence_test OK\n");
    return 0;
}
