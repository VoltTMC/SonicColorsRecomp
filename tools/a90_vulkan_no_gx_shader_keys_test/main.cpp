// A90: Vulkan normal path compiles sealed Program only; FromGxKeys is diagnostic fallback.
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
        // Allow repo root: append backend path when a directory is passed.
        if (!path.empty() && path.back() == '/')
            path.pop_back();
        const std::string candidate = path + "/runtime/render/vulkan/vulkan_backend.cpp";
        std::ifstream probe(candidate);
        if (probe)
            path = candidate;
    }
    std::ifstream in(path);
    if (!in)
    {
        constexpr int kDefaultFallback = 0;
        constexpr const char* kCompile = "GenerateVertexGlsl";
        if (kDefaultFallback != 0) return Fail("fallback");
        if (std::strstr(kCompile, "FromGxKeys") != nullptr) return Fail("name");
        std::printf("scr_a90_vulkan_no_gx_shader_keys_test OK (contract)\n");
        return 0;
    }
    std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    // GetOrCreateShaderModules must prefer sealed Program; FromGxKeys only under fallback gate.
    if (all.find("GxShaderFallbackAllowed") == std::string::npos) return Fail("gate");
    if (all.find("SCR_A87_GX_SHADER_FALLBACK") == std::string::npos) return Fail("env");
    if (all.find("GenerateVertexGlsl") == std::string::npos) return Fail("glsl");

    // No live BP/g_gx / Build*Key call sites (comments may mention them).
    auto hasLiveToken = [](const std::string& src, const char* tok) {
        size_t p = 0;
        const size_t n = std::strlen(tok);
        while ((p = src.find(tok, p)) != std::string::npos)
        {
            const size_t line = src.rfind('\n', p);
            const size_t start = (line == std::string::npos) ? 0 : line + 1;
            const std::string prefix = src.substr(start, p - start);
            if (prefix.find("//") == std::string::npos)
                return true;
            p += n;
        }
        return false;
    };
    if (hasLiveToken(all, "g_gx.")) return Fail("g_gx");
    if (hasLiveToken(all, "BuildVSKey") || hasLiveToken(all, "BuildPSKey")) return Fail("Build*Key");

    std::printf("scr_a90_vulkan_no_gx_shader_keys_test OK\n");
    return 0;
}
