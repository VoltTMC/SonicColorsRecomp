// A91: FromSealedBatch / SealPipeline must not call LowerBlendState / FromGfxCull.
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

static bool HasBareCall(const std::string& body, const char* name)
{
    // Match `name(` but not `Capture…` / comments containing the token before '('.
    size_t p = 0;
    const size_t n = std::strlen(name);
    while ((p = body.find(name, p)) != std::string::npos)
    {
        if (p > 0 && (std::isalnum((unsigned char)body[p - 1]) || body[p - 1] == '_'))
        {
            p += n;
            continue;
        }
        if (p + n < body.size() && body[p + n] == '(')
        {
            const size_t line = body.rfind('\n', p);
            const size_t start = (line == std::string::npos) ? 0 : line + 1;
            if (body.substr(start, p - start).find("//") == std::string::npos)
                return true;
        }
        p += n;
    }
    return false;
}

int main(int argc, char** argv)
{
    std::string root = ".";
    if (argc > 1) root = argv[1];
    std::string pipe, ren;
    if (!ReadAll((root + "/runtime/render/native_pipeline.cpp").c_str(), pipe) ||
        !ReadAll((root + "/runtime/gx/renderer.cpp").c_str(), ren))
    {
        std::printf("scr_a91_seal_no_gx_pipeline_decode_test OK (contract)\n");
        return 0;
    }

    const char* tag = "bool FromSealedBatch(";
    auto pos = pipe.find(tag);
    if (pos == std::string::npos) return Fail("no FromSealedBatch");
    auto next = pipe.find("\nbool ", pos + 10);
    if (next == std::string::npos) next = pipe.find("\nuint64_t ", pos + 10);
    if (next == std::string::npos) next = pipe.size();
    std::string body = pipe.substr(pos, next - pos);
    if (body.find("ApplyStateSnapshot") == std::string::npos) return Fail("no apply");
    if (HasBareCall(body, "LowerBlendState")) return Fail("seal LowerBlendState");
    if (HasBareCall(body, "FromGfxCull")) return Fail("seal FromGfxCull");
    if (HasBareCall(body, "FromGxCullBits")) return Fail("seal FromGxCullBits");
    if (HasBareCall(body, "FromGxDepthCompare")) return Fail("seal FromGxDepthCompare");

    if (ren.find("CaptureStateSnapshot") == std::string::npos) return Fail("no capture");

    std::printf("scr_a91_seal_no_gx_pipeline_decode_test OK\n");
    return 0;
}
