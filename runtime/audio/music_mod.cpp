#include "music_mod.h"
#include "music_paths.h"
#include "music_manifest.h"
#include "music_tool.h"
#include "../config.h"
#include "../ios/disc.h"
#include "../log.h"
#include "../net/sha256.h"
#include "../platform/platform.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{

std::string s_dirOverride;
std::string s_dir;
bool s_debug = false;
bool s_active = false;       // patched CPK registered
bool s_useOriginal = true;
std::string s_patchedCpk;
std::string s_statusJson;
std::string s_patchedSha;    // from current.json / status (hex)
std::atomic<bool> s_loggedCpkOpen{ false };   // set from disc worker threads
char s_currentStage[32]{};   // A5q: last MusicMod_OnStageName (empty until first hint)

struct ProofEntry
{
    std::string path;
    uint64_t offset = 0;
    uint64_t size = 0;
    std::string sha256;
    uint8_t first16[16]{};
    bool haveFirst16 = false;
    bool matched = false;
};
std::vector<ProofEntry> s_proof;
// MusicMod_OnCpkHostRead runs on the disc reader's worker threads (two by default) and
// marks entries matched; Load/Shutdown replace the list.
std::mutex s_proofMu;
std::string s_proofTsv;

static fs::path FindMusicAssetTool() { return MusicTool_Find(); }

static fs::path DefaultCacheRoot() { return MusicPaths_CacheRoot(); }

static std::string JsonGetString(const std::string& json, const char* key)
{
    const std::string pat = std::string("\"") + key + "\"";
    auto pos = json.find(pat);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos);
    if (pos == std::string::npos) return {};
    pos = json.find('"', pos);
    if (pos == std::string::npos) return {};
    auto end = json.find('"', pos + 1);
    if (end == std::string::npos) return {};
    return json.substr(pos + 1, end - pos - 1);
}

static bool JsonGetBool(const std::string& json, const char* key, bool def)
{
    const std::string pat = std::string("\"") + key + "\"";
    auto pos = json.find(pat);
    if (pos == std::string::npos) return def;
    pos = json.find(':', pos);
    if (pos == std::string::npos) return def;
    while (pos < json.size() && (json[pos] == ':' || json[pos] == ' ')) pos++;
    if (json.compare(pos, 4, "true") == 0) return true;
    if (json.compare(pos, 5, "false") == 0) return false;
    return def;
}

static int HexNibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool ParseHex16(const std::string& hex, uint8_t out[16])
{
    if (hex.size() < 32) return false;
    for (int i = 0; i < 16; i++)
    {
        int a = HexNibble(hex[i * 2]);
        int b = HexNibble(hex[i * 2 + 1]);
        if (a < 0 || b < 0) return false;
        out[i] = (uint8_t)((a << 4) | b);
    }
    return true;
}

static void LoadProofTsv(const fs::path& tsv)
{
    {
        std::lock_guard lk(s_proofMu);
        s_proof.clear();
    }
    std::vector<ProofEntry> loaded;
    s_proofTsv = tsv.string();
    std::ifstream in(tsv);
    if (!in)
    {
        LOG_WARN("[MUSIC] payload proof TSV missing: {}", tsv.string());
        return;
    }
    std::string line;
    bool header = true;
    while (std::getline(in, line))
    {
        if (header) { header = false; continue; }
        if (line.empty()) continue;
        // path \t offset \t size \t sha \t first16
        ProofEntry e;
        size_t p0 = 0;
        auto next = [&](std::string& out) -> bool {
            size_t p1 = line.find('\t', p0);
            if (p1 == std::string::npos)
            {
                out = line.substr(p0);
                p0 = line.size();
                return !out.empty();
            }
            out = line.substr(p0, p1 - p0);
            p0 = p1 + 1;
            return true;
        };
        std::string offS, sizeS, sha, hex16;
        if (!next(e.path) || !next(offS) || !next(sizeS) || !next(sha)) continue;
        next(hex16);
        e.offset = std::strtoull(offS.c_str(), nullptr, 10);
        e.size = std::strtoull(sizeS.c_str(), nullptr, 10);
        e.sha256 = sha;
        e.haveFirst16 = ParseHex16(hex16, e.first16);
        loaded.push_back(std::move(e));
    }
    LOG_INFO("[MUSIC] Loaded {} payload proof entries from {}", loaded.size(), tsv.string());
    std::lock_guard lk(s_proofMu);
    s_proof = std::move(loaded);
}

static bool RunPrepare(const fs::path& manifest, const fs::path& musicDir, const fs::path& cpk,
                       const fs::path& cache, std::string& outJson)
{
    if (FindMusicAssetTool().empty())
    {
        LOG_WARN("[MUSIC] tools/music_asset not found — cannot build patched CPK");
        return false;
    }
    const fs::path outFile = cache / "prepare_last.json";
    const fs::path errFile = cache / "prepare_last.err";
    std::error_code ec;
    fs::create_directories(cache, ec);
    if (ec)
    {
        LOG_WARN("[MUSIC] cannot create cache {}: {}", cache.string(), ec.message());
        return false;
    }
    // Default: do not replace FX variants (main BGM only).
    LOG_INFO("[MUSIC] Preparing assets via music_asset prepare");
    int rc = -1;
    if (!MusicTool_Run({ "prepare", "--manifest", manifest.string(), "--music-dir", musicDir.string(),
                         "--cpk", cpk.string(), "--cache", cache.string(), "--no-fx" },
                       outFile, errFile, rc))
    {
        LOG_WARN("[MUSIC] prepare could not start");
        return false;
    }
    std::ifstream in(outFile);
    if (!in)
    {
        LOG_WARN("[MUSIC] prepare produced no JSON (rc={})", rc);
        return false;
    }
    outJson.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (rc != 0)
    {
        LOG_WARN("[MUSIC] prepare failed (rc={}): {}", rc, outJson.empty() ? "(see prepare_last.err)" : outJson);
        return false;
    }
    return true;
}

} // namespace

void MusicMod_SetDir(const std::string& dir) { s_dirOverride = dir; }
void MusicMod_SetDebug(bool on) { s_debug = on; }
void MusicMod_ForceStage(const std::string&) { /* overlay removed */ }
bool MusicMod_Debug() { return s_debug; }

void MusicMod_Init()
{
    s_active = false;
    s_useOriginal = true;
    s_patchedCpk.clear();
    s_statusJson.clear();
    s_patchedSha.clear();
    {
        std::lock_guard lk(s_proofMu);
        s_proof.clear();
    }
    s_loggedCpkOpen = false;

    if (!g_config.musicModsEnabled)
    {
        LOG_INFO("[MUSIC] Music mods disabled in settings — original CPK");
        return;
    }
    if (!s_dirOverride.empty())
        s_dir = s_dirOverride;
    else if (!g_config.musicModsDir.empty())
        s_dir = g_config.musicModsDir;
    else
        s_dir = MusicManifest_DefaultDir().string();

    const fs::path musicDir = fs::path(s_dir);
    const fs::path manifest = musicDir / "manifest.toml";
    if (!fs::exists(manifest))
    {
        LOG_INFO("[MUSIC] No manifest at {} — original soundtrack", manifest.string());
        return;
    }

    fs::path cpk = MusicPaths_OriginalCpk();
    if (!fs::exists(cpk))
    {
        LOG_WARN("[MUSIC] sonic2010_0.cpk not found — cannot patch (tried {})", cpk.string());
        return;
    }
    LOG_INFO("[MUSIC] original CPK → {}", cpk.string());

    const fs::path cache = DefaultCacheRoot();
    LOG_INFO("[MUSIC] cache root → {}", cache.string());
    std::string json;
    if (!RunPrepare(manifest, musicDir, cpk, cache, json))
    {
        LOG_WARN("[MUSIC] Falling back to original CPK");
        return;
    }
    s_statusJson = json;
    const bool useOrig = JsonGetBool(json, "use_original", true);
    const bool ok = JsonGetBool(json, "ok", false);
    if (!ok)
    {
        LOG_WARN("[MUSIC] Asset prep reported failure — original CPK");
        return;
    }
    if (useOrig)
    {
        LOG_INFO("[MUSIC] {}", JsonGetString(json, "message").empty()
                                   ? "Using original CPK (no active mappings)"
                                   : JsonGetString(json, "message"));
        return;
    }

    s_patchedCpk = JsonGetString(json, "patched_cpk");
    s_patchedSha = JsonGetString(json, "patched_sha256");
    if (s_patchedCpk.empty() || !fs::exists(s_patchedCpk))
    {
        const fs::path cur = cache / "current.json";
        if (fs::exists(cur))
        {
            std::ifstream in(cur);
            std::string cj((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            s_patchedCpk = JsonGetString(cj, "patched_cpk");
            if (s_patchedSha.empty()) s_patchedSha = JsonGetString(cj, "patched_sha256");
            std::string tsv = JsonGetString(cj, "payload_proof_tsv");
            if (!tsv.empty()) LoadProofTsv(tsv);
        }
    }
    if (s_patchedCpk.empty() || !fs::exists(s_patchedCpk))
    {
        LOG_WARN("[MUSIC] Patched CPK path missing — original CPK");
        return;
    }

    // Prefer TSV path from prepare JSON
    {
        std::string tsv = JsonGetString(json, "payload_proof_tsv");
        if (tsv.empty())
        {
            fs::path guess = fs::path(s_patchedCpk).parent_path() / "payload_proof.tsv";
            if (fs::exists(guess)) tsv = guess.string();
        }
        if (!tsv.empty() && s_proof.empty())
            LoadProofTsv(tsv);
    }

    // Register every patched archive listed in prepare status (SNCP8P: one CPK today).
    int registered = 0;
    {
        const std::string& js = s_statusJson;
        size_t pos = js.find("\"overrides\"");
        if (pos != std::string::npos)
        {
            size_t arr = js.find('[', pos);
            size_t end = arr == std::string::npos ? std::string::npos : js.find(']', arr);
            if (arr != std::string::npos && end != std::string::npos)
            {
                std::string block = js.substr(arr, end - arr + 1);
                size_t i = 0;
                while ((i = block.find("\"disc_name\"", i)) != std::string::npos)
                {
                    auto pull = [&](const char* key, size_t from) -> std::string {
                        auto p = block.find(std::string("\"") + key + "\"", from);
                        if (p == std::string::npos || p > from + 200) return {};
                        p = block.find('"', block.find(':', p));
                        if (p == std::string::npos) return {};
                        auto e = block.find('"', p + 1);
                        if (e == std::string::npos) return {};
                        return block.substr(p + 1, e - p - 1);
                    };
                    std::string disc = pull("disc_name", i);
                    std::string host = pull("patched_cpk", i);
                    i += 10;
                    if (disc.empty() || host.empty() || !fs::exists(host)) continue;
                    Disc_RegisterHostOverride(disc, host);
                    registered++;
                    LOG_INFO("[MUSIC] Host override {} → {}", disc, host);
                }
            }
        }
    }
    if (registered == 0)
    {
        Disc_RegisterHostOverride("sonic2010_0.cpk", s_patchedCpk);
        registered = 1;
        LOG_INFO("[MUSIC] Host override sonic2010_0.cpk → {}", s_patchedCpk);
    }
    s_active = true;
    s_useOriginal = false;
    LOG_INFO("[MUSIC] Manifest: {}", manifest.string());
    LOG_INFO("[MUSIC] Original CPK unchanged: {}", cpk.string());
    LOG_INFO("[MUSIC] Patched archive(s): {}  primary={} sha256={}",
             registered, s_patchedCpk,
             s_patchedSha.empty() ? "(see status.json)" : s_patchedSha);
    LOG_INFO("[MUSIC] Proof entries: {} (CRI loads replacement AAX; no host overlay)", s_proof.size());
    if (s_debug)
        LOG_INFO("[MUSIC][dbg] status={}", s_statusJson.size() > 400 ? s_statusJson.substr(0, 400) + "…" : s_statusJson);
}

void MusicMod_Shutdown()
{
    s_active = false;
    std::lock_guard lk(s_proofMu);   // a disc worker may be inside OnCpkHostRead
    s_patchedCpk.clear();
    s_proof.clear();
}

void MusicMod_Tick() {}
void MusicMod_OnStreamActivity(bool active, int voices, int streaming)
{
    if (!s_debug) return;
    static int last = -1;
    const int key = (active ? 1 : 0) | (voices << 1) | (streaming << 8);
    if (key == last) return;
    last = key;
    LOG_INFO("[MUSIC][dbg] AX stream activity active={} voices={} streaming={}", active, voices, streaming);
}
void MusicMod_OnAxVoiceStats(int total, int running, int streaming)
{
    if (!s_debug) return;
    static int lastT = -1, lastR = -1, lastS = -1;
    if (total == lastT && running == lastR && streaming == lastS) return;
    lastT = total; lastR = running; lastS = streaming;
    LOG_INFO("[MUSIC][dbg] AX voices total={} running={} streaming={}", total, running, streaming);
}
void MusicMod_OnStageName(const char* stage, const char* via)
{
    // Natural/stage coverage: observe stage transitions without requiring music mods.
    extern void A2gNat_OnStageHint(const char*, const char*);
    A2gNat_OnStageHint(stage, via);
    if (!stage || !stage[0]) return;
    const bool changed = std::strncmp(s_currentStage, stage, sizeof(s_currentStage)) != 0;
    std::snprintf(s_currentStage, sizeof(s_currentStage), "%s", stage);
    // A5q: log every transition so capture harness can align scenes (not only music-debug).
    if (changed || s_debug || s_active)
        LOG_INFO("[MUSIC] stage context '{}' via {}", stage, via ? via : "?");
}
void MusicMod_OnGuestString(const char* s)
{
    if (!s_debug || !s) return;
    if (std::strncmp(s, "bgm_", 4) == 0)
        LOG_INFO("[MUSIC][dbg] guest cue/string '{}'", s);
}

void MusicMod_OnDiscPath(const std::string& path)
{
    if (!s_active) return;
    std::string lower = path;
    for (char& c : lower) c = (char)tolower((unsigned char)c);
    if (lower.find("sonic2010_0.cpk") == std::string::npos) return;
    if (s_loggedCpkOpen.exchange(true)) return;
    LOG_INFO("[MUSIC] Game opened CPK via disc path '{}' — host override {}",
             path, s_patchedCpk);
}

static std::string Sha256FileRange(const fs::path& path, uint64_t off, uint64_t size)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    in.seekg((std::streamoff)off);
    Sha256 h;
    std::vector<char> buf(1 << 20);
    uint64_t left = size;
    while (left)
    {
        const size_t n = (size_t)std::min<uint64_t>(left, buf.size());
        in.read(buf.data(), (std::streamsize)n);
        if ((size_t)in.gcount() != n) return {};
        h.Update(buf.data(), n);
        left -= n;
    }
    uint8_t d[32];
    h.Final(d);
    static const char* kHex = "0123456789abcdef";
    std::string out(64, '0');
    for (int i = 0; i < 32; i++)
    {
        out[2 * i] = kHex[d[i] >> 4];
        out[2 * i + 1] = kHex[d[i] & 15];
    }
    return out;
}

void MusicMod_OnCpkHostRead(const std::string& hostPath, uint64_t fileOffset, uint32_t length, const uint8_t* data)
{
    if (!s_active || !data || length == 0) return;
    std::lock_guard lk(s_proofMu);
    if (s_proof.empty()) return;
    if (!s_patchedCpk.empty())
    {
        if (hostPath.find("sonic2010_0.cpk") == std::string::npos && hostPath != s_patchedCpk)
            return;
    }
    for (auto& e : s_proof)
    {
        if (e.matched) continue;
        const uint64_t end = e.offset + e.size;
        const uint64_t r0 = fileOffset;
        const uint64_t r1 = fileOffset + length;
        if (r1 <= e.offset || r0 >= end) continue;

        if (r0 <= e.offset && r1 > e.offset && e.haveFirst16)
        {
            const uint32_t at = (uint32_t)(e.offset - r0);
            if (at + 16 <= length)
            {
                const bool ok = std::memcmp(data + at, e.first16, 16) == 0;
                if (ok)
                {
                    e.matched = true;
                    // The full hash re-reads and hashes the whole track (MBs) on the disc
                    // worker before the game gets its data, so only in debug mode; the
                    // 16-byte match above already shows the replacement is being read.
                    std::string liveSha;
                    if (s_debug && !s_patchedCpk.empty())
                        liveSha = Sha256FileRange(s_patchedCpk, e.offset, e.size);
                    const bool shaOk = !liveSha.empty() && liveSha == e.sha256;
                    LOG_INFO("[MUSIC] PROOF: CPK read supplies replacement AAX '{}' "
                             "@ cpk+{:x} size={} first16=match full_sha256={} (expected {})",
                             e.path, e.offset, (unsigned)e.size,
                             shaOk ? "MATCH" : (liveSha.empty() ? (s_debug ? "unverified" : "not checked (debug only)") : liveSha),
                             e.sha256);
                    if (s_debug && !shaOk && !liveSha.empty())
                        LOG_WARN("[MUSIC][dbg] payload SHA mismatch vs proof TSV");
                }
                else
                {
                    LOG_WARN("[MUSIC] PROOF FAIL: expected AAX '{}' first16 mismatch at cpk+{:x}",
                             e.path, e.offset);
                }
            }
        }
        else if (s_debug)
        {
            LOG_INFO("[MUSIC][dbg] CPK read overlaps '{}' host_off={:x}+{:x} entry={:x}+{:x}",
                     e.path, fileOffset, length, e.offset, e.size);
        }
    }
}

bool MusicMod_SilenceStreams() { return false; }
bool MusicMod_SilenceVoice(bool, bool, uint32_t, int16_t) { return false; }
void MusicMod_MixInto(int16_t*, uint32_t, uint32_t) {}

bool MusicMod_Active() { return s_active; }
bool MusicMod_UsingOriginalCpk() { return s_useOriginal; }
const char* MusicMod_CurrentCue() { return ""; }
const char* MusicMod_CurrentStage() { return s_currentStage; }
const char* MusicMod_PatchedCpk() { return s_patchedCpk.c_str(); }
