// Liquid Glass shader check (Windows, or Wine): the HLSL compiles for feature level 10 (vs_4_0 / ps_4_0) with the
// system's d3dcompiler, and the pass refuses to run without a device. Build:
//   x86_64-w64-mingw32-g++-posix -std=c++17 -Ithird_party/imgui tests/test_liquidglass.cpp src/liquidglass.cpp -o build/test_liquidglass.exe -static -ld3dcompiler_47
#include "../src/liquidglass.h"
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { ++fails; printf("FAIL: %s\n", msg); } } while (0)

static bool compiles(const char* entry, const char* target) {
    const char* src = lg::shaderSource();
    ID3DBlob *code = nullptr, *err = nullptr;
    HRESULT hr = D3DCompile(src, strlen(src), "liquidglass", nullptr, nullptr, entry, target, 0, 0, &code, &err);
    if (err) {
        printf("%s\n", (const char*)err->GetBufferPointer());
        err->Release();
    }
    if (code) code->Release();
    return SUCCEEDED(hr);
}

int main() {
    CHECK(compiles("vsMain", "vs_4_0"), "vertex shader compiles (vs_4_0)");
    CHECK(compiles("psMain", "ps_4_0"), "pixel shader compiles (ps_4_0)");
    CHECK(compiles("psClear", "ps_4_0"), "see-through pixel shader compiles (ps_4_0)");
    CHECK(!lg::init(nullptr, nullptr) && !lg::ready(), "no device: no glass pass (the UI falls back)");
    lg::setBackbuffer(nullptr);
    lg::shutdown();
    lg::shutdown();  // twice is harmless
    lg::beginFrame();
    lg::Shape s;
    CHECK(lg::add(s) == 0 && lg::add(s) == 1 && lg::count() == 2 && lg::get(1) && !lg::get(2) && !lg::get(-1), "shape list");
    lg::beginFrame();
    CHECK(lg::count() == 0, "shapes are per frame");
    lg::drawCallback(nullptr, nullptr);  // not ready: does nothing
    if (fails) printf("%d FAILED\n", fails);
    else printf("liquid glass tests: ALL PASSED\n");
    return fails ? 1 : 0;
}
