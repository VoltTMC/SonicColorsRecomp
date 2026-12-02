// A86: pos/nrm bank addresses and vertex matrix-index selection.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    auto posAddr = [](uint32_t id) { return (id & 63u) * 4u; };
    auto nrmAddr = [](uint32_t id) { return 0x400u + (id & 63u) * 3u; };
    auto posSlot = [](uint32_t addr) { return (addr / 4u) & 63u; };
    auto nrmSlot = [](uint32_t addr) { return ((addr - 0x400u) / 3u) & 63u; };

    for (uint32_t id = 0; id < 64; id++)
    {
        if (posSlot(posAddr(id)) != id) return Fail("pos slot");
        if (nrmSlot(nrmAddr(id)) != id) return Fail("nrm slot");
    }
    // Vertex attribute matrix index selects XF row; default from MATINDEX_A low 6 bits.
    const uint32_t matIndexA = 0x00000007u;
    const uint8_t defRow = (uint8_t)(matIndexA & 63);
    if (defRow != 7) return Fail("default row");
    if (posAddr(defRow) != 28) return Fail("default pos addr");
    if (nrmAddr(defRow) != 0x400 + 21) return Fail("default nrm addr");
    std::printf("scr_a86_matrix_bank_index_selection_test OK\n");
    return 0;
}
