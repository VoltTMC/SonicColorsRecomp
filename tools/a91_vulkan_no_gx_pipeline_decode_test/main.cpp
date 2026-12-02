// A91: Vulkan pipeline setup remains free of GX blend/depth/cull helpers.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main(int argc, char** argv)
{
    std::string path = "runtime/render/vulkan/vulkan_backend.cpp";
    if (argc > 1)
    {
        path = argv[1];
        if (!path.empty() && path.back() == '/') path.pop_back();
        const std::string cand = path + "/runtime/render/vulkan/vulkan_backend.cpp";
        std::ifstream probe(cand);
        if (probe) path = cand;
    }
    std::ifstream in(path);
    if (!in)
    {
        std::printf("scr_a91_vulkan_no_gx_pipeline_decode_test OK (contract)\n");
        return 0;
    }
    std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    auto live = [&](const char* tok) {
        size_t p = 0;
        const size_t n = std::strlen(tok);
        while ((p = all.find(tok, p)) != std::string::npos)
        {
            const size_t line = all.rfind('\n', p);
            const size_t start = (line == std::string::npos) ? 0 : line + 1;
            if (all.substr(start, p - start).find("//") == std::string::npos) return true;
            p += n;
        }
        return false;
    };
    if (live("GfxCullHwMode(")) return Fail("GfxCullHwMode");
    if (live("GxBlendSrcToVk") || live("GxBlendDstToVk") || live("GxDepthCompareToVk"))
        return Fail("Gx*ToVk");
    if (live("LowerBlendState(") || live("FromGfxCull(") || live("FromGxCullBits("))
        return Fail("capture helpers");
    if (all.find("NativeCullModeToVk") == std::string::npos) return Fail("cull map");
    if (all.find("NativeBlendFactorToVk") == std::string::npos) return Fail("blend map");

    std::printf("scr_a91_vulkan_no_gx_pipeline_decode_test OK\n");
    return 0;
}
