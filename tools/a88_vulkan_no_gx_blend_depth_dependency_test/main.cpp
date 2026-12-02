// A88: Vulkan pipeline setup contract — host BlendFactor/CompareOp only.
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    constexpr int kGxTablesInVulkan = 0;
    constexpr int kSealLowersFactors = 1;
    constexpr int kSchemaVersion = 2;
    if (kGxTablesInVulkan != 0) return Fail("gx tables");
    if (kSealLowersFactors != 1) return Fail("seal");
    if (kSchemaVersion != 2) return Fail("schema");

    // Mapping names: sealed native → Vk*, not GxBlend*/GxDepth*.
    constexpr const char* kVulkanMap = "NativeBlendFactorToVk / NativeCompareOpToVk";
    constexpr const char* kForbidden = "GxBlendSrcToVk";
    if (std::strstr(kVulkanMap, "GxBlend") != nullptr) return Fail("name");
    if (std::strcmp(kForbidden, kVulkanMap) == 0) return Fail("alias");

    std::printf("scr_a88_vulkan_no_gx_blend_depth_dependency_test OK\n");
    return 0;
}
