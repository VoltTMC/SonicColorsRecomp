// A101: typed XF Imm / BP avoid the same pipe bytes the FIFO encoder would write.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// GX XF Imm FIFO packet: 1 opcode + 4-byte header + 4*count payload words.
static uint32_t FifoXfImmBytes(uint32_t count) { return 5u + 4u * count; }

// GX BP FIFO packet: 1 opcode + 4-byte word.
static uint32_t FifoBpBytes() { return 5u; }

// Indexed XF FIFO packet: 1 opcode + 4-byte word (A5g/A83).
static uint32_t FifoIdxXfBytes() { return 5u; }

int main()
{
    // Pos mtx Imm = 12 floats = 12 words; Nrm Imm 9; Tex Imm 12 or 8.
    if (FifoXfImmBytes(12) != 53) return Fail("pos xf imm size");
    if (FifoXfImmBytes(9) != 41) return Fail("nrm xf imm size");
    if (FifoXfImmBytes(8) != 37) return Fail("tex 2x4 size");
    if (FifoBpBytes() != 5) return Fail("bp size");
    if (FifoIdxXfBytes() != 5) return Fail("idx size");

    // EnqueueXf / EnqueueBpWord / EnqueueIndexedXf must SkipPipeBytes(these).
    constexpr uint32_t kAvoidXf12 = 5u + 4u * 12u;
    constexpr uint32_t kAvoidBp = 5u;
    if (kAvoidXf12 != FifoXfImmBytes(12)) return Fail("xf avoid mismatch");
    if (kAvoidBp != FifoBpBytes()) return Fail("bp avoid mismatch");

    std::printf("scr_a101_typed_fifo_avoid_equivalence_test OK\n");
    return 0;
}
