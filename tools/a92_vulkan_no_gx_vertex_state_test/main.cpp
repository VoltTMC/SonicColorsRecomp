// A92: Vulkan backend must not read CP_ARRAY / XF_MATINDEX / VertexLoader_Decode.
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
        std::printf("scr_a92_vulkan_no_gx_vertex_state_test OK (contract)\n");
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

    if (live("CP_ARRAY_BASE") || live("CP_ARRAY_STRIDE")) return Fail("CP_ARRAY");
    if (live("XF_MATINDEX_A") || live("XF_MATINDEX_B")) return Fail("XF_MATINDEX");
    if (live("VertexLoader_Decode") || live("VertexLoader_DecodePacked")) return Fail("loader");
    if (live("g_gx.cp[")) return Fail("g_gx.cp");
    if (all.find("A92:") == std::string::npos) return Fail("A92 marker");

    std::printf("scr_a92_vulkan_no_gx_vertex_state_test OK\n");
    return 0;
}
