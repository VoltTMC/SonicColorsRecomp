#pragma once
#include <atomic>
#include <cstdint>

// PI interrupt causes
enum : uint32_t
{
    INT_CAUSE_PI = 0x1,
    INT_CAUSE_RSW = 0x2,
    INT_CAUSE_DI = 0x4,
    INT_CAUSE_SI = 0x8,
    INT_CAUSE_EXI = 0x10,
    INT_CAUSE_AI = 0x20,
    INT_CAUSE_DSP = 0x40,
    INT_CAUSE_MEMORY = 0x80,
    INT_CAUSE_VI = 0x100,
    INT_CAUSE_PE_TOKEN = 0x200,
    INT_CAUSE_PE_FINISH = 0x400,
    INT_CAUSE_CP = 0x800,
    INT_CAUSE_DEBUG = 0x1000,
    INT_CAUSE_HSP = 0x2000,
    INT_CAUSE_WII_IPC = 0x4000,
    INT_CAUSE_RST_BUTTON = 0x10000,
};

void HW_Init();
bool HW_PIInterruptPending();
void PI_SetInterrupt(uint32_t cause, bool set);
// Raised and unmasked PI causes (INT_CAUSE_* bits), for the idle-wait report.
uint32_t HW_PIPendingCauses();

// Per-block register handlers. 16-bit blocks get read16/write16, 32-bit blocks
// read32/write32; the dispatcher splits/merges accesses as needed.
uint16_t CP_Read16(uint32_t off);
void CP_Write16(uint32_t off, uint16_t v);
uint16_t PE_Read16(uint32_t off);
void PE_Write16(uint32_t off, uint16_t v);
uint16_t VI_Read16(uint32_t off);
void VI_Write16(uint32_t off, uint16_t v);
uint32_t PI_Read32(uint32_t off);
void PI_Write32(uint32_t off, uint32_t v);
uint16_t MI_Read16(uint32_t off);
void MI_Write16(uint32_t off, uint16_t v);
uint16_t DSP_Read16(uint32_t off);
void DSP_Write16(uint32_t off, uint16_t v);
uint32_t DSP_Read32(uint32_t off);
void DSP_Write32(uint32_t off, uint32_t v);
uint32_t SI_Read32(uint32_t off);
void SI_Write32(uint32_t off, uint32_t v);
uint32_t EXI_Read32(uint32_t off);
void EXI_Write32(uint32_t off, uint32_t v);
uint32_t AI_Read32(uint32_t off);
void AI_Write32(uint32_t off, uint32_t v);
uint32_t HLW_Read32(uint32_t off);
void HLW_Write32(uint32_t off, uint32_t v);
uint32_t DI_Read32(uint32_t off);
void DI_Write32(uint32_t off, uint32_t v);

// Bumps when the PI FIFO base changes. The gather path caches "recording to RAM"
// against this so a display-list byte does not call into the PI block.
extern std::atomic<uint32_t> g_piFifoGen;

// Guest display-list words. The hot path is an inline store into the GPU ring;
// GPFifo_Write32 is the slow path (recording, wrap, ring pressure).
struct GxWordPipe
{
    uint8_t* ring = nullptr;
    size_t localW = 0;
    size_t credit = 0;
    uint32_t gather = 0;
    bool live = false;
    bool recording = false;
    bool recDirty = true;
};
extern GxWordPipe g_wordPipe;
extern std::atomic<size_t> g_wordRingR;
extern std::atomic<size_t> g_wordRingW;
void GxWordPipe_Commit();
void GPFifo_Write8(uint8_t v);
void GPFifo_Write16(uint16_t v);
void GPFifo_Write32(uint32_t v);

inline void GxWordPipe_Write(uint32_t v)
{
    constexpr size_t RING = 32u << 20;
    GxWordPipe& p = g_wordPipe;
    if (!p.live || !p.ring || p.recording || p.recDirty)
    {
        GPFifo_Write32(v);
        return;
    }
    if (p.credit < 4)
    {
        // Acquire: the GX thread has finished reading the bytes before ringR (free on x86).
        const size_t used = p.localW - g_wordRingR.load(std::memory_order_acquire);
        if (used > RING - 256)
        {
            GPFifo_Write32(v);
            return;
        }
        p.credit = RING - used - 128;
    }
    const size_t off = p.localW & (RING - 1);
    if (p.credit < 4 || off > RING - 4 || (off & 3) != 0)
    {
        GPFifo_Write32(v);
        return;
    }
    p.credit -= 4;
    *reinterpret_cast<uint32_t*>(p.ring + off) = __builtin_bswap32(v);
    p.localW += 4;
    p.gather += 4;
    // The hardware gather pipe hands the FIFO to the GPU every 32 bytes. Holding
    // more than that stalls boot: the game waits on a command the GPU never sees.
    if (p.gather >= 32)
        GxWordPipe_Commit();
}

// EFB peek/poke (0xC8000000)
// Waits for the GX thread to drain; the lock keeps it idle while held.
#include <mutex>
std::unique_lock<std::mutex> GX_SyncGPU();
void GX_StartThread();
uint32_t EFB_Read32(uint32_t ea);
void EFB_Write32(uint32_t ea, uint32_t v);

// module init
void VI_Init();
void EXI_Init();
void DSP_Init();
void SI_Init();
void IPC_Init();
void GX_Init();

// IPC (used by IOS)
void IPC_GenerateReply(uint32_t addr);
void IPC_GenerateAck();
