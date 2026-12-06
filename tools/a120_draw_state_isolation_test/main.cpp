// A120: consecutive bulk serializations of distinct Parameters stay isolated.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_parameters.h"

#include <cstdio>
#include <cstring>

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
    NativeShader::Parameters a{};
    a.schemaVersion = 1;
    a.vertex.projection[0][0] = 1.0f;
    a.fragment.tevColors[0][0] = 1;
    NativeShader::Parameters b = a;
    b.vertex.projection[0][0] = 2.0f;
    b.fragment.tevColors[0][0] = 2;

    NativeShader::GpuVertexUbo va{}, vb{};
    NativeShader::GpuFragmentUbo fa{}, fb{};
    NativeShader::SerializeVertexInto(a.vertex, va, true);
    NativeShader::SerializeFragmentInto(a.fragment, fa, true);
    NativeShader::SerializeVertexInto(b.vertex, vb, true);
    NativeShader::SerializeFragmentInto(b.fragment, fb, true);
    Expect(std::memcmp(&va, &vb, sizeof(va)) != 0, "vs isolated");
    Expect(std::memcmp(&fa, &fb, sizeof(fa)) != 0, "ps isolated");

    // Re-serialize A into fresh slots — matches first A, not B.
    NativeShader::GpuVertexUbo va2{};
    NativeShader::SerializeVertexInto(a.vertex, va2, true);
    Expect(std::memcmp(&va, &va2, sizeof(va)) == 0, "a stable");
    Expect(std::memcmp(&vb, &va2, sizeof(va)) != 0, "a != b after rewrite");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a120_draw_state_isolation_test OK\n");
    return 0;
}
