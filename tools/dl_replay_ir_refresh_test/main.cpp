// Display-list replay must run what RunCommands would run for the list's
// current bytes.
//
// Links the real runtime/gx/gx_dl_replay.cpp with stubs for the GX apply
// functions. One list (a TEV colour BP write, an XF write and an indexed XF
// load) is called with bytes A, A, then rewritten in place to B and called
// twice more. The fourth call is an IR hit on B's hash, so it replays the
// compiled IR: before the fix that IR still held A's BP / XF / indexed words
// and objects kept the colours the list had when it was first compiled.
//
// Three more lists change shape without moving any compiled command: a BP run
// that grows into the NOP padding, a command written into the padding, and a
// draw whose vertex size changes with the format set outside the list. The old
// structure check passed all three and replay skipped or added commands.
#include "gx/gx_dl_replay.h"
#include "gx/gx_shadow.h"
#include "gx/gx_state.h"
#include "gx/vertex_loader.h"
#include "kernel/memory.h"
#include "log.h"
#include "render/native_bp.h"
#include "render/native_transform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// ---- recorded effects -------------------------------------------------------
static std::vector<uint32_t> s_bp;    // BP words applied, in order
static std::vector<uint32_t> s_xfAddr; // XF immediate write addresses
static std::vector<uint32_t> s_xfWord; // first XF payload word per write
static std::vector<uint32_t> s_idx;   // indexed XF words
static std::vector<uint32_t> s_draw;  // vertex size of each draw

static uint32_t BE32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// ---- globals the replay code reads -------------------------------------------
GXState g_gx{};
uint8_t* g_base = nullptr;
bool g_perfGxTiming = false;
bool g_gxStageProf = false;
void GxStage_Add(int, uint64_t) {}
void GxStage_NoteDlCall() {}
uint64_t FlushTrack_Advance() { return 1; }
bool FlushTrack_RangeTouchedSince(uint32_t, uint32_t, uint64_t) { return true; }

// ---- GX apply stubs ------------------------------------------------------------
void GX_ApplyBpWord(uint32_t word) { s_bp.push_back(word); }
size_t GX_ApplyBpBurst(const uint8_t* p, size_t left)
{
    size_t o = 0;
    for (; o + 5 <= left && p[o] == 0x61; o += 5)
        s_bp.push_back(BE32(p + o + 1));
    return o;
}
void GX_ApplyBpWordBurstHost(const uint32_t* words, size_t count)
{
    for (size_t i = 0; i < count; i++)
        s_bp.push_back(words[i]);
}
void GX_FifoApplyCp(uint8_t, uint32_t) {}
void GX_FifoApplyXfImm(uint32_t addr, uint32_t, const uint8_t* beData)
{
    s_xfAddr.push_back(addr);
    s_xfWord.push_back(BE32(beData));
}
void GX_FifoApplyIndexedXf(int, uint32_t word) { s_idx.push_back(word); }
bool GxShadow_IsSpecial(uint32_t reg) { return reg >= 0xE0 && reg <= 0xE7; }
// The test's vertex size is the VCD low word, so a list can be called under two
// formats of different size.
void GX_ComputeLayout(int, VertexLayout& l)
{
    l = VertexLayout{};
    l.size = g_gx.cp[CP_VCD_LO];
}
void GX_ComputeLayoutFromWords(uint32_t vcdLo, uint32_t, uint32_t, uint32_t, uint32_t, VertexLayout& l)
{
    l = VertexLayout{};
    l.size = vcdLo;
}
uint32_t VertexLoader_Components(const VertexLayout&) { return 0; }

// ---- renderer stubs ----------------------------------------------------------------
void Render_Draw(int, int, uint32_t, const uint8_t*, const VertexLayout& l) { s_draw.push_back(l.size); }
void Render_ClearA140DlLayoutPtr() {}
void* Render_DlMesh(uint32_t, uint32_t) { return nullptr; }
bool Render_DlHasBuffers(void*) { return false; }
void Render_DlDrop(uint32_t, uint32_t) {}
void Render_DlRemember(void*, const uint32_t[24], uint64_t, const VertexLayout&, uint32_t) {}
void Render_DlBuildBegin(void*) {}
void Render_DlBuildAdd(void*, const VertexLayout&, const uint8_t*, uint32_t, int) {}
bool Render_DlBuildAndSubmit(void*, const VertexLayout&, const uint8_t*, uint32_t, int, uint32_t) { return false; }
void Render_DlCommit(void*, uint64_t) {}
bool Render_DlDraw(void*, uint32_t, int, uint32_t) { return false; }

// ---- option / stat stubs ---------------------------------------------------------
int g_gfxNativeProfFlag = 0;   // GfxNative_ProfEnabled() is inline and reads this
bool GfxNative_ProfEnabledSlow() { return false; }
bool GfxNative_BpIdentFastEnabled() { return true; }
bool GfxNative_BpBurstApplyEnabled() { return true; }
bool GfxNative_TevIdentSkipEnabled() { return true; }
void GfxNative_NoteA192DlBpIdentSkip(uint64_t) {}
uint64_t Platform_PerfCounter() { return 0; }
void Log_Write(int, const std::string&) {}
uint64_t Platform_PerfFrequency() { return 1; }

// The identity skip compares compiled BP words with the live register file. Keep it
// empty so a skipped apply cannot hide which words the IR holds.
namespace NativeBP
{
uint32_t MaskValue() { return 0xFFFFFF; }
uint32_t Reg(uint32_t) { return 0xFFFFFFFFu; }
} // namespace NativeBP
namespace NativeTransform
{
uint32_t Reg(uint32_t) { return 0; }
} // namespace NativeTransform

// ---- list layout -------------------------------------------------------------------
// 0x61 E2 rr gg bb      BP: TEV colour register 1, R/A half (value varies)
// 0x10 0000 aaaa  w     XF: one word at address aaaa (address and word vary)
// 0x20 iiii 0aaa        indexed XF, array 12 (index varies)
// padded with NOPs to 32 bytes
static void WriteList(uint8_t* dl, uint32_t bpValue, uint16_t xfAddr, uint32_t xfWord, uint16_t idx)
{
    std::memset(dl, 0, 32);
    uint8_t* p = dl;
    *p++ = 0x61;
    *p++ = 0xE2;
    *p++ = (uint8_t)(bpValue >> 16);
    *p++ = (uint8_t)(bpValue >> 8);
    *p++ = (uint8_t)bpValue;
    *p++ = 0x10;
    *p++ = 0x00;
    *p++ = 0x00; // count - 1 = 0
    *p++ = (uint8_t)(xfAddr >> 8);
    *p++ = (uint8_t)xfAddr;
    *p++ = (uint8_t)(xfWord >> 24);
    *p++ = (uint8_t)(xfWord >> 16);
    *p++ = (uint8_t)(xfWord >> 8);
    *p++ = (uint8_t)xfWord;
    *p++ = 0x20;
    *p++ = (uint8_t)(idx >> 8);
    *p++ = (uint8_t)idx;
    *p++ = 0xB0; // size 12 (0xB) << 4 | addr high nibble 0
    *p++ = 0x00; // xf address 0x000
}

static int s_fail = 0;
static void Expect(bool ok, const char* what, uint32_t got, uint32_t want)
{
    if (ok) return;
    std::printf("  FAIL %s: got %08x want %08x\n", what, got, want);
    s_fail++;
}

static void ClearEffects()
{
    s_bp.clear();
    s_xfAddr.clear();
    s_xfWord.clear();
    s_idx.clear();
    s_draw.clear();
}

// Every BP word, indexed-XF word and draw size of one call, in order.
static void CheckExact(const char* name, std::vector<uint32_t> bp, std::vector<uint32_t> idx, std::vector<uint32_t> draws)
{
    std::printf("%s\n", name);
    auto same = [](const char* what, const std::vector<uint32_t>& got, const std::vector<uint32_t>& want) {
        if (got == want) return;
        std::printf("  FAIL %s: got", what);
        for (uint32_t v : got) std::printf(" %08x", v);
        std::printf(" want");
        for (uint32_t v : want) std::printf(" %08x", v);
        std::printf("\n");
        s_fail++;
    };
    same("BP words", s_bp, bp);
    same("indexed XF words", s_idx, idx);
    same("draw vertex sizes", s_draw, draws);
    ClearEffects();
}

static void Bp(uint8_t*& p, uint32_t word)
{
    *p++ = 0x61;
    *p++ = (uint8_t)(word >> 24);
    *p++ = (uint8_t)(word >> 16);
    *p++ = (uint8_t)(word >> 8);
    *p++ = (uint8_t)word;
}

static void CheckCall(const char* name, uint32_t bpWord, uint32_t xfAddr, uint32_t xfWord, uint32_t idxWord)
{
    std::printf("%s\n", name);
    Expect(!s_bp.empty() && s_bp.back() == bpWord, "BP word", s_bp.empty() ? 0 : s_bp.back(), bpWord);
    Expect(!s_xfAddr.empty() && s_xfAddr.back() == xfAddr, "XF address", s_xfAddr.empty() ? 0 : s_xfAddr.back(), xfAddr);
    Expect(!s_xfWord.empty() && s_xfWord.back() == xfWord, "XF word", s_xfWord.empty() ? 0 : s_xfWord.back(), xfWord);
    Expect(!s_idx.empty() && s_idx.back() == idxWord, "indexed XF word", s_idx.empty() ? 0 : s_idx.back(), idxWord);
    s_bp.clear();
    s_xfAddr.clear();
    s_xfWord.clear();
    s_idx.clear();
}

int main()
{
    setenv("SCR_DL_MESH", "0", 1);
    static uint8_t mem[0x10000];
    g_base = mem - 0x80000000u; // PhysPtr(phys) = g_base + 0x80000000 + phys
    const uint32_t addr = 0x1000;
    uint8_t* dl = mem + addr;

    // A: dark colour, light 0 colour word, matrix index 3.
    WriteList(dl, 0x000102, 0x0603, 0x10203040, 3);
    if (!GxDl_TryReplay(addr, 32)) { std::printf("FAIL first call not replayed\n"); return 1; }
    CheckCall("call 1 (compile, bytes A)", 0xE2000102, 0x0603, 0x10203040, 0x0003B000);
    GxDl_TryReplay(addr, 32);
    CheckCall("call 2 (IR hit, bytes A)", 0xE2000102, 0x0603, 0x10203040, 0x0003B000);

    // B: same commands, new values written in place.
    WriteList(dl, 0x0FF0FF, 0x0613, 0xAABBCCDD, 7);
    GxDl_TryReplay(addr, 32);
    CheckCall("call 3 (bytes changed to B, live replay)", 0xE20FF0FF, 0x0613, 0xAABBCCDD, 0x0007B000);
    GxDl_TryReplay(addr, 32);
    CheckCall("call 4 (IR hit, bytes B)", 0xE20FF0FF, 0x0613, 0xAABBCCDD, 0x0007B000);
    ClearEffects();

    // A BP run grows into the padding. Its first word stays where it was.
    {
        uint8_t* run = mem + 0x2000;
        std::memset(run, 0, 32);
        uint8_t* p = run;
        Bp(p, 0xE2000001);
        GxDl_TryReplay(0x2000, 32);
        CheckExact("grow 1 (compile, one BP word)", { 0xE2000001 }, {}, {});
        GxDl_TryReplay(0x2000, 32);
        CheckExact("grow 2 (IR hit, one BP word)", { 0xE2000001 }, {}, {});
        p = run;
        Bp(p, 0xE2000002);
        Bp(p, 0xE4000003);
        GxDl_TryReplay(0x2000, 32);
        CheckExact("grow 3 (bytes changed, two BP words)", { 0xE2000002, 0xE4000003 }, {}, {});
        GxDl_TryReplay(0x2000, 32);
        CheckExact("grow 4 (IR hit, two BP words)", { 0xE2000002, 0xE4000003 }, {}, {});
    }

    // A command is written into the padding after the last compiled one.
    {
        uint8_t* add = mem + 0x3000;
        std::memset(add, 0, 32);
        uint8_t* p = add;
        Bp(p, 0xE2000010);
        GxDl_TryReplay(0x3000, 32);
        CheckExact("append 1 (compile, BP only)", { 0xE2000010 }, {}, {});
        GxDl_TryReplay(0x3000, 32);
        CheckExact("append 2 (IR hit, BP only)", { 0xE2000010 }, {}, {});
        p = add + 8; // past two NOPs
        *p++ = 0x20;
        *p++ = 0x00;
        *p++ = 0x05;
        *p++ = 0xB0;
        *p++ = 0x00;
        GxDl_TryReplay(0x3000, 32);
        CheckExact("append 3 (bytes changed, BP + indexed XF)", { 0xE2000010 }, { 0x0005B000 }, {});
        GxDl_TryReplay(0x3000, 32);
        CheckExact("append 4 (IR hit, BP + indexed XF)", { 0xE2000010 }, { 0x0005B000 }, {});
    }

    // The same bytes under a larger vertex format: the draw takes the first BP
    // command as vertex data, as RunCommands would.
    {
        uint8_t* fmt = mem + 0x4000;
        std::memset(fmt, 0, 32);
        uint8_t* p = fmt;
        *p++ = 0x90; // triangles, VAT 0
        *p++ = 0x00;
        *p++ = 0x01; // one vertex
        *p++ = 0xAA;
        *p++ = 0xBB;
        *p++ = 0xCC;
        *p++ = 0xDD;
        Bp(p, 0xE2000007);
        Bp(p, 0xE4000008);
        g_gx.cp[CP_VCD_LO] = 4;
        GxDl_TryReplay(0x4000, 32);
        CheckExact("format 1 (compile, 4-byte vertex)", { 0xE2000007, 0xE4000008 }, {}, { 4 });
        GxDl_TryReplay(0x4000, 32);
        CheckExact("format 2 (IR hit, 4-byte vertex)", { 0xE2000007, 0xE4000008 }, {}, { 4 });
        g_gx.cp[CP_VCD_LO] = 9;
        GxDl_TryReplay(0x4000, 32);
        CheckExact("format 3 (same bytes, 9-byte vertex)", { 0xE4000008 }, {}, { 9 });
        GxDl_TryReplay(0x4000, 32);
        CheckExact("format 4 (IR hit, 9-byte vertex)", { 0xE4000008 }, {}, { 9 });
        g_gx.cp[CP_VCD_LO] = 4;
        GxDl_TryReplay(0x4000, 32);
        CheckExact("format 5 (back to 4-byte vertex)", { 0xE2000007, 0xE4000008 }, {}, { 4 });
        // Switching back and forth reuses the IR kept for each format: no compiles.
        const uint64_t compiles = GxDl_Stats().compiles;
        for (int i = 0; i < 4; i++)
        {
            g_gx.cp[CP_VCD_LO] = 9;
            GxDl_TryReplay(0x4000, 32);
            CheckExact("format 6 (switch to 9-byte vertex)", { 0xE4000008 }, {}, { 9 });
            g_gx.cp[CP_VCD_LO] = 4;
            GxDl_TryReplay(0x4000, 32);
            CheckExact("format 7 (switch to 4-byte vertex)", { 0xE2000007, 0xE4000008 }, {}, { 4 });
        }
        if (GxDl_Stats().compiles != compiles)
        {
            std::printf("FAIL format switches recompiled %llu times\n",
                        (unsigned long long)(GxDl_Stats().compiles - compiles));
            s_fail++;
        }
        else
            std::printf("format switches: no recompiles\n");
        g_gx.cp[CP_VCD_LO] = 0;
    }

    if (s_fail)
    {
        std::printf("scr_dl_replay_ir_refresh_test FAIL (%d)\n", s_fail);
        return 1;
    }
    std::printf("scr_dl_replay_ir_refresh_test OK\n");
    return 0;
}
