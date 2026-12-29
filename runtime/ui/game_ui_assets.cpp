#include "game_ui_assets.h"
#include "../gx/texture_decode.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <unordered_set>
#include <utility>

namespace
{
uint16_t BE16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
uint32_t BE32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
uint64_t BE64(const uint8_t* p) { return ((uint64_t)BE32(p) << 32) | BE32(p + 4); }
uint32_t LE32(const uint8_t* p) { return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
float BEF(const uint8_t* p)
{
    uint32_t v = BE32(p);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

std::string Lower(std::string_view s)
{
    std::string r(s);
    for (char& c : r) c = (char)std::tolower((unsigned char)c);
    return r;
}

void SetError(std::string* error, std::string msg)
{
    if (error) *error = std::move(msg);
}

struct FileCloser
{
    void operator()(FILE* f) const { if (f) fclose(f); }
};
using File = std::unique_ptr<FILE, FileCloser>;

// path is UTF-8; Windows' narrow fopen would read it in the ANSI code page
FILE* OpenRead(const std::string& path)
{
#ifdef _WIN32
    const std::filesystem::path p(std::u8string(path.begin(), path.end()));
    return _wfopen(p.c_str(), L"rb");
#else
    return fopen(path.c_str(), "rb");
#endif
}

bool ReadAt(FILE* f, uint64_t off, size_t n, std::vector<uint8_t>& out)
{
    out.resize(n);
#if defined(_WIN32)
    if (_fseeki64(f, (long long)off, SEEK_SET) != 0) return false;
#else
    if (fseeko(f, (off_t)off, SEEK_SET) != 0) return false;
#endif
    return fread(out.data(), 1, n, f) == n;
}

// ---- @UTF tables ----------------------------------------------------------------------------
struct UtfValue
{
    bool present = false;
    uint64_t u = 0;
    std::string s;
};

struct UtfTable
{
    std::vector<std::string> columns;
    std::vector<std::vector<UtfValue>> rows;
    int Column(std::string_view name) const
    {
        for (size_t i = 0; i < columns.size(); i++)
            if (columns[i] == name) return (int)i;
        return -1;
    }
    const UtfValue* Get(size_t row, std::string_view col) const
    {
        int c = Column(col);
        if (c < 0 || row >= rows.size()) return nullptr;
        return rows[row][c].present ? &rows[row][c] : nullptr;
    }
};

// Some CPKs scramble their tables; this one does not, but the key is the standard one.
void UtfDescramble(std::vector<uint8_t>& b)
{
    uint32_t m = 0x655F;
    for (uint8_t& c : b)
    {
        c ^= (uint8_t)m;
        m = (m * 0x4115) & 0xFFFF;
    }
}

// b holds "@UTF" + size + table.
bool ParseUtf(std::vector<uint8_t> b, UtfTable& out)
{
    if (b.size() < 8) return false;
    if (memcmp(b.data(), "@UTF", 4) != 0)
    {
        UtfDescramble(b);
        if (memcmp(b.data(), "@UTF", 4) != 0) return false;
    }
    const uint32_t size = BE32(&b[4]);
    if (size < 24 || 8 + (size_t)size > b.size()) return false;
    const uint8_t* t = b.data() + 8;
    const uint32_t rowsOff = BE32(t), strOff = BE32(t + 4), dataOff = BE32(t + 8);
    const uint16_t ncol = BE16(t + 16), rowLen = BE16(t + 18);
    const uint32_t nrows = BE32(t + 20);
    if (rowsOff > size || strOff > size || dataOff > size) return false;

    auto str = [&](uint32_t o) -> std::string {
        size_t p = (size_t)strOff + o;
        if (p >= size) return {};
        const char* s = (const char*)t + p;
        return std::string(s, strnlen(s, size - p));
    };
    // reads one value of type typ at p, advancing p; false on overrun / unknown type
    auto read = [&](uint32_t& p, uint32_t typ, UtfValue& v) -> bool {
        static const uint8_t kSize[16] = { 1, 1, 2, 2, 4, 4, 8, 8, 4, 8, 4, 8, 0, 0, 0, 0 };
        uint32_t n = kSize[typ & 15];
        if (!n || (uint64_t)p + n > size) return false;
        v.present = true;
        switch (typ)
        {
        case 0: case 1: v.u = t[p]; break;
        case 2: case 3: v.u = BE16(t + p); break;
        case 4: case 5: case 8: v.u = BE32(t + p); break;
        case 6: case 7: case 9: v.u = BE64(t + p); break;
        case 0xA: v.s = str(BE32(t + p)); break;
        case 0xB: v.u = ((uint64_t)BE32(t + p) << 32) | BE32(t + p + 4); break;   // data: offset, size
        }
        p += n;
        return true;
    };

    struct Col { uint8_t storage, type; UtfValue constant; };
    std::vector<Col> cols(ncol);
    uint32_t p = 24;
    out.columns.resize(ncol);
    for (uint16_t i = 0; i < ncol; i++)
    {
        if ((uint64_t)p + 5 > size) return false;
        uint8_t flags = t[p];
        out.columns[i] = str(BE32(t + p + 1));
        p += 5;
        cols[i].storage = flags & 0xF0;
        cols[i].type = flags & 0x0F;
        if (cols[i].storage == 0x30 && !read(p, cols[i].type, cols[i].constant)) return false;
    }
    // every row must fit in the table before space is set aside for them (a damaged or
    // modded file could claim billions); a table of constants only has no row bytes to check
    if (rowLen ? (uint64_t)nrows * rowLen > (uint64_t)size - rowsOff : nrows > 0x10000) return false;
    out.rows.assign(nrows, std::vector<UtfValue>(ncol));
    for (uint32_t r = 0; r < nrows; r++)
    {
        uint32_t q = rowsOff + r * (uint32_t)rowLen;
        for (uint16_t c = 0; c < ncol; c++)
        {
            if (cols[c].storage == 0x50)
            {
                if (!read(q, cols[c].type, out.rows[r][c])) return false;
            }
            else if (cols[c].storage == 0x30)
                out.rows[r][c] = cols[c].constant;
        }
    }
    return true;
}

// reads a "CPK "/"TOC " chunk at off: 16-byte chunk header, then an @UTF table
bool ReadUtfChunk(FILE* f, uint64_t off, const char* magic, UtfTable& out)
{
    std::vector<uint8_t> h;
    if (!ReadAt(f, off, 24, h) || memcmp(h.data(), magic, 4) != 0) return false;
    uint32_t utfSize = BE32(&h[20]);
    if (h[16] != '@')   // scrambled: the size is scrambled too, use the chunk's own size
        utfSize = LE32(&h[8]) - 8;
    if (utfSize > (64u << 20)) return false;
    std::vector<uint8_t> b;
    if (!ReadAt(f, off + 16, 8 + (size_t)utfSize, b)) return false;
    return ParseUtf(std::move(b), out);
}
}   // namespace

// ---- CPK ------------------------------------------------------------------------------------
bool GameUiCpk::Open(const std::string& hostPath, std::string* error)
{
    m_path = hostPath;
    m_entries.clear();
    File f(OpenRead(hostPath));
    if (!f) return SetError(error, "cannot open " + hostPath), false;
    UtfTable hdr, toc;
    if (!ReadUtfChunk(f.get(), 0, "CPK ", hdr) || hdr.rows.empty())
        return SetError(error, "not a CPK: " + hostPath), false;
    const UtfValue* tocOff = hdr.Get(0, "TocOffset");
    const UtfValue* contentOff = hdr.Get(0, "ContentOffset");
    if (!tocOff) return SetError(error, "CPK without a TOC: " + hostPath), false;
    // file offsets in the TOC count from the TOC (or from the content, if that comes first)
    uint64_t base = tocOff->u;
    if (contentOff && contentOff->u < base) base = contentOff->u;
    if (!ReadUtfChunk(f.get(), tocOff->u, "TOC ", toc))
        return SetError(error, "cannot read the CPK TOC"), false;

    std::unordered_set<std::string> seen;
    for (size_t r = 0; r < toc.rows.size(); r++)
    {
        const UtfValue* dir = toc.Get(r, "DirName");
        const UtfValue* name = toc.Get(r, "FileName");
        const UtfValue* size = toc.Get(r, "FileSize");
        const UtfValue* ext = toc.Get(r, "ExtractSize");
        const UtfValue* off = toc.Get(r, "FileOffset");
        if (!name || !size || !off) continue;
        Entry e;
        e.path = (dir && !dir->s.empty()) ? dir->s + "/" + name->s : name->s;
        e.offset = base + off->u;
        e.size = (uint32_t)size->u;
        e.extractSize = ext ? (uint32_t)ext->u : e.size;
        // the same file is stored several times (once per load group): keep the first
        if (seen.insert(Lower(e.path)).second) m_entries.push_back(std::move(e));
    }
    if (m_entries.empty()) return SetError(error, "empty CPK TOC"), false;
    return true;
}

const GameUiCpk::Entry* GameUiCpk::Find(std::string_view path) const
{
    std::string want = Lower(path);
    for (const Entry& e : m_entries)
        if (Lower(e.path) == want) return &e;
    return nullptr;
}

bool GameUiCpk::Read(std::string_view path, std::vector<uint8_t>& out, std::string* error) const
{
    const Entry* e = Find(path);
    if (!e) return SetError(error, std::string(path) + " is not in the CPK"), false;
    File f(OpenRead(m_path));
    std::vector<uint8_t> raw;
    if (!f || !ReadAt(f.get(), e->offset, e->size, raw))
        return SetError(error, "cannot read " + std::string(path) + " from " + m_path), false;
    if (e->size >= 16 && memcmp(raw.data(), "CRILAYLA", 8) == 0)
    {
        if (!GameUi_DecompressLayla(raw.data(), raw.size(), out))
            return SetError(error, "cannot decompress " + std::string(path)), false;
    }
    else
        out = std::move(raw);
    if (e->extractSize && out.size() != e->extractSize)
        return SetError(error, std::string(path) + ": unexpected size after decompression"), false;
    return true;
}

// ---- CRILAYLA -------------------------------------------------------------------------------
// LZ, read backwards bit by bit from the end; the first 0x100 bytes of the output are stored
// uncompressed after the compressed body.
bool GameUi_DecompressLayla(const uint8_t* in, size_t size, std::vector<uint8_t>& out)
{
    if (size < 16 + 0x100 || memcmp(in, "CRILAYLA", 8) != 0) return false;
    const uint32_t usize = LE32(in + 8), hdrOff = LE32(in + 12);
    if ((uint64_t)hdrOff + 0x10 + 0x100 > size || usize > (256u << 20)) return false;
    out.assign((size_t)usize + 0x100, 0);
    memcpy(out.data(), in + 0x10 + hdrOff, 0x100);

    int64_t inPos = (int64_t)size - 0x100 - 1;
    uint32_t pool = 0, left = 0;
    bool overrun = false;
    auto bits = [&](uint32_t n) -> uint32_t {
        uint32_t v = 0;
        while (n)
        {
            if (!left)
            {
                if (inPos < 0) { overrun = true; return 0; }
                pool = in[inPos--];
                left = 8;
            }
            uint32_t k = std::min(left, n);
            v = (v << k) | ((pool >> (left - k)) & ((1u << k) - 1));
            left -= k;
            n -= k;
        }
        return v;
    };
    static const uint32_t kVle[4] = { 2, 3, 5, 8 };
    const int64_t outEnd = 0x100 + (int64_t)usize - 1;
    int64_t done = 0;
    while (done < usize && !overrun)
    {
        if (bits(1))
        {
            int64_t from = outEnd - done + bits(13) + 3;
            int64_t len = 3;
            int lvl = 0;
            for (; lvl < 4; lvl++)
            {
                uint32_t v = bits(kVle[lvl]);
                len += v;
                if (v != (1u << kVle[lvl]) - 1) break;
            }
            if (lvl == 4)
            {
                uint32_t v;
                do { v = bits(8); len += v; } while (v == 255 && !overrun);
            }
            for (int64_t i = 0; i < len && done < usize; i++)
            {
                if (from < 0 || from > outEnd) return false;
                out[outEnd - done] = out[from--];
                done++;
            }
        }
        else
        {
            out[outEnd - done] = (uint8_t)bits(8);
            done++;
        }
    }
    return !overrun;
}

// ---- U8 -------------------------------------------------------------------------------------
bool GameUi_ListU8(const std::vector<uint8_t>& a, std::vector<GameUiArcFile>& out)
{
    out.clear();
    if (a.size() < 0x20 || BE32(a.data()) != 0x55AA382D) return false;
    const uint32_t root = BE32(&a[4]);
    if ((uint64_t)root + 12 > a.size()) return false;
    const uint32_t n = BE32(&a[root + 8]);
    const uint64_t strTab = (uint64_t)root + (uint64_t)n * 12;
    if (n == 0 || strTab > a.size()) return false;
    auto name = [&](uint32_t o) -> std::string {
        uint64_t p = strTab + o;
        if (p >= a.size()) return {};
        const char* s = (const char*)a.data() + p;
        return std::string(s, strnlen(s, a.size() - p));
    };
    // directory stack: (index past its last node, path prefix)
    std::vector<std::pair<uint32_t, std::string>> dirs{ { n, "" } };
    for (uint32_t i = 1; i < n; i++)
    {
        const uint8_t* e = &a[root + i * 12];
        while (dirs.size() > 1 && i >= dirs.back().first) dirs.pop_back();
        std::string path = dirs.back().second + name(BE32(e) & 0xFFFFFF);
        uint32_t off = BE32(e + 4), size = BE32(e + 8);
        if (e[0] == 1)
        {
            if (size <= i || size > n) return false;
            dirs.push_back({ size, path + "/" });
        }
        else
        {
            if ((uint64_t)off + size > a.size()) return false;
            out.push_back({ std::move(path), off, size });
        }
    }
    return true;
}

// ---- TPL ------------------------------------------------------------------------------------
bool GameUi_DecodeTpl(const uint8_t* d, size_t size, std::vector<GameUiImage>& out)
{
    out.clear();
    if (size < 12 || BE32(d) != 0x0020AF30) return false;
    const uint32_t n = BE32(d + 4), table = BE32(d + 8);
    if (n > 1024 || (uint64_t)table + (uint64_t)n * 8 > size) return false;
    std::vector<uint8_t> palette;
    for (uint32_t i = 0; i < n; i++)
    {
        const uint32_t ih = BE32(d + table + i * 8), ph = BE32(d + table + i * 8 + 4);
        if ((uint64_t)ih + 12 > size) return false;
        GameUiImage img;
        img.height = BE16(d + ih);
        img.width = BE16(d + ih + 2);
        img.gxFormat = BE32(d + ih + 4);
        const uint32_t data = BE32(d + ih + 8);
        if (!img.width || !img.height || img.width > 4096 || img.height > 4096) return false;
        switch (img.gxFormat)
        {
        case TF_I4: case TF_I8: case TF_IA4: case TF_IA8: case TF_RGB565: case TF_RGB5A3:
        case TF_RGBA8: case TF_C4: case TF_C8: case TF_C14X2: case TF_CMPR: break;
        default: return false;
        }
        if ((uint64_t)data + GXTex_Size(img.gxFormat, img.width, img.height) > size) return false;
        const uint8_t* tlut = nullptr;
        uint32_t tlutFmt = 0;
        if (img.gxFormat == TF_C4 || img.gxFormat == TF_C8 || img.gxFormat == TF_C14X2)
        {
            if (!ph || (uint64_t)ph + 12 > size) return false;
            const uint32_t entries = BE16(d + ph);
            tlutFmt = BE32(d + ph + 4);
            const uint32_t pd = BE32(d + ph + 8);
            if ((uint64_t)pd + entries * 2ull > size) return false;
            // The decoder indexes the palette with every value the format can hold, not
            // just the entry count the file gives, so a short palette is copied into a
            // full-size one (missing entries black) instead of reading past the file.
            const size_t full = img.gxFormat == TF_C4 ? 16 : img.gxFormat == TF_C8 ? 256 : 0x4000;
            palette.assign(full * 2, 0);
            memcpy(palette.data(), d + pd, std::min<size_t>(entries, full) * 2);
            tlut = palette.data();
        }
        img.rgba.assign((size_t)img.width * img.height, 0);
        GXTex_Decode(img.rgba.data(), d + data, img.width, img.height, img.gxFormat, tlut, tlutFmt);
        out.push_back(std::move(img));
    }
    return true;
}

// ---- CSD ------------------------------------------------------------------------------------
namespace
{
// Offsets inside the nCPJ chunk count from the chunk's start.
struct Csd
{
    const uint8_t* b;
    size_t n;
    bool bad = false;
    bool Ok(uint64_t o, uint64_t len) { if (o + len > n) bad = true; return !bad; }
    uint32_t U(uint64_t o) { return Ok(o, 4) ? BE32(b + o) : 0; }
    int32_t I(uint64_t o) { return (int32_t)U(o); }
    float F(uint64_t o) { return Ok(o, 4) ? BEF(b + o) : 0.f; }
    std::string S(uint64_t o)
    {
        if (!Ok(o, 1)) return {};
        return std::string((const char*)b + o, strnlen((const char*)b + o, n - o));
    }
};

constexpr uint32_t kCastSize = 0x74;
constexpr uint32_t kMaxCount = 1u << 16;

void ParseScene(Csd& c, uint32_t so, GameUiScene& s)
{
    s.version = c.U(so);
    s.fps = c.F(so + 0x08);
    const uint32_t texCount = c.U(so + 0x14), texOff = c.U(so + 0x18);
    const uint32_t subCount = c.U(so + 0x1C), subOff = c.U(so + 0x20);
    const uint32_t grpCount = c.U(so + 0x24), grpOff = c.U(so + 0x28);
    const uint32_t castCount = c.U(so + 0x2C), dictOff = c.U(so + 0x30);
    s.aspect = c.F(so + 0x40);
    if (texCount > kMaxCount || subCount > kMaxCount || grpCount > kMaxCount || castCount > kMaxCount)
    {
        c.bad = true;
        return;
    }
    for (uint32_t i = 0; i < texCount; i++)
        s.textureSizes.push_back({ c.F(texOff + i * 8), c.F(texOff + i * 8 + 4) });
    for (uint32_t i = 0; i < subCount; i++)
    {
        uint32_t o = subOff + i * 20;
        s.subImages.push_back({ c.U(o), c.F(o + 4), c.F(o + 8), c.F(o + 12), c.F(o + 16) });
    }
    // casts by group, in order; names come from the dictionary
    std::vector<std::vector<int>> slot(grpCount);   // (group, index) -> casts[]
    for (uint32_t g = 0; g < grpCount && !c.bad; g++)
    {
        const uint32_t n = c.U(grpOff + g * 16), table = c.U(grpOff + g * 16 + 4);
        const uint32_t tree = c.U(grpOff + g * 16 + 12);
        if (n > kMaxCount) { c.bad = true; return; }
        const size_t first = s.casts.size();
        for (uint32_t i = 0; i < n && !c.bad; i++)
        {
            const uint32_t co = c.U(table + i * 4);
            if (!c.Ok(co, kCastSize)) break;
            GameUiCast k;
            k.group = g;
            k.index = i;
            k.type = c.U(co + 0x04);
            for (int q = 0; q < 8; q++) k.quad[q] = c.F(co + 0x0C + q * 4);
            k.flags = c.U(co + 0x38);
            k.width = c.U(co + 0x50);
            k.height = c.U(co + 0x54);
            const uint32_t nsub = c.U(co + 0x3C), subList = c.U(co + 0x40);
            if (nsub > kMaxCount) { c.bad = true; return; }
            for (uint32_t j = 0; j < nsub; j++) k.subImages.push_back(c.I(subList + j * 4));
            if (const uint32_t ci = c.U(co + 0x30))
            {
                k.hidden = c.U(ci) != 0;
                k.x = c.F(ci + 0x04);
                k.y = c.F(ci + 0x08);
                k.rotation = c.F(ci + 0x0C);
                k.scaleX = c.F(ci + 0x10);
                k.scaleY = c.F(ci + 0x14);
                const float sub = c.F(ci + 0x18);
                k.color = c.U(ci + 0x1C);
                for (int q = 0; q < 4; q++) k.gradient[q] = c.U(ci + 0x20 + q * 4);
                if (sub >= 0 && (size_t)sub < k.subImages.size())
                {
                    int idx = k.subImages[(size_t)sub];
                    if (idx >= 0 && (size_t)idx < s.subImages.size()) k.subImage = idx;
                }
            }
            slot[g].push_back((int)s.casts.size());
            s.casts.push_back(std::move(k));
        }
        if (c.bad) return;
        // hierarchy: per cast {first child, next sibling}, -1 = none; cast 0 is the root
        if (tree && c.Ok(tree, (uint64_t)n * 8))
        {
            std::vector<int> stack{ 0 };
            std::vector<bool> visited(n, false);
            while (!stack.empty())
            {
                int i = stack.back();
                stack.pop_back();
                if (i < 0 || (uint32_t)i >= n || visited[i]) continue;
                visited[i] = true;
                for (int ch = c.I(tree + i * 8); ch >= 0 && (uint32_t)ch < n && !visited[ch];
                     ch = c.I(tree + ch * 8 + 4))
                {
                    s.casts[first + ch].parent = (int)(first + i);
                    stack.push_back(ch);
                }
            }
        }
    }
    for (uint32_t i = 0; i < castCount && !c.bad; i++)
    {
        const uint32_t o = dictOff + i * 12;
        const uint32_t g = c.U(o + 4), idx = c.U(o + 8);
        if (g < slot.size() && idx < slot[g].size()) s.casts[slot[g][idx]].name = c.S(c.U(o));
    }
    // Animations: +0x34 count, +0x38 per animation {group count, groups}, +0x3C names
    // {name, index}, +0x44 per animation {flags, length}. A group lists its casts {track bits,
    // tracks}; a track is {flags (2 = repeats), key count, keys} for each set bit, low bit first; a key is 0x18
    // bytes {frame, value, interpolation, tangent, 0, 0}.
    const uint32_t animCount = c.U(so + 0x34), keyList = c.U(so + 0x38), animDict = c.U(so + 0x3C);
    const uint32_t frameList = c.U(so + 0x44);
    if (animCount > kMaxCount) { c.bad = true; return; }
    for (uint32_t i = 0; i < animCount && !c.bad; i++)
    {
        GameUiAnimation a;
        a.name = c.S(c.U(animDict + i * 8));
        const uint32_t idx = c.U(animDict + i * 8 + 4);
        if (idx >= animCount) { c.bad = true; return; }
        a.frames = c.F(frameList + idx * 8 + 4);
        const uint32_t groups = c.U(keyList + idx * 8), groupOff = c.U(keyList + idx * 8 + 4);
        if (groups > slot.size()) { c.bad = true; return; }
        for (uint32_t g = 0; g < groups && !c.bad; g++)
        {
            const uint32_t n = c.U(groupOff + g * 8), castOff = c.U(groupOff + g * 8 + 4);
            if (n > slot[g].size()) { c.bad = true; return; }
            for (uint32_t k = 0; k < n && !c.bad; k++)
            {
                const uint32_t bits = c.U(castOff + k * 8), trackOff = c.U(castOff + k * 8 + 4);
                uint32_t t = 0;
                for (uint32_t prop = 0; prop < GameUiTrack::Count && !c.bad; prop++)
                {
                    if (!(bits & (1u << prop))) continue;
                    GameUiTrack tr;
                    tr.cast = slot[g][k];
                    tr.prop = (GameUiTrack::Prop)prop;
                    tr.repeat = c.U(trackOff + t * 12) == 2;
                    const uint32_t keys = c.U(trackOff + t * 12 + 4), keyOff = c.U(trackOff + t * 12 + 8);
                    t++;
                    if (keys > kMaxCount) { c.bad = true; return; }
                    for (uint32_t q = 0; q < keys && !c.bad; q++)
                    {
                        const uint32_t ko = keyOff + q * 0x18;
                        tr.keys.push_back({ (float)c.U(ko), c.U(ko + 4), c.U(ko + 8), c.F(ko + 12) });
                    }
                    a.tracks.push_back(std::move(tr));
                }
            }
        }
        s.animations.push_back(std::move(a));
    }
}

float BitsF(uint32_t u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}

// Value of one channel between two keys (v0, v1 already picked out)
float Between(const GameUiKey& a, const GameUiKey& b, float frame, float v0, float v1, bool curve)
{
    if (a.interp == 0 || b.frame <= a.frame) return v0;
    const float len = b.frame - a.frame, t = (frame - a.frame) / len;
    if (!curve || a.interp != 2) return v0 + (v1 - v0) * t;
    const float t2 = t * t, t3 = t2 * t;
    return v0 * (2 * t3 - 3 * t2 + 1) + v1 * (3 * t2 - 2 * t3) + a.tangent * len * (t3 - 2 * t2 + t) + b.tangent * len * (t3 - t2);
}
}   // namespace

// A repeating track wraps past its last key (as the game's evaluator, fn_805DE8FC, with fmod)
static float Wrap(const GameUiTrack& t, float frame)
{
    const float last = t.keys.empty() ? 0.0f : t.keys.back().frame;
    if (t.repeat && last > 0.0f && frame > last) return std::fmod(frame, last);
    return frame;
}

float GameUiTrack::Float(float frame) const
{
    if (keys.empty()) return 0.0f;
    frame = Wrap(*this, frame);
    if (frame <= keys.front().frame) return BitsF(keys.front().value);
    for (size_t i = 0; i + 1 < keys.size(); i++)
        if (frame < keys[i + 1].frame)
            return Between(keys[i], keys[i + 1], frame, BitsF(keys[i].value), BitsF(keys[i + 1].value), true);
    return BitsF(keys.back().value);
}

uint32_t GameUiTrack::Rgba(float frame) const
{
    if (keys.empty()) return 0xFFFFFFFFu;
    frame = Wrap(*this, frame);
    if (frame <= keys.front().frame) return keys.front().value;
    for (size_t i = 0; i + 1 < keys.size(); i++)
        if (frame < keys[i + 1].frame)
        {
            uint32_t out = 0;
            for (int sh = 0; sh < 32; sh += 8)
            {
                const float v = Between(keys[i], keys[i + 1], frame, (float)((keys[i].value >> sh) & 0xFF),
                                        (float)((keys[i + 1].value >> sh) & 0xFF), false);
                out |= (uint32_t)std::clamp((int)(v + 0.5f), 0, 255) << sh;
            }
            return out;
        }
    return keys.back().value;
}

const GameUiTrack* GameUiAnimation::Find(int cast, GameUiTrack::Prop prop) const
{
    for (const GameUiTrack& t : tracks)
        if (t.cast == cast && t.prop == prop) return &t;
    return nullptr;
}

const GameUiAnimation* GameUiScene::Animation(std::string_view name) const
{
    for (const GameUiAnimation& a : animations)
        if (a.name == name) return &a;
    return nullptr;
}

namespace
{

void ParseNode(Csd& c, uint32_t node, GameUiProject& p, int depth)
{
    if (depth > 16) { c.bad = true; return; }
    const uint32_t sceneCount = c.U(node), sceneTable = c.U(node + 4), sceneIds = c.U(node + 8);
    const uint32_t childCount = c.U(node + 12), childTable = c.U(node + 16);
    if (sceneCount > kMaxCount || childCount > kMaxCount) { c.bad = true; return; }
    // the ID table lists the scenes by name (sorted): {name, index}
    for (uint32_t i = 0; i < sceneCount && !c.bad; i++)
    {
        const uint32_t idx = c.U(sceneIds + i * 8 + 4);
        if (idx >= sceneCount) { c.bad = true; return; }
        GameUiScene s;
        s.name = c.S(c.U(sceneIds + i * 8));
        ParseScene(c, c.U(sceneTable + idx * 4), s);
        p.scenes.push_back(std::move(s));
    }
    // child nodes are stored inline, 0x18 bytes each (none in ui_option / ui_pause)
    for (uint32_t i = 0; i < childCount && !c.bad; i++) ParseNode(c, childTable + i * 0x18, p, depth + 1);
}
}   // namespace

bool GameUi_ParseCsd(const uint8_t* data, size_t size, GameUiProject& out, std::string* error)
{
    out = {};
    if (size < 0x30 || memcmp(data, "NGIF", 4) != 0)
        return SetError(error, "not a CSD project (NGIF)"), false;
    const uint32_t chunk = BE32(data + 0x0C);
    if ((uint64_t)chunk + 0x20 > size || memcmp(data + chunk, "nCPJ", 4) != 0)
        return SetError(error, "no nCPJ chunk"), false;
    Csd c{ data + chunk, size - chunk };
    const uint32_t rootNode = c.U(0x10);
    out.name = c.S(c.U(0x14));
    ParseNode(c, rootNode, out, 0);
    if (c.bad) return SetError(error, "CSD project is damaged"), false;
    return true;
}

const GameUiCast* GameUiScene::Find(std::string_view cast) const
{
    for (const GameUiCast& k : casts)
        if (k.name == cast) return &k;
    return nullptr;
}

const GameUiScene* GameUiProject::Find(std::string_view scene) const
{
    for (const GameUiScene& s : scenes)
        if (s.name == scene) return &s;
    return nullptr;
}

// ---- Pack -----------------------------------------------------------------------------------
const GameUiPack::Project* GameUiPack::Find(std::string_view project) const
{
    for (const Project& p : projects)
        if (p.name == project) return &p;
    return nullptr;
}

bool GameUiPack::Sprite(std::string_view project, std::string_view scene, std::string_view cast,
                        GameUiSprite& out) const
{
    const Project* p = Find(project);
    const GameUiScene* s = p ? p->csd.Find(scene) : nullptr;
    if (!s) return false;
    // names repeat inside a scene: take the first cast of that name that has an image
    const GameUiCast* k = nullptr;
    for (const GameUiCast& c : s->casts)
        if (c.name == cast && c.subImage >= 0)
        {
            k = &c;
            break;
        }
    if (!k) return false;
    const GameUiSubImage& si = s->subImages[(size_t)k->subImage];
    if (si.texture >= p->textures.size()) return false;
    out.texture = si.texture;
    out.u0 = si.u0;
    out.v0 = si.v0;
    out.u1 = si.u1;
    out.v1 = si.v1;
    if (k->flags & GameUiCast::kFlipX) std::swap(out.u0, out.u1);
    if (k->flags & GameUiCast::kFlipY) std::swap(out.v0, out.v1);
    out.width = (float)k->width;
    out.height = (float)k->height;
    return true;
}

bool GameUi_LoadPack(const GameUiCpk& cpk, const std::string& arcPath, GameUiPack& out, std::string* error)
{
    out = {};
    out.arcPath = arcPath;
    std::vector<uint8_t> arc;
    if (!cpk.Read(arcPath, arc, error)) return false;
    if (!GameUi_ListU8(arc, out.files)) return SetError(error, arcPath + " is not a U8 archive"), false;
    for (const GameUiArcFile& f : out.files)
    {
        const size_t dot = f.path.rfind('.');
        if (dot == std::string::npos || Lower(f.path.substr(dot)) != ".gncp") continue;
        const std::string stem = f.path.substr(0, dot);
        GameUiPack::Project p;
        p.name = stem.substr(stem.rfind('/') + 1);
        std::string err;
        if (!GameUi_ParseCsd(arc.data() + f.offset, f.size, p.csd, &err))
            return SetError(error, f.path + ": " + err), false;
        for (const GameUiArcFile& t : out.files)
            if (Lower(t.path) == Lower(stem + ".tls"))
            {
                if (!GameUi_DecodeTpl(arc.data() + t.offset, t.size, p.textures))
                    return SetError(error, t.path + ": cannot decode the textures"), false;
                break;
            }
        out.projects.push_back(std::move(p));
    }
    if (out.projects.empty()) return SetError(error, arcPath + " has no CSD project"), false;
    return true;
}

char GameUi_LanguageSuffix(int language)
{
    switch (language)
    {
    case 0: return 'j';
    case 2: return 'g';
    case 3: return 'f';
    case 4: return 's';
    case 5: return 'i';
    default: return 'e';   // English, and Dutch (no Dutch UI on the disc)
    }
}
