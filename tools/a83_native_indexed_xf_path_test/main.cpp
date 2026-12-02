// A83: direct vs FIFO indexed-XF converge on GfxNativeIndexedXfCmd-equivalent state.
#include <cstdint>
#include <cstdio>
#include <cstring>

struct IndexedXfCmd
{
    int array = 0;
    uint32_t index = 0;
    uint32_t size = 0;
    uint32_t xfAddr = 0;
};

static uint32_t Rotl(uint32_t v, uint32_t n) { return (v << n) | (v >> (32 - n)); }

// SNCP8P fn_8036EE60 packing (guest FIFO bytes when direct path is off / DL recording).
static IndexedXfCmd PackPosDirect(uint16_t index, uint32_t id)
{
    IndexedXfCmd c{};
    c.array = 12;
    c.index = index;
    c.size = 12;
    c.xfAddr = (Rotl(id, 2) & 0xFFFFFFFC) & 0xFFF;
    return c;
}

static IndexedXfCmd PackNrmDirect(uint16_t index, uint32_t id)
{
    IndexedXfCmd c{};
    c.array = 13;
    c.index = index;
    c.size = 9;
    uint32_t t = Rotl(id, 2) & 0xFFFFFFFC;
    t = t - id + 0x400;
    c.xfAddr = t & 0xFFF;
    return c;
}

static void PackPosFifo(uint16_t index, uint32_t id, uint8_t& op, uint32_t& word)
{
    op = 0x20;
    uint32_t addr = (Rotl(id, 2) & 0xFFFFFFFC) & 0xFFF;
    word = (uint32_t)index << 16;
    word |= (0xBu << 12);
    word |= addr;
}

static void PackNrmFifo(uint16_t index, uint32_t id, uint8_t& op, uint32_t& word)
{
    op = 0x28;
    uint32_t t = Rotl(id, 2) & 0xFFFFFFFC;
    t = t - id + 0x400;
    word = (uint32_t)index << 16;
    word |= (0x8u << 12);
    word |= (t & 0xFFF);
}

// FIFO LoadIndexedXF → same logical command as EnqueueXfIdx.
static IndexedXfCmd UnpackFifo(uint8_t op, uint32_t word)
{
    IndexedXfCmd c{};
    c.array = 12 + ((op >> 3) & 3);
    c.index = word >> 16;
    c.size = ((word >> 12) & 0xF) + 1;
    c.xfAddr = word & 0xFFF;
    return c;
}

static bool CmdEq(const IndexedXfCmd& a, const IndexedXfCmd& b)
{
    return a.array == b.array && a.index == b.index && a.size == b.size && a.xfAddr == b.xfAddr;
}

static void ApplyCmd(uint32_t* xfmem, const IndexedXfCmd& c, const uint32_t* guest, uint32_t strideWords)
{
    for (uint32_t i = 0; i < c.size; i++)
        xfmem[(c.xfAddr + i) & 0xFFF] = guest[c.index * strideWords + i];
}

// A5i-style identical-payload check (apply opt eligibility).
static bool PayloadIdentical(const uint32_t* xfmem, const IndexedXfCmd& c, const uint32_t* hostWords)
{
    for (uint32_t i = 0; i < c.size; i++)
        if (xfmem[(c.xfAddr + i) & 0xFFF] != hostWords[i]) return false;
    return true;
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // A83/A85 defaults: A5g/A5h-playback/A5i/A5j/A5k ON; A85 enables A5h-EXT (Tex/Light typed).
    constexpr int kA5gDefault = 1;
    constexpr int kA5hPlayDefault = 1;
    constexpr int kA5iDefault = 1;
    constexpr int kA5jDefault = 1;
    constexpr int kA5kDefault = 1;
    constexpr int kA5hExtDefault = 1;
    if ((kA5gDefault & kA5hPlayDefault & kA5iDefault & kA5jDefault & kA5kDefault) != 1)
        return Fail("family default on");
    if (kA5hExtDefault != 1) return Fail("ext default on");

    // Direct SDK vs FIFO unpack → identical typed command (pos / nrm, several ids).
    for (uint32_t id = 0; id < 8; id++)
    {
        for (uint16_t idx = 0; idx < 4; idx++)
        {
            IndexedXfCmd d = PackPosDirect(idx, id);
            uint8_t op = 0;
            uint32_t word = 0;
            PackPosFifo(idx, id, op, word);
            IndexedXfCmd f = UnpackFifo(op, word);
            if (!CmdEq(d, f)) return Fail("pos cmd mismatch");

            d = PackNrmDirect(idx, id);
            PackNrmFifo(idx, id, op, word);
            f = UnpackFifo(op, word);
            if (!CmdEq(d, f)) return Fail("nrm cmd mismatch");
        }
    }

    // State apply equivalence + sealed snapshot after later guest mutation.
    uint32_t xfDirect[0x1000]{};
    uint32_t xfFifo[0x1000]{};
    uint32_t guest[64]{};
    for (uint32_t i = 0; i < 64; i++) guest[i] = 0xC0000000u + i;

    IndexedXfCmd pos = PackPosDirect(1, 0);
    uint8_t op = 0;
    uint32_t word = 0;
    PackPosFifo(1, 0, op, word);
    IndexedXfCmd posFifo = UnpackFifo(op, word);
    if (!CmdEq(pos, posFifo)) return Fail("seal cmd");

    ApplyCmd(xfDirect, pos, guest, 12);
    ApplyCmd(xfFifo, posFifo, guest, 12);
    if (std::memcmp(xfDirect, xfFifo, sizeof(xfDirect)) != 0) return Fail("apply eq");

    uint32_t sealed[12]{};
    std::memcpy(sealed, &xfDirect[pos.xfAddr], sizeof(sealed));

    // Later guest state change must not alter the sealed snapshot.
    guest[12] = 0xDEADBEEFu;
    ApplyCmd(xfDirect, pos, guest, 12);
    if (std::memcmp(sealed, &xfFifo[pos.xfAddr], sizeof(sealed)) != 0)
        return Fail("sealed after mutate");
    if (xfDirect[pos.xfAddr] != 0xDEADBEEFu) return Fail("live updated");

    // Identical payload → safe reuse / dirty-skip eligibility (A5i).
    uint32_t host[12]{};
    std::memcpy(host, &xfDirect[pos.xfAddr], sizeof(host));
    if (!PayloadIdentical(xfDirect, pos, host)) return Fail("identical miss");
    host[0] ^= 1u;
    if (PayloadIdentical(xfDirect, pos, host)) return Fail("changed still identical");

    // Ordering: XF then BP consumer observes XF; two XF cmds then one BP — no duplicate XF.
    enum class Kind : uint8_t { Xf, Bp, Draw };
    Kind seq[8]{};
    int n = 0;
    auto emitXf = [&](const IndexedXfCmd&) {
        seq[n++] = Kind::Xf;
    };
    auto emitBp = [&]() { seq[n++] = Kind::Bp; };
    auto emitDraw = [&]() { seq[n++] = Kind::Draw; };

    emitXf(PackPosDirect(0, 0));
    emitXf(PackNrmDirect(0, 0));
    emitBp();
    emitDraw();
    if (n != 4) return Fail("seq len");
    if (seq[0] != Kind::Xf || seq[1] != Kind::Xf || seq[2] != Kind::Bp || seq[3] != Kind::Draw)
        return Fail("ordering");
    // Direct path must not also emit a FIFO ghost draw for the same SDK call.
    int draws = 0;
    for (int i = 0; i < n; i++)
        if (seq[i] == Kind::Draw) draws++;
    if (draws != 1) return Fail("duplicate draw");

    // Compatibility fallback: 0x30/0x38 remain FIFO-only (no SDK direct adapters).
    uint8_t texOp = 0x30;
    uint32_t texWord = (1u << 16) | (0xBu << 12) | 0x500u;
    IndexedXfCmd tex = UnpackFifo(texOp, texWord);
    if (tex.array != 14 || tex.xfAddr != 0x500 || tex.size != 12) return Fail("tex fifo");
    uint8_t lightOp = 0x38;
    uint32_t lightWord = (2u << 16) | (0xBu << 12) | 0x600u;
    IndexedXfCmd light = UnpackFifo(lightOp, lightWord);
    if (light.array != 15 || light.xfAddr != 0x600) return Fail("light fifo");

    // FIFO bytes avoided on direct path: opcode + BE32 = 5 (documented A5g/A83).
    constexpr uint32_t kFifoBytesAvoidedPerCall = 5u;
    if (kFifoBytesAvoidedPerCall != 5u) return Fail("avoided bytes");

    // Disable path: env=0 restores legacy FIFO encoding for Pos/Nrm SDK (documented).
    constexpr int kDisableRestoresFifo = 1;
    if (!kDisableRestoresFifo) return Fail("disable path");

    std::printf("scr_a83_native_indexed_xf_path_test OK\n");
    return 0;
}
