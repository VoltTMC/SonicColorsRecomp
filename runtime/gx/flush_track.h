#pragma once
// Cache-flush tracking for guest RAM.
//
// On a Wii, the GPU reads display lists and vertex data straight from RAM. Memory the
// CPU wrote has to be flushed from the data cache (dcbf / dcbst, through DCFlushRange
// and DCStoreRange) before the GPU sees it. Devices (disc, NAND, the gather pipe while
// recording a display list) write RAM directly and need no flush.
//
// Every flushed 32-byte line and every host device write stores the current epoch in a
// per-line table. A reader that advanced the epoch before it last looked at a range can
// tell whether anything in that range was flushed or written since.
//
// gx_dl_replay.cpp uses it to skip re-hashing a display list none of whose lines was
// flushed or written since its last hash (SCR_DL_HASH_SKIP, on by default), and for a
// check-only mode (SCR_DL_FLUSH_CHECK=1) that counts lists changed with neither.
#include <cstdint>

// dcbf / dcbst (recompiled code, any guest address). Records the 32-byte line.
void FlushTrack_OnFlush(uint32_t ea);
// A host device wrote [addr, addr + len) of guest RAM. addr may be physical or virtual.
void FlushTrack_MarkHostWrite(uint32_t addr, uint32_t len);
// Advance the epoch and return the new value. Lines flushed from now on compare >= it.
uint64_t FlushTrack_Advance();
// True when a line of [physAddr, physAddr + size) was flushed or written at or after
// `epoch` (a value FlushTrack_Advance returned before the range was last read). Also
// true for epoch 0, an empty range, or a range outside RAM.
bool FlushTrack_RangeTouchedSince(uint32_t physAddr, uint32_t size, uint64_t epoch);
