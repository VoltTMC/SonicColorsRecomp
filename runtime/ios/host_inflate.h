#pragma once
// A6d — host zlib inflate/deflate for owned host buffers.
// Not used by guest CPK/AAX paths (those decompress inside recompiled DOL code).
// Available for host tooling, tests, and future async inflate jobs with ordered delivery.
#include <cstddef>
#include <cstdint>
#include <vector>

// Inflate raw zlib (RFC 1950) or gzip streams into `out` (cleared then filled).
// Returns false on corrupt/truncated/exhaustion.
bool HostInflate(const uint8_t* in, size_t inLen, std::vector<uint8_t>& out, size_t maxOut = 64u * 1024u * 1024u);

// Deflate into zlib wrapper (for fixtures). level 1..9 (default 6).
bool HostDeflate(const uint8_t* in, size_t inLen, std::vector<uint8_t>& out, int level = 6);
