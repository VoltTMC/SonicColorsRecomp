#pragma once
// A7j — Host-native draw command + index representation (backend-independent).
//
// GX primitive modes are expanded at the compatibility boundary into list topologies
// with host U32 indices. Vulkan consumes NativeDraw::Command only — no GX prim enums.
#include "native_vertex_layout.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace NativeDraw
{

enum class Topology : uint8_t
{
    TriangleList = 0,
    LineList = 1,
    PointList = 2,
};

enum class IndexType : uint8_t
{
    None = 0, // non-indexed (unused by current Colors path — all draws expand to indices)
    U16 = 1,  // reserved; not emitted by the current expander
    U32 = 2,  // host-endian uint32 indices (sole type after GX expansion)
};

// Immutable sealed draw description. No GX types, no guest VAs, no Vk* handles.
// Buffer pointers live on GfxDrawBatch (A7b-owned); this holds ranges + topology.
struct Command
{
    Topology topology = Topology::TriangleList;
    IndexType indexType = IndexType::U32;
    uint8_t indexed = 1;
    uint8_t schemaVersion = 1;
    uint32_t indexCount = 0;
    uint32_t firstIndex = 0;   // element index into sealed index stream
    uint32_t vertexCount = 0;
    uint32_t firstVertex = 0;
    int32_t baseVertex = 0;
    uint32_t instanceCount = 1;
    uint32_t firstInstance = 0;
    uint32_t indexByteOffset = 0;
    uint32_t indexByteSize = 0;
    uint32_t vertexByteOffset = 0;
    uint32_t vertexByteSize = 0;
    uint32_t vertexStride = 0;
    uint32_t _pad = 0;
    // Interned layout identity (pointer stable for process lifetime).
    const NativeVertex::Layout* vertexLayout = nullptr;

    bool operator==(const Command& o) const
    {
        return topology == o.topology && indexType == o.indexType && indexed == o.indexed &&
               schemaVersion == o.schemaVersion && indexCount == o.indexCount &&
               firstIndex == o.firstIndex && vertexCount == o.vertexCount &&
               firstVertex == o.firstVertex && baseVertex == o.baseVertex &&
               instanceCount == o.instanceCount && firstInstance == o.firstInstance &&
               indexByteOffset == o.indexByteOffset && indexByteSize == o.indexByteSize &&
               vertexByteOffset == o.vertexByteOffset && vertexByteSize == o.vertexByteSize &&
               vertexStride == o.vertexStride && vertexLayout == o.vertexLayout;
    }
    bool operator!=(const Command& o) const { return !(*this == o); }
};

struct Stats
{
    uint64_t seals = 0;
    uint64_t sealFails = 0;
    uint64_t alreadySealed = 0;
    uint64_t expansions = 0;
    uint64_t expandFails = 0;
    uint64_t indexValidations = 0;
    uint64_t indexValidationFails = 0;
    uint64_t indexBytesIn = 0;  // source index bytes at seal (host U32 stream)
    uint64_t indexBytesOut = 0; // sealed index bytes (same type — no recompression)
    uint64_t indexedDraws = 0;
    uint64_t nonIndexedDraws = 0;
    uint64_t topoTri = 0;
    uint64_t topoLine = 0;
    uint64_t topoPoint = 0;
    uint64_t uniqueCommands = 0;
    uint64_t internHits = 0;
    uint64_t internMisses = 0;
};

const Stats& GetStats();
void ResetStats();

uint32_t IndexTypeBytes(IndexType t);
Topology TopologyFromUint8(uint8_t t); // GfxTopo / PipeKey numeric

// Build a sealed command from already-host geometry parameters.
bool BuildCommand(Topology topo, IndexType indexType, uint32_t indexCount, uint32_t vertexCount,
                  uint32_t vertexStride, const NativeVertex::Layout* layout, Command& out,
                  std::string* error = nullptr);

const Command* Intern(const Command& c);

// Validate host U32 indices against [0, vertexCount).
bool ValidateU32Indices(const uint32_t* indices, uint32_t indexCount, uint32_t vertexCount,
                        std::string* error = nullptr);

// GX primitive (0..7) → host list topology + U32 indices. Same semantics as Render_Draw.
// `skip` may be null; when non-null, length must be vertexCount (local 0..count-1).
bool ExpandGxPrimitive(int gxPrim, uint32_t vertexBase, uint32_t vertexCount, const uint8_t* skip,
                       std::vector<uint32_t>& outIndices, Topology& outTopo,
                       std::string* error = nullptr);

} // namespace NativeDraw
