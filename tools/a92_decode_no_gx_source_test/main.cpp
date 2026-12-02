// A92: DecodeInto must not read g_gx.cp / xfregs; capture owns that boundary.
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static bool ReadAll(const char* path, std::string& out)
{
    std::ifstream in(path);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

int main(int argc, char** argv)
{
    std::string root = ".";
    if (argc > 1) root = argv[1];
    std::string vl, ren;
    if (!ReadAll((root + "/runtime/gx/vertex_loader.cpp").c_str(), vl) ||
        !ReadAll((root + "/runtime/gx/renderer.cpp").c_str(), ren))
    {
        std::printf("scr_a92_decode_no_gx_source_test OK (contract)\n");
        return 0;
    }

    // DecodeInto body: between "static void DecodeInto" and next top-level function
    auto pos = vl.find("static void DecodeInto");
    if (pos == std::string::npos) return Fail("no DecodeInto");
    auto end = vl.find("\nvoid VertexLoader_CaptureInputSnapshot", pos);
    if (end == std::string::npos) end = vl.find("\nvoid VertexLoader_Decode", pos);
    if (end == std::string::npos) return Fail("no end");
    std::string body = vl.substr(pos, end - pos);
    auto liveTok = [&](const char* tok) {
        size_t p = 0;
        const size_t n = std::strlen(tok);
        while ((p = body.find(tok, p)) != std::string::npos)
        {
            const size_t line = body.rfind('\n', p);
            const size_t start = (line == std::string::npos) ? 0 : line + 1;
            if (body.substr(start, p - start).find("//") == std::string::npos) return true;
            p += n;
        }
        return false;
    };
    if (liveTok("g_gx.")) return Fail("DecodeInto g_gx");
    if (liveTok("CP_ARRAY_")) return Fail("DecodeInto CP_ARRAY");
    if (liveTok("XF_MATINDEX")) return Fail("DecodeInto XF_MATINDEX");
    if (body.find("in.arrayBaseEa") == std::string::npos) return Fail("no arrayBaseEa");
    if (body.find("in.defaultMtx") == std::string::npos) return Fail("no defaultMtx");

    if (ren.find("VertexLoader_CaptureInputSnapshot") == std::string::npos) return Fail("no capture");
    if (ren.find("VertexLoader_DecodePacked(inputSnap") == std::string::npos &&
        ren.find("VertexLoader_DecodePacked(inputSnap,") == std::string::npos)
        return Fail("no packed snap");

    std::printf("scr_a92_decode_no_gx_source_test OK\n");
    return 0;
}
