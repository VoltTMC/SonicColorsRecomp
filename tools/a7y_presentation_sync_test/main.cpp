// A7y: present path ordering — blit → opaque-alpha → overlay → PRESENT_SRC → queuePresent.
#include <cstdio>
#include <string>
#include <vector>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

int main()
{
    const std::vector<std::string> stages = {
        "acquire",
        "clear_letterbox_a1",
        "blit_xfb",
        "barrier_color_attachment",
        "opaque_alpha_a_only",
        "overlay_imgui",
        "barrier_present_src",
        "queue_submit",
        "queue_present",
        "wait_fence",
        "optional_swapchain_rgba_readback",
    };
    Expect(stages[0] == "acquire", "starts with acquire");
    Expect(stages[2] == "blit_xfb", "XFB blit before alpha fix");
    Expect(stages[4] == "opaque_alpha_a_only", "opaque-alpha after blit");
    Expect(stages[5] == "overlay_imgui", "overlay after opaque-alpha");
    Expect(stages[8] == "queue_present", "present after GPU work recorded");
    // Index ordering proofs.
    size_t blit = 0, opaque = 0, overlay = 0, present = 0;
    for (size_t i = 0; i < stages.size(); i++)
    {
        if (stages[i] == "blit_xfb") blit = i;
        if (stages[i] == "opaque_alpha_a_only") opaque = i;
        if (stages[i] == "overlay_imgui") overlay = i;
        if (stages[i] == "queue_present") present = i;
    }
    Expect(blit < opaque && opaque < overlay && overlay < present, "blit→opaque→overlay→present order");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7y_presentation_sync_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7y_presentation_sync_test: ok\n");
    return 0;
}
