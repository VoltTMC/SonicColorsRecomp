// A92: CaptureInputSnapshotFromParts seals VCD/VAT layout + arrays + default mtx.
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
    // VCD: pos direct, col0 direct, tex0 direct, posMtx; VAT: f32 pos xyz, rgba8888, f32 uv, shift 0
    const uint32_t lo = (1u /*posMtx*/) | (1u << 9) /*pos direct*/ | (1u << 13) /*col0*/;
    const uint32_t hi = 1u; // tex0 direct
    const uint32_t a = 1u /*posCnt xyz*/ | (4u << 1) /*f32*/ | (5u << 14) /*rgba8888*/ |
                       (1u << 21) /*texCnt*/ | (4u << 22) /*tex f32*/;
    const uint32_t b = 0, c = 0;
    VertexLayout lay{};
    GX_ComputeLayoutFromWords(lo, hi, a, b, c, lay);
    if (!lay.pos || lay.posFmt != 4 || !lay.posCnt) return Fail("pos");
    if (!lay.col[0] || lay.colFmt[0] != 5) return Fail("col");
    if (!lay.tex[0] || lay.texFmt[0] != 4) return Fail("tex");
    if (!lay.posMtxIdx) return Fail("mtx");

    uint32_t bases[12]{};
    uint32_t strides[12]{};
    bases[0] = 0x1000;
    strides[0] = 12;
    bases[2] = 0x2000;
    strides[2] = 4;
    bases[4] = 0x3000;
    strides[4] = 8;
    const uint32_t matA = 3u | (5u << 6) | (7u << 12);
    const uint32_t matB = 9u | (11u << 6);

    NativeVertex::InputSnapshot snap{};
    NativeVertex::CaptureInputSnapshotFromParts(2, lay, bases, strides, matA, matB, snap);
    if (!snap.sealed || snap.schemaVersion != 1 || snap.vat != 2) return Fail("meta");
    if (snap.arrayBaseEa[0] != 0x1000 || snap.arrayStride[0] != 12) return Fail("arr0");
    if (snap.arrayBaseEa[4] != 0x3000 || snap.arrayStride[4] != 8) return Fail("arr4");
    if (snap.defaultMtx[0] != 3 || snap.defaultMtx[1] != 5 || snap.defaultMtx[2] != 7)
        return Fail("mtxA");
    if (snap.defaultMtx[5] != 9 || snap.defaultMtx[6] != 11) return Fail("mtxB");
    if (snap.layout.pos != lay.pos || snap.layout.size != lay.size) return Fail("layout copy");

    // Fractional s16 pos with shift 8
    VertexLayout frac{};
    GX_ComputeLayoutFromWords((1u << 9), 0, (1u) | (3u << 1) | (8u << 4), 0, 0, frac);
    if (frac.posFmt != 3 || frac.posShift != 8) return Fail("frac vat");
    NativeVertex::InputSnapshot fs{};
    NativeVertex::CaptureInputSnapshotFromParts(0, frac, bases, strides, 0, 0, fs);
    if (fs.layout.posShift != 8 || fs.layout.posFmt != 3) return Fail("frac snap");

    // Disabled attributes remain zero
    VertexLayout empty{};
    GX_ComputeLayoutFromWords(0, 0, 0, 0, 0, empty);
    NativeVertex::InputSnapshot es{};
    NativeVertex::CaptureInputSnapshotFromParts(0, empty, bases, strides, 0, 0, es);
    if (es.layout.pos || es.layout.nrm || es.layout.col[0] || es.layout.tex[0]) return Fail("disabled");

    std::printf("scr_a92_input_snapshot_capture_test OK\n");
    return 0;
}
