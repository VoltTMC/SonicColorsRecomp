#pragma once
// The game's own UI art, read from the player's disc at runtime (nothing is shipped).
//
// Chain (see docs/GAME_UI_ASSETS.md):
//   files/sonic2010_0.cpk  (CRI CPK, @UTF tables)  ->  ui/ui_option_e.arc  (CRILAYLA-compressed)
//   -> U8 archive  ->  arc/ui_option.gncp (CSD project "NGIF"/"nCPJ", big-endian)
//                      arc/ui_option.tls  (TPL: GX textures, IA4 / IA8 / CMPR here)
//
// This header is the GPU-free part: parsing and decoding to RGBA8. The textures are turned
// into ImGui textures by game_ui_assets_gpu.h.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// ---- CRI CPK --------------------------------------------------------------------------------
class GameUiCpk
{
public:
    struct Entry
    {
        std::string path;        // "DirName/FileName"
        uint64_t offset = 0;     // absolute offset in the .cpk
        uint32_t size = 0;       // stored size
        uint32_t extractSize = 0;
    };
    // Reads the CPK header and its TOC. error gets a reason on failure.
    bool Open(const std::string& hostPath, std::string* error = nullptr);
    // A member by path ("ui/ui_option_e.arc", case-insensitive), decompressed.
    bool Read(std::string_view path, std::vector<uint8_t>& out, std::string* error = nullptr) const;
    const Entry* Find(std::string_view path) const;
    const std::vector<Entry>& Entries() const { return m_entries; }

private:
    std::string m_path;
    std::vector<Entry> m_entries;   // first occurrence of each path (the TOC repeats files)
};

// CRILAYLA: a CPK member stored compressed. out gets ExtractSize bytes (0x100 header + body).
bool GameUi_DecompressLayla(const uint8_t* in, size_t size, std::vector<uint8_t>& out);

// ---- U8 archive -----------------------------------------------------------------------------
struct GameUiArcFile
{
    std::string path;   // full path inside the archive, e.g. "arc/ui_option.gncp"
    uint32_t offset = 0, size = 0;
};
bool GameUi_ListU8(const std::vector<uint8_t>& arc, std::vector<GameUiArcFile>& out);

// ---- TPL textures ---------------------------------------------------------------------------
struct GameUiImage
{
    uint32_t width = 0, height = 0;
    uint32_t gxFormat = 0;            // GXTexFmt (runtime/gx/texture_decode.h)
    std::vector<uint32_t> rgba;       // RGBA8, R in the low byte, rows top to bottom
};
bool GameUi_DecodeTpl(const uint8_t* data, size_t size, std::vector<GameUiImage>& out);

// ---- CSD project (.gncp) --------------------------------------------------------------------
// Coordinates are as stored: positions are fractions of the 640x480 layout (x / 640, y / 480),
// sprite UVs are 0..1 in the texture.
struct GameUiSubImage
{
    uint32_t texture = 0;               // index into the .tls
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
};

struct GameUiCast
{
    enum Type : uint32_t { Null = 0, Sprite = 1, Font = 2 };
    std::string name;            // not unique inside a scene (e.g. several "cb")
    uint32_t type = Null;
    uint32_t group = 0, index = 0;      // group and cast index inside the group
    int parent = -1;                    // index (in GameUiScene::casts) of the parent, -1 root
    uint32_t width = 0, height = 0;     // pixels in the 640x480 layout
    float quad[8] = {};                 // TL, BL, TR, BR corners (x, y), fractions of 640x480
    uint32_t flags = 0;                 // cast word +0x38; kFlipX / kFlipY mirror the image
    static constexpr uint32_t kFlipX = 0x400, kFlipY = 0x800;
    // default pose (CastInfo): relative to the parent, before animation
    bool hidden = false;
    float x = 0, y = 0;                 // translation, fractions of 640x480
    float rotation = 0;                 // degrees
    float scaleX = 1, scaleY = 1;
    int subImage = -1;                  // index into subImages, -1 = none (plain colour quad)
    uint32_t color = 0xFFFFFFFF;        // RGBA, R in the high byte (as stored)
    uint32_t gradient[4] = {};          // TL, BL, TR, BR colours, RGBA
    std::vector<int> subImages;         // the cast's pattern list (indices into the scene's
                                        // subImages, -1 = empty slot); animations pick one
};

// Animations (a scene's named motions). A track animates one property of one cast with
// keyframes; frames are at the scene's fps (30 in ui_option).
struct GameUiKey
{
    float frame = 0;
    uint32_t value = 0;                 // float bits, or RGBA (R in the high byte) for colours
    uint32_t interp = 1;                // 0 step, 1 linear, 2 curve (Hermite, `tangent` per frame)
    float tangent = 0;
};

struct GameUiTrack
{
    enum Prop : uint32_t { Hide, X, Y, Rotation, ScaleX, ScaleY, SubImage, Color, GradTL, GradBL, GradTR, GradBR, Count };
    int cast = -1;                      // index into GameUiScene::casts
    Prop prop = Hide;
    std::vector<GameUiKey> keys;        // by frame
    bool repeat = false;                // the track repeats over its own keys (track word 0 == 2):
                                        // past its last key the frame wraps by that key's frame
    // The value at a frame (before the first key: the first key's; after the last: the last's)
    float Float(float frame) const;
    uint32_t Rgba(float frame) const;   // colours: each channel on its own
};

struct GameUiAnimation
{
    std::string name;
    float frames = 0;                   // length
    std::vector<GameUiTrack> tracks;
    const GameUiTrack* Find(int cast, GameUiTrack::Prop prop) const;
};

struct GameUiScene
{
    std::string name;
    uint32_t version = 0;
    float fps = 0, aspect = 0;
    std::vector<std::pair<float, float>> textureSizes;   // per texture, fractions of 640x480
    std::vector<GameUiSubImage> subImages;
    std::vector<GameUiCast> casts;      // in group / index order
    std::vector<GameUiAnimation> animations;
    const GameUiAnimation* Animation(std::string_view name) const;
    // First cast with this name (nullptr if none).
    const GameUiCast* Find(std::string_view cast) const;
};

struct GameUiProject
{
    std::string name;
    std::vector<GameUiScene> scenes;
    const GameUiScene* Find(std::string_view scene) const;
};
bool GameUi_ParseCsd(const uint8_t* data, size_t size, GameUiProject& out, std::string* error = nullptr);

// ---- Everything of one UI archive -----------------------------------------------------------
// A sprite ready to draw: texture index, UVs (already swapped for a mirrored cast) and its
// pixel size in the 640x480 layout.
struct GameUiSprite
{
    uint32_t texture = 0;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    float width = 0, height = 0;
};

struct GameUiPack
{
    std::string arcPath;                         // "ui/ui_option_e.arc"
    std::vector<GameUiArcFile> files;
    // one entry per .gncp of the archive, with the textures of the .tls of the same name
    struct Project
    {
        std::string name;                        // "ui_option"
        GameUiProject csd;
        std::vector<GameUiImage> textures;
    };
    std::vector<Project> projects;
    const Project* Find(std::string_view project) const;
    // Sprite of a cast's default pose (the first cast of that name that has an image); false
    // if there is none.
    bool Sprite(std::string_view project, std::string_view scene, std::string_view cast,
                GameUiSprite& out) const;
};
// arcPath like "ui/ui_option_e.arc". Fails when the archive or any of its projects cannot be
// read; error gets the reason.
bool GameUi_LoadPack(const GameUiCpk& cpk, const std::string& arcPath, GameUiPack& out,
                     std::string* error = nullptr);
// The CPK's language suffix (e f g i j s) for Config::language (Wii IPL.LNG numbering).
char GameUi_LanguageSuffix(int language);
