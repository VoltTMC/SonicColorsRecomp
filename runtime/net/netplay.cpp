// Online player-state sync — proof of concept (see netplay.h).
//
// Local state (guest thread, read-only):
//   player shell  from PlayerGetPos / PlayerGetWorldMtxPtr / BoostPluginTick hooks
//   body          shell +0x28 → +0x84        (docs/FRAME_RATE.md A1b)
//   position      body +0x58  (fn_80033C08, the game's main position accessor)
//   orientation   body +0x74, 3×4 MTX (rows); fn_80053BB0 reads its column 2 as forward
// (Not +0x168: that is the up vector fn_80033C34 copies. Not +0x0C: that is a Vec3,
//  +0xA4 + +0xB0, built by fn_800533E8 — see docs/NETPLAY.md.)
//   stage         MusicMod_CurrentStage() (e.g. "stg110")
//
// Network (own thread): UDP, IPv4. Host relays each client's packets to every other client
// and sends its own state to all of them; a client sends to the host only. 30 sends/s,
// a player is dropped after 5 s of silence. Nothing received is written into the game.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using SockT = SOCKET;
using SockLen = int;
static constexpr SockT kBadSock = INVALID_SOCKET;
static void CloseSock(SockT s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
using SockT = int;
using SockLen = socklen_t;
static constexpr SockT kBadSock = -1;
static void CloseSock(SockT s) { close(s); }
#endif

#include "netplay.h"
#include "netplay_internal.h"
#include "../config.h"
#include "../debug/pose_capture.h"
#include "../gx/gx_state.h"
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <random>
#include <thread>

const char* MusicMod_CurrentStage();

namespace {

static_assert(std::endian::native == std::endian::little, "packet layout assumes little-endian hosts");

constexpr uint16_t kProtoVersion = 7;   // 7: session key + reject packet   // 6: player colour in the state packet   // 2: bone pose packets; 3: drawn-model packets; 4: split bones
constexpr uint8_t kPktState = 1;
constexpr uint8_t kPktPose = 2;
constexpr uint8_t kPktModels = 3;
constexpr uint8_t kPktReject = 4;   // host → refused player: why (kReject*)
constexpr uint8_t kRejectPassword = 1;
constexpr uint8_t kRejectFull = 2;
constexpr size_t kMaxClients = 8;   // players besides the host (= puppets drawn, 8)
constexpr uint8_t kFlagPlayerValid = 1;
constexpr int kSendHz = 60;            // at most; never more than one update per game frame
constexpr int64_t kKeepAliveMs = 100;  // while the game makes no new frames (loading)
constexpr int64_t kTimeoutMs = 5000;
constexpr uint64_t kShellStaleFrames = 60;   // no player hook for this long → not in a stage

#pragma pack(push, 1)
struct StatePkt
{
    char magic[4];        // "SCRN"
    uint16_t version;
    uint8_t type;
    uint8_t flags;
    uint32_t playerId;    // random per session
    uint32_t seq;         // per-sender send counter
    uint32_t simFrame;    // sender's guest frame index (low 32 bits)
    char name[16];
    char stage[16];
    float pos[3];
    float rot[9];         // rows of the body world matrix (orientation only)
    uint32_t color;       // chosen colour 0xRRGGBB | kColorSet; 0: automatic (from the id)
    uint32_t key;         // session password hash (FNV-1a), 0 = no password
};
struct RejectPkt
{
    char magic[4];
    uint16_t version;
    uint8_t type;         // kPktReject
    uint8_t reason;
};
#pragma pack(pop)
static_assert(sizeof(StatePkt) == 108);
static_assert(sizeof(RejectPkt) == 8);
constexpr uint32_t kColorSet = 0x01000000u;

// Bone pose (see netplay_internal.h NetBonePose), split so each packet fits one MTU:
// 24-byte header + count × 12 half floats for bones [first, first + count) of total.
// Sonic's 78 bones go as 56 + 22.
constexpr int kBonesPerPacket = 56;
#pragma pack(push, 1)
struct PosePkt
{
    char magic[4];        // "SCRN"
    uint16_t version;
    uint8_t type;         // kPktPose
    uint8_t count;        // bones in this packet
    uint32_t playerId;
    uint32_t seq;
    uint32_t modelKey;
    uint8_t first;
    uint8_t total;
    uint8_t pad[2];
    uint16_t half[kBonesPerPacket * 12];
};
// Player models drawn this frame and their roots relative to the player (eyes, ball, …).
struct ModelsPkt
{
    char magic[4];
    uint16_t version;
    uint8_t type;         // kPktModels
    uint8_t count;
    uint32_t playerId;
    uint32_t seq;
    struct Entry
    {
        uint32_t key;
        uint16_t rel[12];
        uint8_t vis[kNetMaxBones / 8];   // node visibility bits
    } e[kNetMaxDrawn];
};
#pragma pack(pop)
constexpr int kPoseHeader = 24;
static_assert(offsetof(PosePkt, half) == kPoseHeader);
constexpr int kModelsHeader = 16;
constexpr int kModelsEntry = 28 + kNetMaxBones / 8;
static_assert(offsetof(ModelsPkt, e) == kModelsHeader && sizeof(ModelsPkt::Entry) == kModelsEntry);

uint16_t ToHalf(float f)
{
    const uint32_t x = std::bit_cast<uint32_t>(f);
    const uint32_t sign = (x >> 16) & 0x8000u;
    int32_t e = (int32_t)((x >> 23) & 0xFF) - 127 + 15;
    uint32_t m = x & 0x7FFFFFu;
    if (((x >> 23) & 0xFF) == 0xFF) return (uint16_t)(sign | 0x7C00u);   // inf/nan → inf
    if (e >= 31) return (uint16_t)(sign | 0x7BFFu);                      // clamp to max
    if (e <= 0)
    {
        if (e < -10) return (uint16_t)sign;
        m |= 0x800000u;
        const uint32_t shift = (uint32_t)(14 - e);
        uint32_t h = m >> shift;
        if ((m >> (shift - 1)) & 1u) h++;
        return (uint16_t)(sign | h);
    }
    uint32_t h = sign | ((uint32_t)e << 10) | (m >> 13);
    if (m & 0x1000u) h++;   // round (carry into the exponent is correct)
    return (uint16_t)h;
}

float FromHalf(uint16_t h)
{
    const uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
    const uint32_t e = (h >> 10) & 0x1F, m = h & 0x3FFu;
    if (e == 0)
    {
        if (!m) return std::bit_cast<float>(sign);
        const float f = (float)m / 1024.0f / 16384.0f;   // 2^-14 subnormal
        return sign ? -f : f;
    }
    if (e == 31) return std::bit_cast<float>(sign | 0x7F800000u);
    return std::bit_cast<float>(sign | ((e - 15 + 127) << 23) | (m << 13));
}

enum class Mode { Off, Host, Join };

struct Remote
{
    NetBonePose bones;
    uint32_t poseSeq = 0;
    StatePkt pkt{};
    int64_t lastMs = 0;
    uint32_t received = 0;
    uint32_t lost = 0;    // seq gaps
};

struct Client   // host side: an admitted player (where to relay to)
{
    sockaddr_in addr{};
    uint32_t playerId = 0;   // the only id accepted from this address
    int64_t lastMs = 0;
};

int64_t NowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string EnvOr(const char* name, const std::string& fallback)
{
    const char* v = std::getenv(name);
    return (v && v[0]) ? std::string(v) : fallback;
}

// --- settings (resolved once) -------------------------------------------------
std::once_flag s_cfgOnce;
Mode s_mode = Mode::Off;
std::string s_hostName;
int s_port = 27020;
std::string s_name;
uint32_t s_color = 0;   // chosen 0xRRGGBB | kColorSet, 0: automatic
uint32_t s_key = 0;     // session password hash, 0: none
bool s_markSelf = false;   // SCR_NET_MARK_SELF=1: also mark the local player (alignment test)

void ResolveSettings()
{
    std::call_once(s_cfgOnce, [] {
        std::string m = EnvOr("SCR_NET_MODE", g_config.netExperimental ? g_config.netMode : "off");
        for (auto& ch : m) ch = (char)std::tolower((unsigned char)ch);
        s_mode = m == "host" ? Mode::Host : (m == "join" || m == "client") ? Mode::Join : Mode::Off;
        if (s_mode == Mode::Off && !m.empty() && m != "off")
            LOG_WARN("[NET] unknown netplay mode '{}' (use host, join or off); netplay off", m);
        s_hostName = EnvOr("SCR_NET_ADDR", g_config.netAddress);
        s_port = std::atoi(EnvOr("SCR_NET_PORT", std::to_string(g_config.netPort)).c_str());
        if (s_port <= 0 || s_port > 65535) s_port = 27020;
        s_name = EnvOr("SCR_NET_NAME", g_config.netName);
        s_markSelf = EnvOr("SCR_NET_MARK_SELF", "0") != "0";
        if (s_name.empty()) s_name = "Player";
        {
            std::string c = EnvOr("SCR_NET_COLOR", g_config.netColor < 0 ? std::string() : std::format("{:06X}", g_config.netColor));
            if (!c.empty() && c[0] == '#') c.erase(0, 1);
            char* end = nullptr;
            const unsigned long v = std::strtoul(c.c_str(), &end, 16);
            if (!c.empty() && c != "auto" && end && !*end) s_color = 0x01000000u | (uint32_t)(v & 0xFFFFFF);
        }
        {
            // Not encryption: keeps people who don't know the password out of the session.
            // Trimmed like config.ini values, so the variable and the file agree.
            std::string pw = EnvOr("SCR_NET_PASSWORD", g_config.netPassword);
            const auto sp = [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; };
            while (!pw.empty() && sp(pw.back())) pw.pop_back();
            pw.erase(0, std::find_if_not(pw.begin(), pw.end(), sp) - pw.begin());
            s_key = 0;
            if (!pw.empty())
            {
                uint32_t h = 2166136261u;
                for (unsigned char ch : pw) h = (h ^ ch) * 16777619u;
                s_key = h ? h : 1;
            }
        }
        // "host:port" in the address wins over the port setting when joining.
        if (auto c = s_hostName.rfind(':'); c != std::string::npos)
        {
            const int p = std::atoi(s_hostName.c_str() + c + 1);
            if (p > 0 && p <= 65535) s_port = p;
            s_hostName.resize(c);
        }
        if (s_mode == Mode::Join && s_hostName.empty())
        {
            LOG_WARN("[NET] join mode needs an address (config.ini [Netplay] address or SCR_NET_ADDR); netplay off");
            s_mode = Mode::Off;
        }
        if (s_mode != Mode::Off) LOG_WARN("[NET] EXPERIMENTAL online play is on ({})", m);
    });
}

// --- local player (guest thread writes, net thread reads) ---------------------
std::atomic<uint32_t> s_shell{ 0 };
std::atomic<uint64_t> s_shellFrame{ 0 };
std::atomic<int> s_shellSrc{ -1 };
std::atomic<uint64_t> s_srcHits[(int)NetShellSource::Count]{};
const char* const kSrcNames[] = { "GetPosPtr", "GetPos", "GetWorldMtx", "BoostTick", "BoostEnter" };

// Why the local player is (not) valid — guest thread writes, panel reads under s_mu.
std::string s_diag = "no player hook yet";
bool s_wasValid = false;
uint32_t s_playerId = 0;

std::mutex s_mu;            // guards everything below
StatePkt s_local{};
bool s_haveLocal = false;
PosePkt s_localPose[(kNetMaxBones + kBonesPerPacket - 1) / kBonesPerPacket]{};
int s_localPoseParts = 0;
bool s_haveLocalPose = false;
ModelsPkt s_localModels{};
bool s_haveLocalModels = false;
std::map<uint32_t, Remote> s_remotes;
std::string s_status = "starting";
// Join: the host's address, and when a packet from it last arrived (0: never), so the panel
// says "connecting" until the host really answers.
std::string s_hostLabel;
int64_t s_hostHeardMs = 0;
// A packet from a different protocol version (another build): its version and when.
uint16_t s_otherVersion = 0;
int64_t s_otherVersionMs = 0;
// Join: the host refused us (kReject*) and when; host: the last refusal it sent.
uint8_t s_rejected = 0;
int64_t s_rejectedMs = 0;
uint32_t s_clientCount = 0; // host: connected clients

const char* RejectText(uint8_t reason)
{
    return reason == kRejectPassword ? "wrong password" : reason == kRejectFull ? "the session is full" : "refused";
}

bool GuestPtrOk(uint32_t ea)
{
    const uint32_t hi = ea >> 28;
    const uint32_t phys = ea & 0x3FFFFFFFu;
    if (hi == 0x8) return phys + 0x40u <= MEM1_SIZE;
    if (hi == 0x9) return phys >= 0x10000000u && phys + 0x40u <= 0x10000000u + MEM2_SIZE;
    return false;
}

// --- camera (view from Sonic's model, projection from the GPU) ----------------
// nw4r ScnMdlSimple fields (runtime/debug/pose_capture.h, docs/FRAME_RATE.md A3h–A3n):
// +0xEC World palette, +0xF4 ViewPos palette (2 slots), +0x101 active slot, +0x102 count.
// View = ViewPos[0] · inverse(World[0]) — the A3n "V̂" derivation.
std::atomic<float> s_localPos[3]{};          // guest thread: for picking Sonic's model
std::atomic<bool> s_localValid{ false };
uint32_t s_bestScn = 0;                       // guest thread only
float s_bestD2 = 0;
uint32_t s_viewScn = 0;                       // guest thread only (for the debug line)


// guarded by s_mu
PoseMtx3x4 s_view{};
bool s_viewOk = false;
uint32_t s_viewScnShown = 0;
uint16_t s_viewNodes = 0;

std::mutex s_projMu;
float s_proj[6]{};
bool s_projOk = false;
uint64_t s_projWrites = 0;

bool RigidRot(const PoseMtx3x4& m)
{
    const float* a = m.m;
    auto dot = [&](int r, int s) { return a[r * 4] * a[s * 4] + a[r * 4 + 1] * a[s * 4 + 1] + a[r * 4 + 2] * a[s * 4 + 2]; };
    for (int r = 0; r < 3; r++)
        if (std::fabs(dot(r, r) - 1.0f) > 0.05f) return false;
    return std::fabs(dot(0, 1)) < 0.05f && std::fabs(dot(0, 2)) < 0.05f && std::fabs(dot(1, 2)) < 0.05f;
}

bool ReadMtx(uint32_t ea, PoseMtx3x4& out)
{
    if (!GuestPtrOk(ea)) return false;
    for (int i = 0; i < 12; i++)
    {
        out.m[i] = std::bit_cast<float>(Read32(ea + 4 * i));
        if (!std::isfinite(out.m[i])) return false;
    }
    return true;
}

uint32_t ColorForId(uint32_t id)
{
    // Bright hue per player id (HSV with s=0.65, v=1).
    const float h = (float)((id * 2654435761u) >> 8) / (float)(1u << 24) * 6.0f;
    const int i = (int)h % 6;
    const float f = h - std::floor(h), q = 1.0f - 0.65f * f, t = 1.0f - 0.65f * (1.0f - f), p = 0.35f;
    float r = 1, g = 1, b = 1;
    switch (i)
    {
    case 0: r = 1; g = t; b = p; break;
    case 1: r = q; g = 1; b = p; break;
    case 2: r = p; g = 1; b = t; break;
    case 3: r = p; g = q; b = 1; break;
    case 4: r = t; g = p; b = 1; break;
    default: r = 1; g = p; b = q; break;
    }
    return 0xFF000000u | ((uint32_t)(b * 255) << 16) | ((uint32_t)(g * 255) << 8) | (uint32_t)(r * 255);
}

float ReadF32(uint32_t a) { return std::bit_cast<float>(Read32(a)); }

void CopyStr(char (&dst)[16], const std::string& s)
{
    std::memset(dst, 0, sizeof(dst));
    std::memcpy(dst, s.data(), std::min(s.size(), sizeof(dst) - 1));
}

std::string FixedStr(const char (&src)[16])
{
    return std::string(src, strnlen(src, sizeof(src)));
}

// Text from other players ends up in the log and on screen: one line, no control characters.
void CleanText(char (&s)[16])
{
    s[15] = 0;
    for (char& c : s)
        if (c && ((unsigned char)c < 0x20 || c == 0x7F)) c = '?';
}

// An address for the log, which players post publicly: only the first half of it.
std::string LogAddr(const sockaddr_in& a)
{
    const uint32_t ip = ntohl(a.sin_addr.s_addr);
    return std::format("{}.{}.x.x", ip >> 24, ip >> 16 & 0xFF);
}

// Received pose checks: finite, a position inside any level, a rotation of unit-sized rows.
bool PoseSane(const StatePkt& p)
{
    for (float v : p.pos)
        if (!std::isfinite(v) || std::fabs(v) > 1e7f) return false;
    for (float v : p.rot)
        if (!std::isfinite(v) || std::fabs(v) > 2.0f) return false;
    return true;
}

// Half floats with exponent 31 are inf / NaN (ToHalf clamps finite values below that).
// (void*: the arrays are members of packed structs.)
bool HalvesFinite(const void* halves, size_t n)
{
    const uint8_t* b = static_cast<const uint8_t*>(halves);
    for (size_t i = 0; i < n; i++)
    {
        uint16_t h;
        std::memcpy(&h, b + 2 * i, 2);
        if ((h & 0x7C00u) == 0x7C00u) return false;
    }
    return true;
}

// --- network thread -----------------------------------------------------------
std::atomic<bool> s_started{ false };

bool SameAddr(const sockaddr_in& a, const sockaddr_in& b)
{
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

void SetStatus(std::string s)
{
    std::lock_guard lk(s_mu);
    s_status = std::move(s);
}

void NetThread()
{
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
    {
        SetStatus("winsock init failed");
        return;
    }
#endif
    SockT sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == kBadSock)
    {
        SetStatus("socket() failed");
        return;
    }
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(sock, FIONBIO, &nb);
#else
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
#endif

    sockaddr_in hostAddr{};
    if (s_mode == Mode::Host)
    {
        sockaddr_in bindAddr{};
        bindAddr.sin_family = AF_INET;
        bindAddr.sin_addr.s_addr = htonl(INADDR_ANY);
        bindAddr.sin_port = htons((uint16_t)s_port);
        if (bind(sock, (sockaddr*)&bindAddr, sizeof(bindAddr)) != 0)
        {
            SetStatus(std::format("can't host on UDP port {} (in use?)", s_port));
            LOG_WARN("[NET] bind to UDP port {} failed", s_port);
            CloseSock(sock);
            return;
        }
        SetStatus(std::format("hosting on UDP port {}", s_port));
        LOG_INFO("[NET] hosting on UDP port {} as '{}' (id {:08x})", s_port, s_name, s_playerId);
    }
    else
    {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        if (getaddrinfo(s_hostName.c_str(), nullptr, &hints, &res) != 0 || !res)
        {
            SetStatus(std::format("can't resolve '{}'", s_hostName));
            LOG_WARN("[NET] can't resolve the host address");
            CloseSock(sock);
            return;
        }
        hostAddr = *(sockaddr_in*)res->ai_addr;
        hostAddr.sin_port = htons((uint16_t)s_port);
        freeaddrinfo(res);
        char ip[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &hostAddr.sin_addr, ip, sizeof(ip));
        {
            std::lock_guard lk(s_mu);
            s_hostLabel = std::format("{}:{}", ip, s_port);
            s_status = "connecting to " + s_hostLabel;
        }
        LOG_INFO("[NET] joining {}:{} as '{}' (id {:08x})", LogAddr(hostAddr), s_port, s_name, s_playerId);
    }

    std::vector<Client> clients;
    std::vector<Client> rejects;   // refused addresses (rate-limits the reject replies)
    uint32_t seq = 0;
    const double sendEveryMs = 1000.0 / kSendHz;
    double nextSend = (double)NowMs();
    uint32_t sentFrame = 0;   // the game frame last sent, and when
    int64_t sentMs = 0;

    auto sendTo = [&](const StatePkt& p, const sockaddr_in& to) {
        sendto(sock, (const char*)&p, (int)sizeof(p), 0, (const sockaddr*)&to, sizeof(to));
    };

    for (;;)
    {
        // Wait for a packet or the next send slot.
        const int64_t waitMs = std::max<int64_t>(0, (int64_t)std::ceil(nextSend - (double)NowMs()));
#ifdef _WIN32
        WSAPOLLFD pfd{ sock, POLLRDNORM, 0 };
        WSAPoll(&pfd, 1, (int)waitMs);
#else
        pollfd pfd{ sock, POLLIN, 0 };
        poll(&pfd, 1, (int)waitMs);
#endif
        const int64_t now = NowMs();

        // Receive everything waiting.
        for (;;)
        {
            alignas(8) uint8_t raw[2048];
            sockaddr_in from{};
            SockLen fromLen = sizeof(from);
            const int n = (int)recvfrom(sock, (char*)raw, (int)sizeof(raw), 0, (sockaddr*)&from, &fromLen);
            if (n < 0) break;
            if (n < 8 || std::memcmp(raw, "SCRN", 4) != 0) continue;
            uint16_t version;
            std::memcpy(&version, raw + 4, 2);
            if (version != kProtoVersion)
            {
                // Another build: dropped, but say so (otherwise the player just never appears).
                std::lock_guard lk(s_mu);
                if (version != s_otherVersion || now - s_otherVersionMs > 60000)
                {
                    LOG_WARN("[NET] {} uses a different version of the game (netplay protocol {}, this build {}); "
                             "ignored. Everyone needs the same build.", LogAddr(from), version, kProtoVersion);
                }
                s_otherVersion = version;
                s_otherVersionMs = now;
                continue;
            }
            const uint8_t type = raw[6];
            uint32_t pktId = 0;   // every packet type but the 8-byte reject has the sender's id at +8
            if (n >= 12) std::memcpy(&pktId, raw + 8, 4);
            if (s_mode == Mode::Join)
            {
                // Everything comes through the host: drop packets from anyone else.
                if (!SameAddr(from, hostAddr)) continue;
                std::lock_guard lk(s_mu);
                s_hostHeardMs = now;
                if (type == kPktReject)
                {
                    if (n == (int)sizeof(RejectPkt))
                    {
                        if (s_rejected != raw[7])
                            LOG_WARN("[NET] the host refused to let us join: {}", RejectText(raw[7]));
                        s_rejected = raw[7];
                        s_rejectedMs = now;
                    }
                    continue;
                }
                s_rejected = 0;
            }
            else
            {
                // Host: only admitted players are processed and relayed, each locked to the
                // player id it joined with. A new address must join with a state packet
                // carrying the session password.
                Client* cl = nullptr;
                for (auto& c : clients)
                    if (SameAddr(c.addr, from)) cl = &c;
                if (!cl)
                {
                    if (type != kPktState || n != (int)sizeof(StatePkt)) continue;
                    StatePkt j{};
                    std::memcpy(&j, raw, sizeof(j));
                    CleanText(j.name);
                    const bool idTaken = j.playerId == s_playerId ||
                                         std::any_of(clients.begin(), clients.end(),
                                                     [&](const Client& c) { return c.playerId == j.playerId; });
                    if (idTaken) continue;   // impersonating someone in the session
                    const uint8_t reason = j.key != s_key ? kRejectPassword
                                           : clients.size() >= kMaxClients ? kRejectFull : 0;
                    if (reason)
                    {
                        bool told = false;
                        for (auto& rj : rejects)
                            if (SameAddr(rj.addr, from))
                            {
                                told = now - rj.lastMs < 1000;   // at most once a second each
                                if (!told) rj.lastMs = now;
                            }
                        if (!told)
                        {
                            if (std::none_of(rejects.begin(), rejects.end(),
                                             [&](const Client& c) { return SameAddr(c.addr, from); }))
                            {
                                if (rejects.size() >= 64) rejects.erase(rejects.begin());
                                rejects.push_back({ from, 0, now });
                                LOG_INFO("[NET] refused {}:{} ('{}'): {}", LogAddr(from), ntohs(from.sin_port), FixedStr(j.name),
                                         RejectText(reason));
                            }
                            RejectPkt rp{};
                            std::memcpy(rp.magic, "SCRN", 4);
                            rp.version = kProtoVersion;
                            rp.type = kPktReject;
                            rp.reason = reason;
                            sendto(sock, (const char*)&rp, (int)sizeof(rp), 0, (const sockaddr*)&from, sizeof(from));
                        }
                        continue;
                    }
                    clients.push_back({ from, j.playerId, now });
                    std::erase_if(rejects, [&](const Client& c) { return SameAddr(c.addr, from); });
                    LOG_INFO("[NET] client {}:{} joined ('{}', id {:08x})", LogAddr(from), ntohs(from.sin_port), FixedStr(j.name),
                             j.playerId);
                    cl = &clients.back();
                }
                if (pktId != cl->playerId) continue;
                cl->lastMs = now;
            }
            if (type == kPktState)
            {
                StatePkt p{};
                if (n != (int)sizeof(p)) continue;
                std::memcpy(&p, raw, sizeof(p));
                if (p.playerId == s_playerId) continue;
                CleanText(p.name);
                CleanText(p.stage);
                // Senders only mark finite poses valid; anything else is a hostile or broken
                // peer, and one NaN would stick in the puppet's smoothing.
                if ((p.flags & kFlagPlayerValid) && !PoseSane(p)) p.flags &= (uint8_t)~kFlagPlayerValid;
                std::lock_guard lk(s_mu);
                // A host can relay at most kMaxClients players: more ids are a hostile one.
                if (s_remotes.size() >= kMaxClients && !s_remotes.count(p.playerId)) continue;
                Remote& r = s_remotes[p.playerId];
                if (r.received && p.seq > r.pkt.seq + 1) r.lost += p.seq - r.pkt.seq - 1;
                if (!r.received || p.seq > r.pkt.seq || p.seq + 1000 < r.pkt.seq)   // drop reordered
                    r.pkt = p;
                r.lastMs = now;
                r.received++;
            }
            else if (type == kPktPose)
            {
                PosePkt p{};
                if (n < kPoseHeader) continue;
                std::memcpy(&p, raw, std::min<size_t>((size_t)n, sizeof(p)));
                if (p.count > kBonesPerPacket || n != kPoseHeader + p.count * 24 || p.playerId == s_playerId ||
                    p.total > kNetMaxBones || p.first + p.count > p.total ||
                    !HalvesFinite(p.half, (size_t)p.count * 12))
                    continue;
                std::lock_guard lk(s_mu);
                auto it = s_remotes.find(p.playerId);
                if (it == s_remotes.end()) continue;   // state packet first
                Remote& r = it->second;
                // Parts of one send share its seq; drop anything older (reordered).
                if (r.poseSeq && p.seq != r.poseSeq && !(p.seq > r.poseSeq || p.seq + 1000 < r.poseSeq)) continue;
                r.poseSeq = p.seq;
                NetBonePose& b = r.bones;
                b.seq = p.seq;
                b.modelKey = p.modelKey;
                b.count = p.total;
                for (int j = 0; j < p.count; j++)
                    for (int k = 0; k < 12; k++) b.local[p.first + j][k] = FromHalf(p.half[j * 12 + k]);
            }
            else if (type == kPktModels)
            {
                ModelsPkt p{};
                if (n < kModelsHeader) continue;
                std::memcpy(&p, raw, std::min<size_t>((size_t)n, sizeof(p)));
                if (p.count > kNetMaxDrawn || n != kModelsHeader + p.count * kModelsEntry || p.playerId == s_playerId) continue;
                bool finite = true;
                for (int i = 0; i < p.count; i++) finite &= HalvesFinite(p.e[i].rel, 12);
                if (!finite) continue;
                std::lock_guard lk(s_mu);
                auto it = s_remotes.find(p.playerId);
                if (it == s_remotes.end()) continue;
                NetBonePose& b = it->second.bones;
                b.drawnCount = p.count;
                for (int i = 0; i < p.count; i++)
                {
                    b.drawnKeys[i] = p.e[i].key;
                    for (int k = 0; k < 12; k++) b.drawnRel[i][k] = FromHalf(p.e[i].rel[k]);
                    std::memcpy(b.drawnVis[i], p.e[i].vis, sizeof(b.drawnVis[i]));
                }
            }
            else
                continue;
            if (s_mode == Mode::Host)   // relay an admitted player's packet to the others
                for (auto& c : clients)
                    if (!SameAddr(c.addr, from))
                        sendto(sock, (const char*)raw, n, 0, (const sockaddr*)&c.addr, sizeof(c.addr));
        }

        // Expire silent players / clients.
        {
            std::lock_guard lk(s_mu);
            for (auto it = s_remotes.begin(); it != s_remotes.end();)
            {
                if (now - it->second.lastMs > kTimeoutMs)
                {
                    LOG_INFO("[NET] player '{}' timed out", FixedStr(it->second.pkt.name));
                    it = s_remotes.erase(it);
                }
                else ++it;
            }
            std::erase_if(clients, [&](const Client& c) { return now - c.lastMs > kTimeoutMs; });
            std::erase_if(rejects, [&](const Client& c) { return now - c.lastMs > 60000; });
            s_clientCount = (uint32_t)clients.size();
        }

        // Send our own state.
        if ((double)now >= nextSend)
        {
            {
                // The same frame twice would show as a stutter: look again shortly instead.
                std::lock_guard lk(s_mu);
                if (s_haveLocal && s_local.simFrame == sentFrame && now - sentMs < kKeepAliveMs)
                {
                    nextSend = (double)now + 2;
                    continue;
                }
            }
            nextSend = std::max(nextSend + sendEveryMs, (double)now);
            StatePkt p{};
            static PosePkt pose[(kNetMaxBones + kBonesPerPacket - 1) / kBonesPerPacket];
            int poseParts = 0;
            ModelsPkt models{};
            bool have, havePose, haveModels;
            {
                std::lock_guard lk(s_mu);
                have = s_haveLocal;
                p = s_local;
                havePose = s_haveLocalPose;
                poseParts = s_localPoseParts;
                for (int i = 0; i < poseParts; i++) pose[i] = s_localPose[i];
                haveModels = s_haveLocalModels;
                models = s_localModels;
            }
            if (have)
            {
                sentFrame = p.simFrame;
                sentMs = now;
                p.seq = ++seq;
                for (int i = 0; i < poseParts; i++) pose[i].seq = seq;
                models.seq = seq;
                const int modelsLen = kModelsHeader + models.count * kModelsEntry;
                auto send = [&](const sockaddr_in& to) {
                    sendTo(p, to);
                    if (havePose)
                        for (int i = 0; i < poseParts; i++)
                            sendto(sock, (const char*)&pose[i], kPoseHeader + pose[i].count * 24, 0,
                                   (const sockaddr*)&to, sizeof(to));
                    if (haveModels)
                        sendto(sock, (const char*)&models, modelsLen, 0, (const sockaddr*)&to, sizeof(to));
                };
                if (s_mode == Mode::Host)
                    for (auto& c : clients) send(c.addr);
                else
                    send(hostAddr);
            }
        }
    }
}

void StartOnce()
{
    bool expected = false;
    if (!s_started.compare_exchange_strong(expected, true)) return;
    std::random_device rd;
    do s_playerId = rd(); while (s_playerId == 0);
    std::thread(NetThread).detach();
}

} // namespace

// A player's colour (markers and puppet tint), ImGui ABGR.
namespace {
// A player's colour: chosen (RRGGBB | kColorSet) or automatic from the id. ImGui ABGR.
uint32_t ColorOf(uint32_t id, uint32_t chosen)
{
    if (!(chosen & kColorSet)) return ColorForId(id);
    const uint32_t rgb = chosen & 0xFFFFFF;
    return 0xFF000000u | ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
}
uint32_t PktColor(const StatePkt& p) { return ColorOf(p.playerId, p.color); }
} // namespace

std::string Netplay_LanAddress()
{
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return {};
#endif
    std::string out;
    const SockT s = socket(AF_INET, SOCK_DGRAM, 0);
#ifdef _WIN32
    const bool ok = s != INVALID_SOCKET;
#else
    const bool ok = s >= 0;
#endif
    if (ok)
    {
        // connect() on a UDP socket only picks the route and the local address; no packet is
        // sent. 192.0.2.1 is a documentation address (TEST-NET-1): the default route.
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(9);
        inet_pton(AF_INET, "192.0.2.1", &to.sin_addr);
        sockaddr_in me{};
        SockLen len = sizeof(me);
        if (connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0 &&
            getsockname(s, reinterpret_cast<sockaddr*>(&me), &len) == 0 && me.sin_addr.s_addr != 0)
        {
            char buf[INET_ADDRSTRLEN] = {};
            if (inet_ntop(AF_INET, &me.sin_addr, buf, sizeof(buf))) out = buf;
        }
        CloseSock(s);
    }
#ifdef _WIN32
    WSACleanup();
#endif
    return out;
}

uint32_t Netplay_LocalColor()
{
    ResolveSettings();
    return ColorOf(s_playerId, s_color);
}

uint32_t Netplay_LocalChosenColor()
{
    ResolveSettings();
    return (s_color & kColorSet) ? ColorOf(s_playerId, s_color) : 0;
}

// fn_80033C08(shell) → body+0x58: the game's main player-position accessor, called every
// frame in a stage. Only notes the shell; the original runs unchanged.
PPC_OVERRIDE(PlayerGetPosPtr)
{
    Netplay_NotePlayerShell(ctx.r[3], NetShellSource::GetPosPtr);
    PPC_ORIGINAL(PlayerGetPosPtr);
}

void Netplay_NotePlayerShell(uint32_t shellEa, NetShellSource src)
{
    if (!GuestPtrOk(shellEa)) return;
    s_srcHits[(int)src].fetch_add(1, std::memory_order_relaxed);
    s_shellSrc.store((int)src, std::memory_order_relaxed);
    s_shell.store(shellEa, std::memory_order_relaxed);
    s_shellFrame.store(Perf_GuestFrameIndex(), std::memory_order_relaxed);
}

bool Netplay_Enabled()
{
    ResolveSettings();
    return s_mode != Mode::Off;
}

void Netplay_OnSimFrameEnd()
{
    if (!Netplay_Enabled()) return;
    StartOnce();

    const uint64_t frame = Perf_GuestFrameIndex();
    StatePkt p{};
    std::memcpy(p.magic, "SCRN", 4);
    p.version = kProtoVersion;
    p.type = kPktState;
    p.playerId = s_playerId;
    p.color = s_color;
    p.key = s_key;
    p.simFrame = (uint32_t)frame;
    CopyStr(p.name, s_name);
    const char* stage = MusicMod_CurrentStage();
    CopyStr(p.stage, stage ? stage : "");

    const uint32_t shell = s_shell.load(std::memory_order_relaxed);
    const uint64_t seen = s_shellFrame.load(std::memory_order_relaxed);
    std::string diag;
    uint32_t inner = 0, body = 0;
    if (!shell)
        diag = "no player hook yet";
    else if (frame - seen > kShellStaleFrames)
        diag = std::format("player hook last seen {} frames ago", frame - seen);
    else if (!GuestPtrOk(inner = Read32(shell + 0x28)))
        diag = std::format("shell {:08x}: +0x28 = {:08x} (bad)", shell, inner);
    else if (!GuestPtrOk(body = Read32(inner + 0x84)))
        diag = std::format("shell {:08x} → {:08x}: +0x84 = {:08x} (bad)", shell, inner, body);
    if (diag.empty())
    {
        {
            bool finite = true;
            for (int i = 0; i < 3; i++)
            {
                p.pos[i] = ReadF32(body + 0x58 + 4 * i);
                finite &= std::isfinite(p.pos[i]);
            }
            // 3×4 row-major: skip each row's translation column.
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++)
                {
                    p.rot[r * 3 + c] = ReadF32(body + 0x74 + 4 * (r * 4 + c));
                    finite &= std::isfinite(p.rot[r * 3 + c]);
                }
            if (finite) p.flags |= kFlagPlayerValid;
            else
            {
                diag = std::format("body {:08x}: position not finite", body);
                std::memset(p.pos, 0, sizeof(p.pos));
                std::memset(p.rot, 0, sizeof(p.rot));
            }
        }
    }

    const bool valid = (p.flags & kFlagPlayerValid) != 0;
    const int src = s_shellSrc.load(std::memory_order_relaxed);

    // Camera: derive the view matrix from this frame's best Sonic-model candidate.
    PoseMtx3x4 view{};
    bool viewOk = false;
    uint16_t viewNodes = 0;
    uint32_t sonicScn = 0;   // this frame's Sonic model (0: not found this frame)
    if (s_bestScn)
    {
        const uint32_t scn = s_bestScn;
        viewNodes = Read16(scn + 0x102);
        const uint8_t slot = Read8(scn + 0x101) <= 1 ? Read8(scn + 0x101) : 0;
        const uint32_t slotBytes = ((uint32_t)viewNodes * 0x30u + 31u) & ~31u;
        PoseMtx3x4 w0{}, v0{};
        if (ReadMtx(Read32(scn + 0xEC), w0) && ReadMtx(Read32(scn + 0xF4) + slot * slotBytes, v0) &&
            Pose_DeriveVHat(v0, w0, view) && RigidRot(view))
        {
            viewOk = true;
            s_viewScn = scn;
            sonicScn = scn;
        }
    }
    s_bestScn = 0;
    // Prefer the camera from this frame's actual player-model draw (exact, and still there
    // when the body is hidden, e.g. as a spin ball mid-jump).
    {
        PoseMtx3x4 hv{};
        if (NetPuppet_TakeView(hv))
        {
            view = hv;
            viewOk = true;
        }
    }
    for (int i = 0; i < 3; i++) s_localPos[i].store(p.pos[i], std::memory_order_relaxed);
    s_localValid.store(valid, std::memory_order_relaxed);
    if (valid)
        // +0x0C (= +0xA4 + +0xB0) shown next to +0x58 to confirm which one is the position.
        diag = std::format("shell {:08x} body {:08x} via {} · +0C ({:.0f}, {:.0f}, {:.0f})", shell, body,
                           src >= 0 ? kSrcNames[src] : "?", ReadF32(body + 0x0C), ReadF32(body + 0x10),
                           ReadF32(body + 0x14));
    if (valid != s_wasValid)
    {
        if (valid) LOG_INFO("[NET] local player found: {}", diag);
        else LOG_INFO("[NET] local player lost: {}", diag);
        s_wasValid = valid;
    }
    // While not found, log the reason every ~10 s so a test run's log shows where it stops.
    static int64_t lastWhyMs = 0;
    if (!valid && NowMs() - lastWhyMs > 10000)
    {
        lastWhyMs = NowMs();
        std::string hooks;
        for (int i = 0; i < (int)NetShellSource::Count; i++)
            hooks += std::format(" {}={}", kSrcNames[i], s_srcHits[i].load(std::memory_order_relaxed));
        LOG_INFO("[NET] no local player (stage '{}'): {} · hooks{}", stage ? stage : "", diag, hooks);
    }

    std::unique_lock lk(s_mu);
    s_local = p;
    s_haveLocal = true;
    s_diag = std::move(diag);
    s_viewOk = viewOk;
    if (viewOk)
    {
        s_view = view;
        s_viewScnShown = s_viewScn;
        s_viewNodes = viewNodes;
    }

    // Puppets: other players in this stage (drawn as a second Sonic in DrawResMdlDirectly).
    static NetPuppetTarget targets[8];   // static: the guest thread may run on a small fiber stack
    int nTargets = 0;
    if (valid)
        for (auto& [id, r] : s_remotes)
        {
            if (nTargets == 8) break;
            if (!(r.pkt.flags & kFlagPlayerValid) || std::strncmp(r.pkt.stage, p.stage, sizeof(p.stage)) != 0)
                continue;
            NetPuppetTarget& t = targets[nTargets++];
            t.id = id;
            t.color = PktColor(r.pkt);
            std::memcpy(t.pose.pos, r.pkt.pos, sizeof(t.pose.pos));
            std::memcpy(t.pose.rot, r.pkt.rot, sizeof(t.pose.rot));
            t.bones = r.bones;
        }
    lk.unlock();
    // Only a model found this frame: s_viewScn can be an older one (the camera may come from
    // the draw hook instead), freed by a respawn.
    NetPuppet_OnFrame(sonicScn, valid ? body : 0, targets, nTargets);

    // Our bones and drawn models for the next send.
    static NetBonePose bones;
    const bool haveBones = valid && NetPuppet_LocalBones(bones);
    lk.lock();
    s_haveLocalPose = haveBones && bones.count > 0;
    s_localPoseParts = 0;
    if (haveBones)
    {
        for (int first = 0; first < bones.count; first += kBonesPerPacket)
        {
            PosePkt& q = s_localPose[s_localPoseParts++];
            std::memcpy(q.magic, "SCRN", 4);
            q.version = kProtoVersion;
            q.type = kPktPose;
            q.count = (uint8_t)std::min(kBonesPerPacket, bones.count - first);
            q.playerId = s_playerId;
            q.modelKey = bones.modelKey;
            q.first = (uint8_t)first;
            q.total = (uint8_t)bones.count;
            for (int j = 0; j < q.count; j++)
                for (int k = 0; k < 12; k++) q.half[j * 12 + k] = ToHalf(bones.local[first + j][k]);
        }

        ModelsPkt& mq = s_localModels;
        std::memcpy(mq.magic, "SCRN", 4);
        mq.version = kProtoVersion;
        mq.type = kPktModels;
        mq.playerId = s_playerId;
        mq.count = (uint8_t)std::min<int>(bones.drawnCount, kNetMaxDrawn);
        for (int i = 0; i < mq.count; i++)
        {
            mq.e[i].key = bones.drawnKeys[i];
            for (int k = 0; k < 12; k++) mq.e[i].rel[k] = ToHalf(bones.drawnRel[i][k]);
            std::memcpy(mq.e[i].vis, bones.drawnVis[i], sizeof(mq.e[i].vis));
        }
    }
    s_haveLocalModels = haveBones && bones.drawnCount > 0;
}

void Netplay_OnCalcWorld(uint32_t scn)
{
    if (!Netplay_Enabled() || !s_localValid.load(std::memory_order_relaxed)) return;
    NetPuppet_OnCalcWorld(scn);
    if ((scn & 3) || !GuestPtrOk(scn + 0x100)) return;
    const uint16_t n = Read16(scn + 0x102);
    if (n < 32 || n > 256) return;   // skinned, character-sized (Sonic: 193 in TR1)
    // A skinned enemy (Egg Pawn) at the player's feet would otherwise qualify too.
    if (!NetPuppet_IsCharacterModel(scn)) return;
    const uint32_t world = Read32(scn + 0xEC);
    if (!GuestPtrOk(world) || !GuestPtrOk(Read32(scn + 0xF4))) return;
    float d2 = 0;
    for (int i = 0; i < 3; i++)
    {
        const float t = std::bit_cast<float>(Read32(world + 4 * (i * 4 + 3)));   // World[0] translation
        if (!std::isfinite(t)) return;
        const float d = t - s_localPos[i].load(std::memory_order_relaxed);
        d2 += d * d;
    }
    if (!s_bestScn || d2 < s_bestD2)
    {
        s_bestScn = scn;
        s_bestD2 = d2;
    }
}

void Netplay_OnXfWrite(uint32_t addr, uint32_t count)
{
    // XF_PROJECTION: regs 0x1020..0x1026 (6 floats + type). Keep the last perspective one.
    if (addr > 0x1026 || addr + count <= 0x1020 || !Netplay_Enabled()) return;
    if (std::bit_cast<uint32_t>(XFFloat(0x1026)) != 0) return;   // type 1 = orthographic (2D / HUD)
    std::lock_guard lk(s_projMu);
    for (int i = 0; i < 6; i++) s_proj[i] = XFFloat(0x1020u + i);
    s_projOk = std::isfinite(s_proj[0]) && s_proj[0] != 0.0f && std::isfinite(s_proj[2]) && s_proj[2] != 0.0f;
    s_projWrites++;
}

std::vector<NetScreenMarker> Netplay_ScreenMarkers(float rx, float ry, float rw, float rh)
{
    std::vector<NetScreenMarker> out;
    if (!Netplay_Enabled() || rw < 1 || rh < 1) return out;
    float proj[6];
    {
        std::lock_guard lk(s_projMu);
        if (!s_projOk) return out;
        std::memcpy(proj, s_proj, sizeof(proj));
    }
    std::lock_guard lk(s_mu);
    if (!s_viewOk || !s_haveLocal || !(s_local.flags & kFlagPlayerValid)) return out;

    auto add = [&](const StatePkt& p, bool self) {
        const float* V = s_view.m;
        const float vx = V[0] * p.pos[0] + V[1] * p.pos[1] + V[2] * p.pos[2] + V[3];
        const float vy = V[4] * p.pos[0] + V[5] * p.pos[1] + V[6] * p.pos[2] + V[7];
        const float vz = V[8] * p.pos[0] + V[9] * p.pos[1] + V[10] * p.pos[2] + V[11];
        NetScreenMarker m;
        m.self = self;
        m.name = self ? "you" : FixedStr(p.name);
        m.color = self ? 0xFFFFFFFFu : PktColor(p);
        const float dx = p.pos[0] - s_local.pos[0], dy = p.pos[1] - s_local.pos[1], dz = p.pos[2] - s_local.pos[2];
        m.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        // GX perspective: clip = (P0·x + P1·z, P2·y + P3·z), w = -z; the camera looks down -Z.
        const float w = -vz;
        float nx, ny;
        if (w > 1e-3f)
        {
            nx = (proj[0] * vx + proj[1] * vz) / w;
            ny = (proj[2] * vy + proj[3] * vz) / w;
            m.onScreen = std::fabs(nx) <= 1.0f && std::fabs(ny) <= 1.0f;
        }
        else
        {
            // Behind the camera: point the edge marker the way they are (mirrored).
            nx = -(proj[0] * vx) * 1e3f;
            ny = -(proj[2] * vy) * 1e3f;
            m.onScreen = false;
        }
        if (!m.onScreen)
        {
            const float k = std::max(std::fabs(nx), std::fabs(ny));
            if (k > 1e-6f) { nx /= k; ny /= k; }
            else { nx = 0; ny = -1; }
            nx *= 0.95f;
            ny *= 0.92f;
        }
        m.x = rx + (nx * 0.5f + 0.5f) * rw;
        m.y = ry + (0.5f - ny * 0.5f) * rh;
        out.push_back(std::move(m));
    };

    if (s_markSelf) add(s_local, true);
    for (auto& [id, r] : s_remotes)
        if ((r.pkt.flags & kFlagPlayerValid) && std::strncmp(r.pkt.stage, s_local.stage, sizeof(r.pkt.stage)) == 0)
            add(r.pkt, false);
    return out;
}

std::vector<std::string> Netplay_OverlayLines()
{
    std::vector<std::string> out;
    if (!Netplay_Enabled()) return out;
    const int64_t now = NowMs();
    std::lock_guard lk(s_mu);
    if (s_mode == Mode::Host)
        out.push_back(std::format("Netplay: {} · {} player(s) joined", s_status, s_clientCount));
    else if (s_hostLabel.empty())
        out.push_back(std::format("Netplay: {}", s_status));   // a setup error
    else if (s_rejected && now - s_rejectedMs < kTimeoutMs)
        out.push_back(std::format("Netplay: the host {} refused to let you join: {}{}", s_hostLabel,
                                  RejectText(s_rejected), s_rejected == kRejectPassword ? " (Settings → Online)" : ""));
    else if (!s_hostHeardMs)
        out.push_back(std::format("Netplay: connecting to {} (no answer from the host yet)", s_hostLabel));
    else if (now - s_hostHeardMs > kTimeoutMs)
        out.push_back(std::format("Netplay: lost the host {} (no answer for {} s)", s_hostLabel,
                                  (now - s_hostHeardMs) / 1000));
    else
        out.push_back(std::string("Netplay: connected to the host"));
    out.push_back("Experimental: the game may crash");
    if (s_otherVersionMs && now - s_otherVersionMs < 10000)
        out.push_back(std::format("A player with a different version of the game is trying to connect "
                                  "(netplay {}, yours {}): everyone needs the same build.",
                                  s_otherVersion, kProtoVersion));

    auto describe = [](const StatePkt& p) {
        const std::string stage = FixedStr(p.stage);
        if (!(p.flags & kFlagPlayerValid))
            return std::format("{} · not in a stage", stage.empty() ? "menu" : stage);
        // Facing: the body matrix's Z column, projected on the ground plane.
        const float yaw = std::atan2(p.rot[2], p.rot[8]) * 57.29578f;
        return std::format("{} · ({:.0f}, {:.0f}, {:.0f}) facing {:.0f}°", stage, p.pos[0], p.pos[1], p.pos[2], yaw);
    };

    if (s_haveLocal)
        out.push_back(std::format("You ({}): {}", FixedStr(s_local.name), describe(s_local)));
    {
        std::string hooks;
        for (int i = 0; i < (int)NetShellSource::Count; i++)
            hooks += std::format("{}{} {}", i ? ", " : "", kSrcNames[i], s_srcHits[i].load(std::memory_order_relaxed));
        out.push_back(std::format("debug: {} · hooks: {}", s_diag, hooks));
        bool projOk;
        uint64_t projWrites;
        {
            std::lock_guard pl(s_projMu);
            projOk = s_projOk;
            projWrites = s_projWrites;
        }
        out.push_back(NetPuppet_DebugLine());
        out.push_back(std::format("camera: view {} (model {:08x}, {} bones) · projection {} ({} writes)",
                                  s_viewOk ? "ok" : "none", s_viewScnShown, s_viewNodes, projOk ? "ok" : "none",
                                  projWrites));
    }
    if (s_remotes.empty())
        out.push_back("No other players yet");
    for (auto& [id, r] : s_remotes)
    {
        std::string line = std::format("{}: {}", FixedStr(r.pkt.name), describe(r.pkt));
        if (s_haveLocal && (r.pkt.flags & s_local.flags & kFlagPlayerValid) &&
            std::strncmp(r.pkt.stage, s_local.stage, sizeof(r.pkt.stage)) == 0)
        {
            const float dx = r.pkt.pos[0] - s_local.pos[0], dy = r.pkt.pos[1] - s_local.pos[1],
                        dz = r.pkt.pos[2] - s_local.pos[2];
            line += std::format(" · {:.0f} away", std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        line += std::format(" · {} ms ago", now - r.lastMs);
        if (r.lost) line += std::format(" · {} lost", r.lost);
        out.push_back(std::move(line));
    }
    return out;
}
