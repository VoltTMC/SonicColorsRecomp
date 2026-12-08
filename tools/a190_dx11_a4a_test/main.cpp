#include <cstdio>
#include <fstream>
#include <string>

static bool Has(const std::string& s, const char* n) { return s.find(n) != std::string::npos; }

int main()
{
    std::ifstream imm("runtime/render/gx_immediate_draw.h");
    std::string h((std::istreambuf_iterator<char>(imm)), std::istreambuf_iterator<char>());
    std::ifstream ren("runtime/gx/renderer.cpp");
    std::string r((std::istreambuf_iterator<char>(ren)), std::istreambuf_iterator<char>());
    std::ifstream compat("runtime/gx/vk/vk_gx_compat.cpp");
    std::string c((std::istreambuf_iterator<char>(compat)), std::istreambuf_iterator<char>());
    if (!Has(h, "struct GxImmediateDraw") || !Has(h, "VkGx_DrawIndexedA4A"))
    {
        std::printf("scr_a190_dx11_a4a_test FAIL POD/API\n");
        return 1;
    }
    if (!Has(r, "VkGx_DrawIndexedA4A") || Has(r, "NativeRender_SubmitDraw(batch"))
    {
        std::printf("scr_a190_dx11_a4a_test FAIL Flush must call A4A only\n");
        return 1;
    }
    if (!Has(c, "VkGx_DrawIndexedA4A") || !Has(c, "FromMaterialSnapshot"))
    {
        std::printf("scr_a190_dx11_a4a_test FAIL A4A impl\n");
        return 1;
    }
    std::printf("scr_a190_dx11_a4a_test OK\n");
    return 0;
}
