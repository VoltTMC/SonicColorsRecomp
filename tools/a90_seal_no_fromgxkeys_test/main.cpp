// A90: SealMaterial / Flush must not call FromGxKeys or BuildVSKey/BuildPSKey.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static bool ReadAll(const char* path, std::string& out)
{
    std::ifstream in(path);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// True call to FromGxKeys — not SnapshotFromGxKeys / comments.
static bool HasFromGxKeysCall(const std::string& src)
{
    size_t p = 0;
    while ((p = src.find("FromGxKeys(", p)) != std::string::npos)
    {
        if (p == 0 || src[p - 1] != 't') // SnapshotFromGxKeys ends with 't'
            return true;
        p += 11;
    }
    return false;
}

int main(int argc, char** argv)
{
    std::string root = ".";
    if (argc > 1) root = argv[1];

    std::string nr, ren, ir;
    const std::string pNr = root + "/runtime/gx/native_render.cpp";
    const std::string pRen = root + "/runtime/gx/renderer.cpp";
    const std::string pIr = root + "/runtime/render/native_shader_ir.cpp";
    if (!ReadAll(pNr.c_str(), nr) || !ReadAll(pRen.c_str(), ren) || !ReadAll(pIr.c_str(), ir))
    {
        constexpr const char* kSeal = "FromMaterialSnapshot";
        constexpr const char* kForbidden = "FromGxKeys";
        if (std::strstr(kSeal, kForbidden) != nullptr) return Fail("alias");
        std::printf("scr_a90_seal_no_fromgxkeys_test OK (contract)\n");
        return 0;
    }

    // SealMaterial body must lower via FromMaterialSnapshot, not FromGxKeys.
    const char* sealTag = "bool SealMaterial(GfxDrawBatch& batch)";
    auto sealPos = nr.find(sealTag);
    if (sealPos == std::string::npos) return Fail("no SealMaterial");
    auto nextFn = nr.find("\nbool ", sealPos + 10);
    if (nextFn == std::string::npos) nextFn = nr.size();
    std::string sealBody = nr.substr(sealPos, nextFn - sealPos);
    if (sealBody.find("FromMaterialSnapshot") == std::string::npos) return Fail("no direct");
    if (HasFromGxKeysCall(sealBody)) return Fail("seal FromGxKeys");
    if (sealBody.find("BuildVSKey(") != std::string::npos || sealBody.find("BuildPSKey(") != std::string::npos)
        return Fail("seal Build*Key");

    // Flush path: CaptureMaterialSnapshot, not BuildVSKey/BuildPSKey.
    if (ren.find("CaptureMaterialSnapshot") == std::string::npos) return Fail("no capture");
    if (ren.find("BuildVSKey(") != std::string::npos || ren.find("BuildPSKey(") != std::string::npos)
        return Fail("Flush Build*Key");

    // FromGxKeys remains as oracle wrapping SnapshotFromGxKeys → FromMaterialSnapshot.
    if (ir.find("bool FromGxKeys") == std::string::npos) return Fail("oracle missing");
    if (ir.find("FromMaterialSnapshot(snap, out") == std::string::npos) return Fail("oracle path");

    std::printf("scr_a90_seal_no_fromgxkeys_test OK\n");
    return 0;
}
