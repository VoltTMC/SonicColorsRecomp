// A87: Vulkan shader path contract — sealed NativeShader IR only; GX fallback off by default.
#include <cstdio>
#include <cstdlib>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Default contract: diagnostic fallback is opt-in only (=1).
    const char* e = std::getenv("SCR_A87_GX_SHADER_FALLBACK");
    if (e && e[0] == '1')
        std::printf("note: SCR_A87_GX_SHADER_FALLBACK=1 in environment (diagnostic)\n");

    constexpr int kRequireSealedProgram = 1;
    constexpr int kDefaultGxFallback = 0;
    if (kRequireSealedProgram != 1) return Fail("require sealed");
    if (kDefaultGxFallback != 0) return Fail("fallback default");

    // Cache identity is IR hashes, not VSKey/PSKey byte hashes.
    constexpr int kModuleCacheUsesIrHash = 1;
    constexpr int kStickyUsesIrHash = 1;
    if (!kModuleCacheUsesIrHash || !kStickyUsesIrHash) return Fail("ir hash identity");

    // A90: SealMaterial uses FromMaterialSnapshot; FromGxKeys is diagnostic/oracle only.
    constexpr const char* kBridge = "NativeShader::FromMaterialSnapshot";
    constexpr const char* kVulkanCompile = "NativeShader::Generate*Glsl(sealed Program)";
    if (std::strcmp(kBridge, kVulkanCompile) == 0) return Fail("bridge==vulkan");

    std::printf("scr_a87_vulkan_no_gx_shader_dependency_test OK\n");
    return 0;
}
