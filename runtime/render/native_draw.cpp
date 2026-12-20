#include "native_draw.h"

#include <cstddef>
#include <memory>
#include <unordered_map>

namespace NativeDraw
{
namespace
{
Stats s_stats{};

uint64_t Fnv1a64(const void* data, size_t n, uint64_t h = 14695981039346656037ull)
{
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

struct Bucket
{
    std::vector<std::unique_ptr<Command>> entries;
};
std::unordered_map<uint64_t, Bucket> s_intern;

uint64_t HashCommand(const Command& c)
{
    // Layout pointer participates as address identity (interned layouts are stable).
    uint64_t h = Fnv1a64(&c, offsetof(Command, vertexLayout));
    const uintptr_t lp = reinterpret_cast<uintptr_t>(c.vertexLayout);
    return Fnv1a64(&lp, sizeof(lp), h);
}
} // namespace

const Stats& GetStats() { return s_stats; }

void ResetStats() { s_stats = {}; }

uint32_t IndexTypeBytes(IndexType t)
{
    switch (t)
    {
    case IndexType::U16: return 2;
    case IndexType::U32: return 4;
    case IndexType::None: return 0;
    }
    return 0;
}

Topology TopologyFromUint8(uint8_t t)
{
    if (t == 1) return Topology::LineList;
    if (t == 2) return Topology::PointList;
    return Topology::TriangleList;
}

bool BuildCommand(Topology topo, IndexType indexType, uint32_t indexCount, uint32_t vertexCount,
                  uint32_t vertexStride, const NativeVertex::Layout* layout, Command& out,
                  std::string* error)
{
    std::memset(&out, 0, sizeof(out));
    out.topology = topo;
    out.indexType = indexType;
    out.indexed = (indexType != IndexType::None && indexCount > 0) ? 1 : 0;
    out.schemaVersion = 1;
    out.indexCount = indexCount;
    out.firstIndex = 0;
    out.vertexCount = vertexCount;
    out.firstVertex = 0;
    out.baseVertex = 0;
    out.instanceCount = 1;
    out.firstInstance = 0;
    out.indexByteOffset = 0;
    out.indexByteSize = indexCount * IndexTypeBytes(indexType);
    out.vertexByteOffset = 0;
    out.vertexByteSize = vertexCount * vertexStride;
    out.vertexStride = vertexStride;
    out.vertexLayout = layout;

    if (out.schemaVersion != 1 || (out.indexed && IndexTypeBytes(indexType) == 0))
    {
        s_stats.sealFails++;
        if (error) *error = "NativeDraw: invalid index type";
        return false;
    }
    if (out.indexed && indexCount &&
        (uint64_t)indexCount * IndexTypeBytes(indexType) != out.indexByteSize)
    {
        s_stats.sealFails++;
        if (error) *error = "NativeDraw: index size overflow";
        return false;
    }
    if (vertexCount && vertexStride &&
        (uint64_t)vertexCount * vertexStride != out.vertexByteSize)
    {
        s_stats.sealFails++;
        if (error) *error = "NativeDraw: vertex size overflow";
        return false;
    }
    return true;
}

const Command* Intern(const Command& c)
{
    const uint64_t h = HashCommand(c);
    Bucket& b = s_intern[h];
    for (auto& e : b.entries)
    {
        if (*e == c)
        {
            s_stats.internHits++;
            return e.get();
        }
    }
    s_stats.internMisses++;
    auto owned = std::make_unique<Command>(c);
    const Command* p = owned.get();
    b.entries.push_back(std::move(owned));
    s_stats.uniqueCommands = 0;
    for (auto& kv : s_intern)
        s_stats.uniqueCommands += kv.second.entries.size();
    return p;
}

bool ValidateU32Indices(const uint32_t* indices, uint32_t indexCount, uint32_t vertexCount,
                        std::string* error)
{
    s_stats.indexValidations++;
    if (indexCount == 0) return true;
    if (!indices)
    {
        s_stats.indexValidationFails++;
        if (error) *error = "NativeDraw: null indices";
        return false;
    }
    if (vertexCount == 0)
    {
        s_stats.indexValidationFails++;
        if (error) *error = "NativeDraw: indices without vertices";
        return false;
    }
    for (uint32_t i = 0; i < indexCount; i++)
    {
        if (indices[i] >= vertexCount)
        {
            s_stats.indexValidationFails++;
            if (error) *error = "NativeDraw: index out of range";
            return false;
        }
    }
    return true;
}

bool ExpandGxPrimitive(int gxPrim, uint32_t vertexBase, uint32_t vertexCount, const uint8_t* skip,
                       std::vector<uint32_t>& outIndices, Topology& outTopo, std::string* error)
{
    // Matches renderer.cpp Render_Draw expansion (list topologies only).
    if (gxPrim < 0 || gxPrim > 7)
    {
        s_stats.expandFails++;
        if (error) *error = "NativeDraw: unsupported GX primitive";
        return false;
    }
    if (gxPrim == 5 || gxPrim == 6)
        outTopo = Topology::LineList;
    else if (gxPrim == 7)
        outTopo = Topology::PointList;
    else
        outTopo = Topology::TriangleList;

    // A140: reserve index capacity for the common prims (avoids repeated vector growth).
    {
        size_t need = 0;
        switch (gxPrim)
        {
        case 0:
        case 1: need = (size_t)(vertexCount / 4) * 6 + (vertexCount % 4 == 3 ? 3 : 0); break;
        case 2: need = (size_t)(vertexCount / 3) * 3; break;
        case 3:
        case 4: need = vertexCount >= 2 ? (size_t)(vertexCount - 2) * 3 : 0; break;
        case 5: need = (size_t)(vertexCount / 2) * 2; break;
        case 6: need = vertexCount >= 1 ? (size_t)(vertexCount - 1) * 2 : 0; break;
        case 7: need = vertexCount; break;
        default: break;
        }
        const size_t want = outIndices.size() + need;
        if (want > outIndices.capacity()) outIndices.reserve(want);
    }

    // A140: null-skip fast path — hot outdoor draws pass skip=nullptr.
    // A160: resize once + raw writes (avoid per-index push_back / capacity checks).
    if (!skip)
    {
        switch (gxPrim)
        {
        case 0:
        case 1:
        {
            const size_t old = outIndices.size();
            const bool tail = vertexCount % 4 == 3;
            const size_t add = (size_t)(vertexCount / 4) * 6 + (tail ? 3 : 0);
            outIndices.resize(old + add);
            uint32_t* dst = outIndices.data() + old;
            for (uint32_t i = 0; i + 3 < vertexCount; i += 4)
            {
                dst[0] = vertexBase + i;
                dst[1] = vertexBase + i + 1;
                dst[2] = vertexBase + i + 2;
                dst[3] = vertexBase + i;
                dst[4] = vertexBase + i + 2;
                dst[5] = vertexBase + i + 3;
                dst += 6;
            }
            // Three vertices left over draw one triangle (Dolphin IndexGenerator
            // AddQuads). Dropping them left a hole at the end of the run.
            if (tail)
            {
                dst[0] = vertexBase + vertexCount - 3;
                dst[1] = vertexBase + vertexCount - 2;
                dst[2] = vertexBase + vertexCount - 1;
            }
            s_stats.expansions++;
            return true;
        }
        case 2:
        {
            const size_t old = outIndices.size();
            const size_t add = (size_t)(vertexCount / 3) * 3;
            outIndices.resize(old + add);
            uint32_t* dst = outIndices.data() + old;
            for (uint32_t i = 0; i + 2 < vertexCount; i += 3)
            {
                dst[0] = vertexBase + i;
                dst[1] = vertexBase + i + 1;
                dst[2] = vertexBase + i + 2;
                dst += 3;
            }
            s_stats.expansions++;
            return true;
        }
        case 3:
        {
            const size_t old = outIndices.size();
            const size_t add = vertexCount >= 2 ? (size_t)(vertexCount - 2) * 3 : 0;
            outIndices.resize(old + add);
            uint32_t* dst = outIndices.data() + old;
            for (uint32_t i = 0; i + 2 < vertexCount; i++)
            {
                if (i & 1)
                {
                    dst[0] = vertexBase + i + 1;
                    dst[1] = vertexBase + i;
                    dst[2] = vertexBase + i + 2;
                }
                else
                {
                    dst[0] = vertexBase + i;
                    dst[1] = vertexBase + i + 1;
                    dst[2] = vertexBase + i + 2;
                }
                dst += 3;
            }
            s_stats.expansions++;
            return true;
        }
        case 4:
        {
            const size_t old = outIndices.size();
            const size_t add = vertexCount >= 2 ? (size_t)(vertexCount - 2) * 3 : 0;
            outIndices.resize(old + add);
            uint32_t* dst = outIndices.data() + old;
            for (uint32_t i = 1; i + 1 < vertexCount; i++)
            {
                dst[0] = vertexBase;
                dst[1] = vertexBase + i;
                dst[2] = vertexBase + i + 1;
                dst += 3;
            }
            s_stats.expansions++;
            return true;
        }
        default:
            break;
        }
    }

    auto skipped = [&](uint32_t local) -> bool {
        return skip && local < vertexCount && skip[local] != 0;
    };
    auto emitTri = [&](uint32_t a, uint32_t b, uint32_t c) {
        if (skipped(a) || skipped(b) || skipped(c)) return;
        outIndices.push_back(vertexBase + a);
        outIndices.push_back(vertexBase + b);
        outIndices.push_back(vertexBase + c);
    };

    switch (gxPrim)
    {
    case 0:
    case 1: // quads → two triangles, winding (0,1,2)+(0,2,3)
        for (uint32_t i = 0; i + 3 < vertexCount; i += 4)
        {
            emitTri(i, i + 1, i + 2);
            emitTri(i, i + 2, i + 3);
        }
        if (vertexCount % 4 == 3)
            emitTri(vertexCount - 3, vertexCount - 2, vertexCount - 1);
        break;
    case 2: // triangles
        for (uint32_t i = 0; i + 2 < vertexCount; i += 3)
            emitTri(i, i + 1, i + 2);
        break;
    case 3: // strip (odd swaps preserve winding)
        for (uint32_t i = 0; i + 2 < vertexCount; i++)
        {
            if (i & 1) emitTri(i + 1, i, i + 2);
            else emitTri(i, i + 1, i + 2);
        }
        break;
    case 4: // fan
        for (uint32_t i = 1; i + 1 < vertexCount; i++)
            emitTri(0, i, i + 1);
        break;
    case 5: // lines
        for (uint32_t i = 0; i + 1 < vertexCount; i += 2)
        {
            if (skipped(i) || skipped(i + 1)) continue;
            outIndices.push_back(vertexBase + i);
            outIndices.push_back(vertexBase + i + 1);
        }
        break;
    case 6: // line strip → line list pairs
        for (uint32_t i = 0; i + 1 < vertexCount; i++)
        {
            if (skipped(i) || skipped(i + 1)) continue;
            outIndices.push_back(vertexBase + i);
            outIndices.push_back(vertexBase + i + 1);
        }
        break;
    case 7: // points
        for (uint32_t i = 0; i < vertexCount; i++)
        {
            if (skipped(i)) continue;
            outIndices.push_back(vertexBase + i);
        }
        break;
    }
    s_stats.expansions++;
    return true;
}

} // namespace NativeDraw
