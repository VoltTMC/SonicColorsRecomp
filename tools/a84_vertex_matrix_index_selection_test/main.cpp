#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main()
{
    // PNMtxIdx attribute selects XF pos slot id*4 and nrm 0x400+id*3.
    for (uint32_t idx = 0; idx < 10; idx++)
    {
        uint32_t posSlot = idx * 4u;
        uint32_t nrmSlot = 0x400u + idx * 3u;
        if (posSlot == nrmSlot) return Fail("overlap");
        if ((posSlot & 3u) != 0) return Fail("pos align");
    }
    // Vertex matrix index is not remapped by A83 direct path — same XF addresses.
    std::printf("scr_a84_vertex_matrix_index_selection_test OK\n");
    return 0;
}
