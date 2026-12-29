#pragma once
// A7q — Host-native GPU resource ownership / retention / retirement contract.
//
// Not a universal Vulkan resource manager. Documents and tracks what a sealed
// NativeDrawPacket retains (identities + generations) and models A5q fence-aware
// retirement for tests. Vulkan handles stay inside VkGx.
#include <cstdint>
#include <cstring>
#include <string>

struct NativeDrawPacket;

namespace NativeLifetime
{

enum class Kind : uint8_t
{
    GeomVerts = 1,
    GeomIndices = 2,
    TexImage = 3,
    TexSampler = 4,
    XfSnapshot = 5,
    ShaderProgram = 6,
    Pipeline = 7,
    VertexLayout = 8,
    DrawCommand = 9,
    ShaderParams = 10,
    ResourceLayout = 11,
    ResourceBindings = 12,
    FrameOp = 13,          // A7r: clear / XFB / frame-scoped op identity
    RenderTarget = 14,     // A7s: sealed colour/depth attachment set
    ColorAttachment = 15,  // A7t: exact colour attachment resource
    DepthAttachment = 16,  // A7t: exact depth attachment resource
};

// Stable host identity + generation. Generation mismatch ⇒ stale (no silent reuse).
struct Handle
{
    Kind kind = Kind::GeomVerts;
    uint8_t _pad0[7]{};
    uint64_t id = 0;         // opaque: key, content hash mix, or pointer bits
    uint64_t generation = 0; // bumped by owner on replace / arena flip

    bool operator==(const Handle& o) const
    {
        return kind == o.kind && id == o.id && generation == o.generation;
    }
    bool operator!=(const Handle& o) const { return !(*this == o); }
};

constexpr uint8_t kMaxRetains = 32;

// CPU-side retain list sealed with a packet. Values only — no Vk*, no guest VAs.
struct RetainTable
{
    uint8_t schemaVersion = 1;
    uint8_t sealed = 0;
    uint8_t count = 0;
    uint8_t _pad0 = 0;
    Handle items[kMaxRetains]{};

    bool operator==(const RetainTable& o) const;
    bool operator!=(const RetainTable& o) const { return !(*this == o); }
};

struct Stats
{
    uint64_t retainsBuilt = 0;
    uint64_t retainFails = 0;
    uint64_t validates = 0;
    uint64_t validateFails = 0;
    uint64_t staleDetections = 0;
    uint64_t retireQueued = 0;
    uint64_t retireDestroyed = 0;
    uint64_t retireBlocked = 0; // DestroyReady found nothing due to lagging fences
    uint64_t sharedReuse = 0;
    // A116: sticky retain table reuse (patch geom/XF only when stable identity matches)
    uint64_t retainStickyReuse = 0;
    uint64_t retainStickyMiss = 0;
    // A117: sticky hit patched in-place (destination already held sticky stable slots)
    uint64_t retainInPlacePatch = 0;
};

const Stats& GetStats();
void ResetStats();
void ClearRetainSticky(); // A116: drop sticky table without clearing generation map

uint64_t MixId(uint64_t a, uint64_t b);

// Build retain table from a fully assembled (pre-seal) packet snapshot.
bool BuildPacketRetains(const NativeDrawPacket& packet, RetainTable& out, std::string* error = nullptr);
bool ValidateRetains(const RetainTable& t, std::string* error = nullptr);
bool TableContains(const RetainTable& t, Kind kind, uint64_t id);

// Live registry for host generations (tests + packet builders). Not a Vk cache.
uint64_t NextGeneration(Kind kind, uint64_t id);
uint64_t CurrentGeneration(Kind kind, uint64_t id);
void Invalidate(Kind kind, uint64_t id); // bump generation; old handles become stale
bool IsLive(const Handle& h);
// Drop never-invalidated (generation 1) entries for content-hashed ids once the registry
// gets large. Re-registering such an id yields 1 again, so held handles stay valid.
void PruneGenerations();

// ---------------------------------------------------------------------------
// Fence-aware retirement model (A5q rules; used by unit tests / bookkeeping)
// ---------------------------------------------------------------------------
constexpr int kFrameSlots = 3;

struct RetireEntry
{
    uint64_t id = 0;
    uint64_t generation = 0;
    uint64_t retireAfterSubmit = 0; // destroy when every submitted slot completed >= this
    uint8_t destroyed = 0;
    uint8_t _pad0[7]{};
};

struct FenceEpochModel
{
    uint64_t slotCompleted[kFrameSlots]{};
    uint8_t slotSubmitted[kFrameSlots]{}; // A5q: never wait Reset-but-not-submitted
    uint8_t slotRecording[kFrameSlots]{};
    uint64_t submitId = 0;
    RetireEntry queue[64]{};
    uint8_t queueCount = 0;
    uint8_t _pad0[7]{};

    void Reset();
    uint64_t MarkSubmit(int slot); // ++submitId, mark slot submitted, return id
    void SignalComplete(int slot, uint64_t sid);
    void BeginRecording(int slot); // Reset fence class — not waitable
    void EndRecording(int slot);

    // Evict from lookup: queue for destroy; do not destroy immediately.
    bool QueueRetire(uint64_t id, uint64_t generation, uint64_t afterSubmit, std::string* error = nullptr);

    // Wait only submitted, non-recording slots (A5q deadlock avoidance).
    int WaitableSlotCount() const;
    void WaitAllSubmittedTo(uint64_t need);

    // Destroy entries whose retireAfter is satisfied by all waitable slots'
    // completed watermarks. Returns number destroyed this call.
    int DestroyReady();
};

} // namespace NativeLifetime
