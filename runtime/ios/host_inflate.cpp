#include "host_inflate.h"

#include <algorithm>
#include <zlib.h>

bool HostInflate(const uint8_t* in, size_t inLen, std::vector<uint8_t>& out, size_t maxOut)
{
    out.clear();
    if (!in || !inLen) return true;
    z_stream zs{};
    if (inflateInit(&zs) != Z_OK) return false;
    zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(in));
    zs.avail_in = (uInt)std::min(inLen, (size_t)0xffffffffu);

    out.resize(std::min(maxOut, std::max(inLen * 2, (size_t)256)));
    size_t total = 0;
    int rc;
    do
    {
        if (total >= maxOut)
        {
            inflateEnd(&zs);
            out.clear();
            return false;
        }
        if (total >= out.size())
        {
            const size_t want = std::min(maxOut, out.size() * 2 + 256);
            if (want <= out.size())
            {
                inflateEnd(&zs);
                out.clear();
                return false;
            }
            out.resize(want);
        }
        zs.next_out = reinterpret_cast<Bytef*>(out.data() + total);
        zs.avail_out = (uInt)(out.size() - total);
        rc = inflate(&zs, Z_NO_FLUSH);
        total = out.size() - zs.avail_out;
        if (rc == Z_STREAM_END) break;
        if (rc != Z_OK)
        {
            inflateEnd(&zs);
            out.clear();
            return false;
        }
    } while (zs.avail_in > 0 || zs.avail_out == 0);

    inflateEnd(&zs);
    out.resize(total);
    return rc == Z_STREAM_END;
}

bool HostDeflate(const uint8_t* in, size_t inLen, std::vector<uint8_t>& out, int level)
{
    out.clear();
    if (level < 1) level = 1;
    if (level > 9) level = 9;
    z_stream zs{};
    if (deflateInit(&zs, level) != Z_OK) return false;
    static const uint8_t kEmpty = 0;
    zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(in ? in : &kEmpty));
    zs.avail_in = (uInt)std::min(inLen, (size_t)0xffffffffu);
    const uLong bound = deflateBound(&zs, (uLong)inLen);
    out.resize(bound ? bound : 64);
    zs.next_out = reinterpret_cast<Bytef*>(out.data());
    zs.avail_out = (uInt)out.size();
    const int rc = deflate(&zs, Z_FINISH);
    const uLong produced = zs.total_out;
    deflateEnd(&zs);
    if (rc != Z_STREAM_END)
    {
        out.clear();
        return false;
    }
    out.resize(produced);
    return true;
}
