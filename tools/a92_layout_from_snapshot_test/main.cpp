// A92: equivalent InputSnapshots → identical NativeVertex::Layout.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdio>

GXState g_gx{};
uint8_t* g_base = nullptr;

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    VertexLayout a{};
    a.pos = 1;
    a.posCnt = 1;
    a.posFmt = 4;
    a.col[0] = 1;
    a.colFmt[0] = 5;
    a.tex[0] = 1;
    a.texCnt[0] = 1;
    a.texFmt[0] = 4;
    a.nrm = 1;
    a.nrmFmt = 1;
    a.size = 12 + 4 + 8 + 3;

    uint32_t bases[12]{};
    uint32_t strides[12]{};
    bases[0] = 1;
    strides[0] = 12;

    NativeVertex::InputSnapshot s0{}, s1{};
    NativeVertex::CaptureInputSnapshotFromParts(0, a, bases, strides, 1, 2, s0);
    NativeVertex::CaptureInputSnapshotFromParts(0, a, bases, strides, 1, 2, s1);
    if (s0 != s1) return Fail("snap eq");

    NativeVertex::Layout l0{}, l1{};
    if (!NativeVertex::FromGxVertexLayout(s0.layout, l0)) return Fail("from0");
    if (!NativeVertex::FromGxVertexLayout(s1.layout, l1)) return Fail("from1");
    if (l0 != l1) return Fail("layout");
    if (NativeVertex::Hash(l0) != NativeVertex::Hash(l1)) return Fail("hash");
    if (NativeVertex::Intern(l0) != NativeVertex::Intern(l1)) return Fail("intern");

    // Array-only change does not change host layout (presence/formats from VCD/VAT)
    bases[0] = 0x9999;
    NativeVertex::InputSnapshot s2{};
    NativeVertex::CaptureInputSnapshotFromParts(0, a, bases, strides, 1, 2, s2);
    NativeVertex::Layout l2{};
    if (!NativeVertex::FromGxVertexLayout(s2.layout, l2)) return Fail("from2");
    if (l2 != l0) return Fail("array-insensitive layout");
    if (s2 == s0) return Fail("array changes snap");

    std::printf("scr_a92_layout_from_snapshot_test OK\n");
    return 0;
}
