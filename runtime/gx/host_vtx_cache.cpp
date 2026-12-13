#include "host_vtx_cache.h"
#include "../kernel/memory.h"

#include <cstdlib>
#include <cstring>
#include <list>
#include <unordered_map>

namespace {

constexpr uint64_t kCapBytes = 64ull << 20;

uint64_t Mix(uint64_t h, const void* data, size_t n)
{
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 0x100000001B3ull;
    }
    return h;
}

bool Enabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_HOST_VTX_CACHE");
        // Default off: the Tropical Resort gate hit ~8% and unique_xfb fell (~39 → ~16).
        s = (e && e[0] == '1') ? 1 : 0;
    }
    return s != 0;
}

void MixArraySample(uint64_t& h, uint32_t base, uint32_t stride)
{
    if (!base) return;
    h = Mix(h, PhysPtr(base), 32);
    if (stride)
        h = Mix(h, PhysPtr(base + stride * 8u), 32);
}

uint64_t ArraySum(const NativeVertex::InputSnapshot& in)
{
    const VertexLayout& l = in.layout;
    uint64_t h = 0xC0FFEEULL;
    auto mixIdx = [&](int slot, uint8_t kind) {
        if (kind >= 2) MixArraySample(h, in.arrayBaseEa[slot], in.arrayStride[slot]);
    };
    mixIdx(0, l.pos);
    mixIdx(1, l.nrm);
    mixIdx(2, l.col[0]);
    mixIdx(3, l.col[1]);
    for (int t = 0; t < 8; t++)
        mixIdx(4 + t, l.tex[t]);
    return h;
}

bool ProbeOn()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_VTX_KEY_PROBE");
        s = (e && e[0] == '1') ? 1 : 0;
    }
    return s != 0;
}

uint64_t WideMix(uint64_t h, const void* data, size_t n)
{
    const auto* p = static_cast<const uint8_t*>(data);
    const auto* end = p + n;
    while (p + 8 <= end)
    {
        uint64_t w;
        memcpy(&w, p, 8);
        h ^= w;
        h *= 0x100000001B3ull;
        p += 8;
    }
    while (p < end)
    {
        h ^= *p++;
        h *= 0x100000001B3ull;
    }
    return h;
}

// Index-stream identity only. defaultMtx is excluded so the same mesh in another
// slot counts as a repeat. No vertex payload is stored.
uint64_t ProbeKey(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count)
{
    uint64_t h = 0x9E3779B97F4A7C15ull;
    h = WideMix(h, &in.layout, sizeof(in.layout));
    h = WideMix(h, in.arrayBaseEa, sizeof(in.arrayBaseEa));
    h = WideMix(h, in.arrayStride, sizeof(in.arrayStride));
    h = WideMix(h, &count, sizeof(count));
    if (src && count && in.layout.size)
    {
        const size_t n = (size_t)count * in.layout.size;
        h = WideMix(h, src, n > (64u << 10) ? (64u << 10) : n);
    }
    return h;
}

struct ProbeSlot
{
    uint64_t key = 0;
    uint32_t gen = 0;
};
ProbeSlot g_probe[1 << 16];
uint32_t g_probeGen = 1;

uint64_t DrawKey(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count)
{
    uint64_t h = 0x9E3779B97F4A7C15ull;
    h = Mix(h, &in.layout, sizeof(in.layout));
    h = Mix(h, in.arrayBaseEa, sizeof(in.arrayBaseEa));
    h = Mix(h, in.arrayStride, sizeof(in.arrayStride));
    // Slot indices written into HostVertex::mtx. Matrix float values stay out so bones can move.
    h = Mix(h, in.defaultMtx, sizeof(in.defaultMtx));
    h = Mix(h, &count, sizeof(count));
    if (src && count && in.layout.size)
    {
        const size_t n = (size_t)count * in.layout.size;
        h = Mix(h, src, n > (256u << 10) ? (256u << 10) : n);
        if (n > (256u << 10))
            h = Mix(h, src + (n - 64), 64);
    }
    return h;
}

struct Entry
{
    uint64_t sum = 0;
    uint32_t count = 0;
    std::vector<HostVertex> verts;
    std::vector<uint8_t> skip;
    std::list<uint64_t>::iterator lru;
};

std::unordered_map<uint64_t, Entry> g_map;
std::list<uint64_t> g_lru;
uint64_t g_bytes = 0;
uint64_t g_hits = 0, g_misses = 0, g_evicts = 0;

uint64_t EntryBytes(const Entry& e)
{
    return e.verts.size() * sizeof(HostVertex) + e.skip.size();
}

void EvictOne()
{
    if (g_lru.empty()) return;
    const uint64_t key = g_lru.back();
    g_lru.pop_back();
    auto it = g_map.find(key);
    if (it == g_map.end()) return;
    g_bytes -= EntryBytes(it->second);
    g_map.erase(it);
    g_evicts++;
}

} // namespace

bool HostVtxCache_Enabled() { return Enabled(); }

void HostVtxCache_Clear()
{
    g_map.clear();
    g_lru.clear();
    g_bytes = 0;
    if (++g_probeGen == 0)
    {
        memset(g_probe, 0, sizeof(g_probe));
        g_probeGen = 1;
    }
}

bool HostVtxCache_TryCopy(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                          HostVertex* out, std::vector<uint8_t>& skip)
{
    if (ProbeOn() && !Enabled() && count)
    {
        const uint64_t key = ProbeKey(in, src, count);
        ProbeSlot& slot = g_probe[key & ((1u << 16) - 1)];
        if (slot.gen == g_probeGen && slot.key == key)
            g_hits++;
        else
        {
            slot.gen = g_probeGen;
            slot.key = key;
            g_misses++;
        }
        return false;
    }
    if (!Enabled() || !count || !out) return false;
    const uint64_t key = DrawKey(in, src, count);
    const uint64_t sum = ArraySum(in);
    auto it = g_map.find(key);
    if (it == g_map.end() || it->second.sum != sum || it->second.count != count)
    {
        g_misses++;
        return false;
    }
    std::memcpy(out, it->second.verts.data(), count * sizeof(HostVertex));
    skip = it->second.skip;
    g_lru.splice(g_lru.begin(), g_lru, it->second.lru);
    g_hits++;
    return true;
}

void HostVtxCache_Store(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                        const HostVertex* verts, const std::vector<uint8_t>& skip)
{
    if (!Enabled() || !count || !verts) return;
    if (count > 16384) return;
    const uint64_t key = DrawKey(in, src, count);
    const uint64_t sum = ArraySum(in);
    const uint64_t need = (uint64_t)count * sizeof(HostVertex) + skip.size();
    auto it = g_map.find(key);
    if (it != g_map.end())
    {
        g_bytes -= EntryBytes(it->second);
        g_lru.erase(it->second.lru);
        g_map.erase(it);
    }
    while (g_bytes + need > kCapBytes && !g_lru.empty())
        EvictOne();
    if (g_bytes + need > kCapBytes) return;
    Entry e;
    e.sum = sum;
    e.count = count;
    e.verts.assign(verts, verts + count);
    e.skip = skip;
    g_lru.push_front(key);
    e.lru = g_lru.begin();
    g_bytes += EntryBytes(e);
    g_map.emplace(key, std::move(e));
}

void HostVtxCache_Take(uint64_t& hits, uint64_t& misses, uint64_t& bytes, uint64_t& evictions)
{
    hits = g_hits;
    misses = g_misses;
    evictions = g_evicts;
    bytes = g_bytes;
    g_hits = g_misses = g_evicts = 0;
}
