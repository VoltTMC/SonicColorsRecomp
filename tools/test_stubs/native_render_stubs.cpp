// Stubs for the native-render unit tests (scr_a7*_test). They link native_render.cpp but not
// gfx_direct.cpp (GfxNative flags and stats) or the Vulkan backend. The flags follow the game:
// SCR_A181_IMMEDIATE_FLUSH, SCR_A183_PIPE_THIN_REFRESH and SCR_A187_GX_IMMEDIATE are on unless
// set to 0. Tests built with SCR_TEST_SEALED_SUBMIT check the sealed SubmitDraw contract, which
// the game no longer takes (A190 forces the immediate path on): A181 and A187 default off there.
#include <cstdlib>
#include <string>

struct NativeDrawPacket;

#ifdef SCR_TEST_SEALED_SUBMIT
static constexpr bool kImmediateDefault = false;
#else
static constexpr bool kImmediateDefault = true;
#endif

static bool FlagOn(const char* name, bool def = true)
{
    const char* e = std::getenv(name);
    if (!e || !e[0]) return def;
    return e[0] != '0';
}

bool GfxNative_ImmediateFlushEnabled() { return FlagOn("SCR_A181_IMMEDIATE_FLUSH", kImmediateDefault); }
void GfxNative_NoteA181ImmediateHit() {}
void GfxNative_NoteA181ImmediateMiss() {}
bool GfxNative_PipeThinRefreshEnabled() { return FlagOn("SCR_A183_PIPE_THIN_REFRESH"); }
void GfxNative_NoteA183PipeThinRefresh() {}
bool GfxNative_GxImmediateEnabled() { return FlagOn("SCR_A187_GX_IMMEDIATE", kImmediateDefault); }
void GfxNative_NoteA187LiveDraw() {}
bool VkGx_DrawIndexedImmediate(const NativeDrawPacket&, std::string&) { return true; }
