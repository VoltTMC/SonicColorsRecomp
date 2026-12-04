#include "../../runtime/render/native_bp.h"
#include <cstdio>
#include <string>

GXState g_gx;

void Log_Write(int, const std::string&) {}

static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    using NativeBP::RegRole;
    if (NativeBP::Classify(0x41) != RegRole::Persistent) return Fail("0x41 persistent");
    if (NativeBP::Classify(0x52) != RegRole::SideEffect) return Fail("0x52 side-effect");
    if (NativeBP::Classify(0x66) != RegRole::SideEffect) return Fail("0x66 side-effect");
    if (NativeBP::Classify(0xE0) != RegRole::Mixed) return Fail("0xE0 mixed");
    if (NativeBP::Classify(0x4F) != RegRole::None) return Fail("0x4F none");
    std::printf("scr_a103_bp_role_classification_test OK\n");
    return 0;
}
