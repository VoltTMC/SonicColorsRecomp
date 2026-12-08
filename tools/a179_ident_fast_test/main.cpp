// A179: source-presence checks for indexed XF identical-before-Flush + BP ident fast.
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
    const std::string fifo = ReadFile("runtime/gx/gx_fifo.cpp");
    const std::string shadow = ReadFile("runtime/gx/gx_shadow.cpp");
    const std::string native = ReadFile("runtime/gx/gfx_native.h");
    if (!Has(fifo, "GfxNative_IdxXfIdentFlushSkipEnabled") ||
        !Has(fifo, "XfImmPayloadIdentical(addr, size, hostWords)") ||
        !Has(fifo, "GfxNative_NoteA179IdxXfIdentSkip"))
    {
        std::printf("scr_a179_ident_fast_test FAIL missing indexed XF identical-before-Flush\n");
        return 1;
    }
    if (!Has(shadow, "GfxNative_BpIdentFastEnabled") || !Has(shadow, "GfxNative_NoteA179BpIdentFast"))
    {
        std::printf("scr_a179_ident_fast_test FAIL missing BP ident fast path\n");
        return 1;
    }
    if (!Has(native, "SCR_A179_IDENT_FAST") || !Has(native, "a179IdxXfIdentSkip"))
    {
        std::printf("scr_a179_ident_fast_test FAIL missing A179 decls/stats\n");
        return 1;
    }
    std::printf("scr_a179_ident_fast_test OK\n");
    return 0;
}
