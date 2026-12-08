// A181: source-presence checks for immediate Vulkan Flush / DrawIndexedImmediate.
#include <cstdio>
#include <fstream>
#include <string>

static bool Has(const std::string& s, const char* needle)
{
    return s.find(needle) != std::string::npos;
}

static std::string ReadFile(const char* path)
{
    std::ifstream in(path);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

int main()
{
    const std::string native = ReadFile("runtime/gx/gfx_native.h");
    const std::string direct = ReadFile("runtime/gx/gfx_direct.cpp");
    const std::string nr = ReadFile("runtime/gx/native_render.cpp");
    const std::string vkh = ReadFile("runtime/render/vulkan/vulkan_backend.h");
    const std::string vk = ReadFile("runtime/render/vulkan/vulkan_backend.cpp");
    const std::string ren = ReadFile("runtime/gx/renderer.cpp");

    if (!Has(native, "SCR_A181_IMMEDIATE_FLUSH") || !Has(native, "a181ImmediateHit") ||
        !Has(native, "GfxNative_ImmediateFlushEnabled"))
    {
        std::printf("scr_a181_immediate_flush_test FAIL missing A181 decls/stats\n");
        return 1;
    }
    if (!Has(direct, "SCR_A181_IMMEDIATE_FLUSH") || !Has(direct, "GfxNative_NoteA181ImmediateHit"))
    {
        std::printf("scr_a181_immediate_flush_test FAIL missing A181 flag wiring\n");
        return 1;
    }
    if (!Has(vkh, "VkGx_DrawIndexedImmediate") || !Has(vk, "VkGx_DrawIndexedImmediate"))
    {
        std::printf("scr_a181_immediate_flush_test FAIL missing VkGx_DrawIndexedImmediate\n");
        return 1;
    }
    if (!Has(nr, "GfxNative_ImmediateFlushEnabled") || !Has(nr, "VkGx_DrawIndexedImmediate") ||
        !Has(nr, "thinPipeGen == s_thinIdPipeGen"))
    {
        std::printf("scr_a181_immediate_flush_test FAIL missing A181 SubmitDraw branch\n");
        return 1;
    }
    if (!Has(ren, "SCR_A181_IMMEDIATE_FLUSH") || !Has(ren, "GfxNative_ImmediateFlushEnabled"))
    {
        std::printf("scr_a181_immediate_flush_test FAIL missing FlushVulkan A181 mention\n");
        return 1;
    }
    std::printf("scr_a181_immediate_flush_test OK\n");
    return 0;
}
