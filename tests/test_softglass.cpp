// The CPU glass of the tray menu and the on-screen popup (src/softglass.h).
//   g++ -std=c++17 -Wall tests/test_softglass.cpp -o build/test_softglass && ./build/test_softglass
#include "../src/softglass.h"
#include <cstdio>
#include <cstdlib>

static int fails = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); ++fails; } } while (0)

using softglass::Image;
using softglass::Shape;

static std::vector<uint32_t> canvas(int w, int h, uint32_t c) { return std::vector<uint32_t>((size_t)w * h, c); }
static bool premultiplied(const std::vector<uint32_t>& v) {
    for (uint32_t p : v) {
        uint32_t a = p >> 24;
        if ((p & 255) > a || ((p >> 8) & 255) > a || ((p >> 16) & 255) > a) return false;
    }
    return true;
}

int main() {
    std::vector<uint32_t> tmp;
    {  // a solid knob: white inside, nothing outside
        auto v = canvas(60, 40, 0xFF101010);
        Shape s;
        s.x0 = 10, s.y0 = 10, s.x1 = 50, s.y1 = 30, s.radius = 10, s.fill = 1;
        softglass::draw({v.data(), 60, 40}, s, tmp);
        CHECK(v[20 * 60 + 30] == 0xFFFFFFFF);
        CHECK(v[2 * 60 + 30] == 0xFF101010 && v[20 * 60 + 3] == 0xFF101010);
        CHECK(v[10 * 60 + 10] == 0xFF101010);  // the corner is round
    }
    {  // an empty shape with only an edge line leaves the middle alone and is brighter on the lit side
        auto v = canvas(200, 120, 0xFF000000);
        Shape s;
        s.x0 = 10, s.y0 = 10, s.x1 = 190, s.y1 = 110, s.radius = 20;
        s.top = 0.66f, s.bottom = 0.42f, s.rim = 0.09f, s.line = 1.1f;
        softglass::draw({v.data(), 200, 120}, s, tmp);
        CHECK(v[60 * 200 + 100] == 0xFF000000);
        uint32_t top = v[11 * 200 + 100] & 255, bot = v[108 * 200 + 100] & 255, right = v[60 * 200 + 188] & 255;
        CHECK(top > bot && bot > right && right > 0);
    }
    {  // a clear drop with no bend shows exactly what was there; with one, the edge pulls the inside outwards
        auto v = canvas(80, 40, 0xFF000000);
        for (int y = 0; y < 40; ++y)
            for (int x = 38; x < 42; ++x) v[y * 80 + x] = 0xFFFFFFFF;
        auto before = v;
        Shape s;
        s.x0 = 20, s.y0 = 5, s.x1 = 60, s.y1 = 35, s.radius = 15;
        softglass::draw({v.data(), 80, 40}, s, tmp);
        CHECK(v == before);
        s.zoom = 1.5f;
        softglass::draw({v.data(), 80, 40}, s, tmp);
        CHECK((v[20 * 80 + 37] & 255) > 200);  // the bar got wider
        CHECK(v[1 * 80 + 37] == 0xFF000000);
    }
    {  // over transparent pixels, shapes hanging over the edges, any numbers: colours never exceed alpha
        srand(7);
        auto v = canvas(64, 48, 0);
        auto f = [](float lo, float hi) { return lo + (hi - lo) * (rand() % 1000) / 999.f; };
        for (int i = 0; i < 3000; ++i) {
            Shape s;
            s.x0 = f(-40, 60), s.y0 = f(-40, 50), s.x1 = s.x0 + f(0, 90), s.y1 = s.y0 + f(0, 70), s.radius = f(0, 60);
            s.fill = f(0, 1.2f), s.shade = f(0, 1), s.zoom = f(0.8f, 1.6f), s.refract = f(0, 20), s.bezel = f(0, 20);
            s.top = f(0, 1), s.bottom = f(0, 1), s.rim = f(0, 0.5f), s.line = f(0, 3), s.lift = f(0, 0.2f);
            s.shadow = f(0, 0.5f), s.shadowR = f(0.5f, 12), s.alpha = f(0, 1);
            softglass::draw({v.data(), 64, 48}, s, tmp);
        }
        CHECK(premultiplied(v));
    }
    printf(fails ? "%d checks FAILED\n" : "ALL PASSED\n", fails);
    return fails != 0;
}
