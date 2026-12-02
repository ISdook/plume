#define IMGUI_DEFINE_MATH_OPERATORS
#include "art.h"
#include "config.h"
#include <algorithm>
#include <cmath>

namespace art {

static ImU32 C(uint32_t rgb, int a = 255) { return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, a); }
static uint32_t mix(uint32_t a, uint32_t b, float t) {
    auto ch = [&](int sh) { return (uint32_t)std::lround(((a >> sh) & 255) * (1 - t) + ((b >> sh) & 255) * t) << sh; };
    return ch(16) | ch(8) | ch(0);
}
enum : uint32_t {
    BODY = 0x171A26, BODY_HI = 0x1E2232, EDGE = 0x3A4160, PART = 0x2B3150, PART_HOT = 0x4A5384,
    TEXT = 0xE8EAF2, KEYCAP = 0x222636, KEYCAP_HI = 0x2A2F42,
};
// follow the app theme: the accent, and the labels drawn next to (not on) the devices
static uint32_t ACCENT = 0x7C5CFF, MUTED = 0x8A91A6, DIM = 0x5C6378;
void setTheme(uint32_t accent, uint32_t muted, uint32_t dim, bool) {
    ACCENT = accent, MUTED = muted, DIM = dim;
}
static const float PI = 3.14159265f;

// ---------------------------------------------------------------- mice
namespace {
enum PartType { P_RECT, P_CIRCLE, P_UNDER, P_TILT_L, P_TILT_R, P_THUMBWHEEL };
struct Part {
    int id;
    PartType type;
    float x, y, w, h;  // centre and size in body units (height 1)
    bool always;       // drawn even if the mouse didn't report it (left alone otherwise)
};
struct Shape {
    float a = 0.30f;      // half width
    float taper = 0.08f;  // wider at the back
    float thumb = 0;      // left side bulge (thumb rest)
    float thumbAt = 0.3f; // where along the body (-1 front .. 1 back)
    float rightBulge = 0;
    float split = 0.33f;  // left / right click split (0 front .. 1 back)
    std::vector<Part> parts;
    std::vector<ImVec2> custom;  // hand-drawn outline (smoothed), used instead of the formula
};

Shape shapeFor(const std::string& f) {
    Shape s;
    const int S = BTN_SLOT_BASE;
    Part wheel{BTN_MIDDLE, P_RECT, 0.5f, 0.17f, 0.075f, 0.15f, true};
    Part fwd{BTN_FORWARD, P_RECT, 0.215f, 0.36f, 0.05f, 0.11f, true};
    Part back{BTN_BACK, P_RECT, 0.205f, 0.49f, 0.05f, 0.11f, true};
    Part dpiTop{BTN_DPI, P_RECT, 0.5f, 0.30f, 0.065f, 0.045f, false};
    if (f == "pro") {
        s.parts = {wheel, fwd, back, {BTN_DPI, P_UNDER, 0.5f, 0.72f, 0.075f, 0.075f, false}};
    } else if (f == "g305" || f == "g203" || f == "generic" || f == "vertical" || f == "trackball" || f == "g604" || f == "g600") {
        if (f == "g203") s.a = 0.29f, s.taper = 0.05f;
        s.parts = {wheel, fwd, back, dpiTop};
    } else if (f == "g703") {
        s.a = 0.31f, s.taper = 0.12f, s.thumb = 0.05f, s.thumbAt = 0.25f;
        fwd.x = 0.195f, back.x = 0.185f;
        s.parts = {wheel, fwd, back, dpiTop};
    } else if (f == "g903") {
        s.parts = {wheel, fwd, back,
                   {S + 6, P_RECT, 0.785f, 0.36f, 0.05f, 0.11f, false},   // right side forward
                   {S + 5, P_RECT, 0.795f, 0.49f, 0.05f, 0.11f, false},   // right side back
                   {S + 8, P_RECT, 0.5f, 0.295f, 0.06f, 0.04f, false},    // DPI up
                   {S + 7, P_RECT, 0.5f, 0.345f, 0.06f, 0.04f, false},    // DPI down
                   {S + 9, P_TILT_L, 0.415f, 0.17f, 0.04f, 0.07f, false},
                   {S + 10, P_TILT_R, 0.585f, 0.17f, 0.04f, 0.07f, false}};
    } else if (f == "g502") {
        s.split = 0.36f;
        s.custom = {{0.50f, 0.00f}, {0.62f, 0.01f}, {0.71f, 0.05f}, {0.76f, 0.14f}, {0.78f, 0.30f}, {0.79f, 0.48f}, {0.79f, 0.66f},
                    {0.76f, 0.82f}, {0.69f, 0.94f}, {0.58f, 1.00f}, {0.45f, 1.00f}, {0.34f, 0.96f}, {0.26f, 0.88f}, {0.16f, 0.83f},
                    {0.07f, 0.78f}, {0.04f, 0.70f}, {0.07f, 0.61f}, {0.14f, 0.56f}, {0.20f, 0.50f}, {0.22f, 0.38f}, {0.23f, 0.22f},
                    {0.26f, 0.10f}, {0.33f, 0.03f}, {0.42f, 0.00f}};
        s.parts = {{BTN_MIDDLE, P_RECT, 0.53f, 0.15f, 0.07f, 0.14f, true},
                   {S + 6, P_TILT_L, 0.445f, 0.15f, 0.04f, 0.07f, false},
                   {S + 7, P_TILT_R, 0.615f, 0.15f, 0.04f, 0.07f, false},
                   {S + 8, P_RECT, 0.53f, 0.29f, 0.06f, 0.05f, false},     // G9 behind the wheel
                   {S + 9, P_RECT, 0.315f, 0.09f, 0.05f, 0.07f, false},    // G8
                   {S + 10, P_RECT, 0.30f, 0.18f, 0.05f, 0.07f, false},    // G7
                   {BTN_FORWARD, P_RECT, 0.245f, 0.33f, 0.045f, 0.085f, true},  // G5
                   {BTN_BACK, P_RECT, 0.24f, 0.43f, 0.045f, 0.085f, true},      // G4
                   {S + 4, P_CIRCLE, 0.135f, 0.62f, 0.065f, 0.065f, false}};    // G6 sniper on the thumb rest
    } else if (f == "mxmaster") {
        s.a = 0.32f, s.taper = 0.12f, s.thumb = 0.19f, s.thumbAt = 0.35f;
        s.parts = {{BTN_MIDDLE, P_RECT, 0.5f, 0.16f, 0.085f, 0.16f, true},
                   {BTN_CID_BASE + 0xC4, P_RECT, 0.5f, 0.31f, 0.06f, 0.045f, false},  // wheel mode
                   {-1, P_THUMBWHEEL, 0.17f, 0.42f, 0.10f, 0.035f, true},
                   {BTN_FORWARD, P_RECT, 0.165f, 0.50f, 0.045f, 0.06f, true},
                   {BTN_BACK, P_RECT, 0.165f, 0.575f, 0.045f, 0.06f, true},
                   {BTN_CID_BASE + 0xC3, P_RECT, 0.085f, 0.70f, 0.07f, 0.11f, false}};  // gesture button
    } else if (f == "mxanywhere") {
        s.a = 0.27f, s.taper = 0.06f;
        s.parts = {wheel, {BTN_CID_BASE + 0xC4, P_RECT, 0.5f, 0.30f, 0.06f, 0.045f, false}, fwd, back};
    } else {
        s.parts = {wheel, fwd, back, dpiTop};
    }
    return s;
}

std::vector<ImVec2> outline(const Shape& sh, ImVec2 o, float sc) {
    std::vector<ImVec2> pts;
    if (!sh.custom.empty()) {  // Catmull-Rom through the hand-drawn points
        const auto& c = sh.custom;
        int n = (int)c.size();
        for (int i = 0; i < n; ++i) {
            ImVec2 p0 = c[(i + n - 1) % n], p1 = c[i], p2 = c[(i + 1) % n], p3 = c[(i + 2) % n];
            for (int k = 0; k < 8; ++k) {
                float t = k / 8.f, t2 = t * t, t3 = t2 * t;
                float x = 0.5f * ((2 * p1.x) + (-p0.x + p2.x) * t + (2 * p0.x - 5 * p1.x + 4 * p2.x - p3.x) * t2 + (-p0.x + 3 * p1.x - 3 * p2.x + p3.x) * t3);
                float y = 0.5f * ((2 * p1.y) + (-p0.y + p2.y) * t + (2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y) * t2 + (-p0.y + 3 * p1.y - 3 * p2.y + p3.y) * t3);
                pts.push_back(ImVec2(o.x + x * sc, o.y + y * sc));
            }
        }
        return pts;
    }
    const int N = 160;
    for (int i = 0; i < N; ++i) {
        float t = i / (float)N * 2 * PI;
        float c = cosf(t), sn = sinf(t);  // sn: -1 front .. 1 back
        float hw = sh.a * (1 + sh.taper * sn);
        float x = 0.5f + hw * c, y = 0.5f + 0.5f * sn;
        if (c < 0 && sh.thumb > 0) x -= sh.thumb * expf(-((sn - sh.thumbAt) * (sn - sh.thumbAt)) / 0.10f) * (-c);
        if (c > 0 && sh.rightBulge > 0) x += sh.rightBulge * expf(-((sn - 0.3f) * (sn - 0.3f)) / 0.12f) * c;
        pts.push_back(ImVec2(o.x + x * sc, o.y + y * sc));
    }
    return pts;
}

float edgeAt(const std::vector<ImVec2>& pts, float y, bool left) {
    float best = left ? 1e9f : -1e9f;
    for (size_t i = 0; i < pts.size(); ++i) {
        ImVec2 a = pts[i], b = pts[(i + 1) % pts.size()];
        if ((a.y - y) * (b.y - y) > 0) continue;
        float t = (b.y == a.y) ? 0 : (y - a.y) / (b.y - a.y);
        float x = a.x + (b.x - a.x) * t;
        best = left ? std::min(best, x) : std::max(best, x);
    }
    return best;
}
}  // namespace

float edgeX(const std::vector<ImVec2>& pts, float y, bool left) { return edgeAt(pts, y, left); }

int mouse(ImDrawList* dl, ImVec2 p0, ImVec2 size, const std::string& family, const std::vector<int>& have, int sel, float s,
          std::vector<Spot>* spots, bool interactive, std::vector<ImVec2>* outlineOut) {
    Shape sh = shapeFor(family);
    float sc = std::min(size.x / 0.86f, size.y / 1.02f);
    ImVec2 o(p0.x + (size.x - sc) / 2, p0.y + (size.y - sc) / 2);
    auto P = [&](float x, float y) { return ImVec2(o.x + x * sc, o.y + y * sc); };
    std::vector<ImVec2> pts = outline(sh, o, sc);
    if (outlineOut) *outlineOut = pts;

    // shadow, body, top shading, outline
    std::vector<ImVec2> shadow = pts;
    for (auto& p : shadow) p += ImVec2(0, 6 * s);
    dl->AddConcavePolyFilled(shadow.data(), (int)shadow.size(), IM_COL32(0, 0, 0, 70));
    dl->AddConcavePolyFilled(pts.data(), (int)pts.size(), C(BODY));
    ImVec2 cen = P(0.5f, 0.42f);
    std::vector<ImVec2> inner = pts;
    for (auto& p : inner) p = cen + (p - cen) * 0.93f - ImVec2(0, 4 * s);
    dl->AddConcavePolyFilled(inner.data(), (int)inner.size(), C(BODY_HI));
    for (int i = 0; i < 5; ++i)
        dl->AddCircleFilled(P(0.44f, 0.22f), sc * (0.17f - i * 0.03f), C(0xFFFFFF, 4), 40);
    dl->AddPolyline(pts.data(), (int)pts.size(), C(EDGE), ImDrawFlags_Closed, 2 * s);

    // left / right click split
    float ys = o.y + sh.split * sc;
    float lx = edgeAt(pts, ys, true), rx = edgeAt(pts, ys, false);
    dl->AddBezierQuadratic(ImVec2(lx + 3 * s, ys), ImVec2((lx + rx) / 2, ys + 0.05f * sc), ImVec2(rx - 3 * s, ys), C(EDGE), 1.6f * s);
    dl->AddLine(P(0.5f + (family == "g502" ? 0.03f : 0), 0.005f), P(0.5f + (family == "g502" ? 0.03f : 0), sh.split + 0.03f), C(EDGE), 1.6f * s);

    ImVec2 mp = ImGui::GetIO().MousePos;
    int hover = -1;
    auto exists = [&](int id) { return std::find(have.begin(), have.end(), id) != have.end(); };
    for (auto& pt : sh.parts) {
        if (pt.id >= 0 && !pt.always && !exists(pt.id)) continue;
        ImVec2 c = P(pt.x, pt.y);
        ImVec2 half(pt.w * sc / 2, pt.h * sc / 2);
        ImVec2 a = c - half, b = c + half;
        bool hot = interactive && pt.id >= 0 && mp.x >= a.x - 4 * s && mp.x <= b.x + 4 * s && mp.y >= a.y - 4 * s && mp.y <= b.y + 4 * s;
        if (hot) hover = pt.id;
        uint32_t col = pt.id == sel ? ACCENT : hot ? PART_HOT : PART;
        switch (pt.type) {
            case P_RECT:
                dl->AddRectFilled(a, b, C(col), std::min(half.x, half.y) * 0.7f);
                if (pt.id == BTN_MIDDLE)
                    for (int i = 1; i < 6; ++i) {
                        float yy = a.y + (b.y - a.y) * i / 6;
                        dl->AddLine(ImVec2(a.x + 3 * s, yy), ImVec2(b.x - 3 * s, yy), IM_COL32(0, 0, 0, 70), 1 * s);
                    }
                break;
            case P_CIRCLE:
                dl->AddCircleFilled(c, half.x, C(pt.id == sel ? ACCENT : hot ? PART_HOT : 0x5B2A3A), 28);
                dl->AddCircle(c, half.x, C(EDGE), 28, 1.2f * s);
                break;
            case P_UNDER: {
                for (int i = 0; i < 16; i += 2) {
                    dl->PathArcTo(c, half.x, i / 16.f * 2 * PI, (i + 1) / 16.f * 2 * PI, 6);
                    dl->PathStroke(C(pt.id == sel ? ACCENT : hot ? PART_HOT : EDGE), 0, 2 * s);
                }
                if (pt.id == sel) dl->AddCircleFilled(c, half.x - 3 * s, C(ACCENT, 60), 24);
                ImFont* f = ImGui::GetFont();
                float fs = std::max(10.f * s, ImGui::GetFontSize() * 0.8f);
                ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0, "DPI");
                dl->AddText(f, fs, c - ts / 2, C(TEXT), "DPI");
                ImVec2 t2 = f->CalcTextSizeA(fs, 1e9f, 0, "underneath");
                dl->AddText(f, fs, ImVec2(c.x - t2.x / 2, b.y + 4 * s), C(DIM), "underneath");
                break;
            }
            case P_TILT_L:
            case P_TILT_R: {
                float d = pt.type == P_TILT_L ? -1.f : 1.f;
                dl->AddTriangleFilled(ImVec2(c.x + d * half.x, c.y), ImVec2(c.x - d * half.x, c.y - half.y * 0.8f),
                                      ImVec2(c.x - d * half.x, c.y + half.y * 0.8f), C(col));
                break;
            }
            case P_THUMBWHEEL:
                dl->AddRectFilled(a, b, C(0x262B40), half.y);
                for (int i = 1; i < 8; ++i) {
                    float xx = a.x + (b.x - a.x) * i / 8;
                    dl->AddLine(ImVec2(xx, a.y + 2 * s), ImVec2(xx, b.y - 2 * s), IM_COL32(0, 0, 0, 80), 1 * s);
                }
                break;
        }
        if (spots && pt.id >= 0) spots->push_back({pt.id, c, a, b, pt.type == P_CIRCLE || pt.type == P_UNDER});
    }
    return hover;
}

// ---------------------------------------------------------------- keyboards
namespace {
struct K {
    float w;      // width in key units (negative = gap)
    int light;    // key light id
    const char* label;
    float h = 1;  // height in units (2 for numpad + / enter)
};
// ANSI rows (main block), nav cluster and numpad, in key units
const std::vector<std::vector<K>> kMain = {
    {{1, 38, "Esc"}, {-1, 0, ""}, {1, 55, "F1"}, {1, 56, "F2"}, {1, 57, "F3"}, {1, 58, "F4"}, {-0.5f, 0, ""}, {1, 59, "F5"},
     {1, 60, "F6"}, {1, 61, "F7"}, {1, 62, "F8"}, {-0.5f, 0, ""}, {1, 63, "F9"}, {1, 64, "F10"}, {1, 65, "F11"}, {1, 66, "F12"}},
    {{1, 50, "`"}, {1, 27, "1"}, {1, 28, "2"}, {1, 29, "3"}, {1, 30, "4"}, {1, 31, "5"}, {1, 32, "6"}, {1, 33, "7"},
     {1, 34, "8"}, {1, 35, "9"}, {1, 36, "0"}, {1, 42, "-"}, {1, 43, "="}, {2, 39, "Backspace"}},
    {{1.5f, 40, "Tab"}, {1, 17, "Q"}, {1, 23, "W"}, {1, 5, "E"}, {1, 18, "R"}, {1, 20, "T"}, {1, 25, "Y"}, {1, 21, "U"},
     {1, 9, "I"}, {1, 15, "O"}, {1, 16, "P"}, {1, 44, "["}, {1, 45, "]"}, {1.5f, 46, "\\"}},
    {{1.75f, 54, "Caps"}, {1, 1, "A"}, {1, 19, "S"}, {1, 4, "D"}, {1, 6, "F"}, {1, 7, "G"}, {1, 8, "H"}, {1, 10, "J"},
     {1, 11, "K"}, {1, 12, "L"}, {1, 48, ";"}, {1, 49, "'"}, {2.25f, 37, "Enter"}},
    {{2.25f, 105, "Shift"}, {1, 26, "Z"}, {1, 24, "X"}, {1, 3, "C"}, {1, 22, "V"}, {1, 2, "B"}, {1, 14, "N"}, {1, 13, "M"},
     {1, 51, ","}, {1, 52, "."}, {1, 53, "/"}, {2.75f, 109, "Shift"}},
    {{1.25f, 104, "Ctrl"}, {1.25f, 107, "Win"}, {1.25f, 106, "Alt"}, {6.25f, 41, ""}, {1.25f, 110, "Alt"}, {1.25f, 0, "Fn"},
     {1.25f, 98, "Menu"}, {1.25f, 108, "Ctrl"}},
};
const std::vector<std::vector<K>> kNav = {
    {{1, 67, "PrtSc"}, {1, 68, "ScrLk"}, {1, 69, "Pause"}},
    {{1, 70, "Ins"}, {1, 71, "Home"}, {1, 72, "PgUp"}},
    {{1, 73, "Del"}, {1, 74, "End"}, {1, 75, "PgDn"}},
    {},
    {{-1, 0, ""}, {1, 79, "\xE2\x86\x91"}},
    {{1, 77, "\xE2\x86\x90"}, {1, 78, "\xE2\x86\x93"}, {1, 76, "\xE2\x86\x92"}},
};
const std::vector<std::vector<K>> kPad = {
    {},
    {{1, 80, "Num"}, {1, 81, "/"}, {1, 82, "*"}, {1, 83, "-"}},
    {{1, 92, "7"}, {1, 93, "8"}, {1, 94, "9"}, {1, 84, "+", 2}},
    {{1, 89, "4"}, {1, 90, "5"}, {1, 91, "6"}},
    {{1, 86, "1"}, {1, 87, "2"}, {1, 88, "3"}, {1, 85, "Ent", 2}},
    {{2, 95, "0"}, {1, 96, "."}},
};
}  // namespace

void keyboard(ImDrawList* dl, ImVec2 p0, ImVec2 size, const std::string& family, int gkeys, int mkeys, bool mr,
              const std::map<int, uint32_t>* colors, uint32_t base, int hotLight, int selGkey, float s, std::vector<Key>* keys,
              uint32_t glow) {
    bool sixty = family == "sixty", compact = family == "compact" || sixty, tkl = family == "tkl" || compact, slim = family == "slim";
    int gk = std::min(gkeys, family == "g910" ? 9 : 6);
    float gCol = gk > 0 ? 1.35f : 0;
    float mainW = 15.f, navW = tkl && compact ? 0 : 3.25f, padW = tkl ? 0 : 4.25f;
    int rows = sixty ? 5 : 6;
    float topRow = (mkeys > 0 || mr) && !compact ? 0.75f : 0;
    float totalW = gCol + mainW + (compact ? 0 : navW) + padW + 0.6f, totalH = rows + 0.5f + topRow + (sixty ? 0 : 0.25f);
    float u = std::min(size.x / totalW, size.y / totalH);
    ImVec2 o(p0.x + (size.x - totalW * u) / 2, p0.y + (size.y - totalH * u) / 2);
    // case
    ImVec2 c0 = o, c1 = o + ImVec2(totalW * u, totalH * u);
    dl->AddRectFilled(c0 + ImVec2(0, 6 * s), c1 + ImVec2(0, 6 * s), IM_COL32(0, 0, 0, 70), 14 * s);
    dl->AddRectFilled(c0, c1, C(slim ? 0x1B1E2A : 0x14161F), (slim ? 16 : 12) * s);
    if (glow) dl->AddRect(c0, c1, C(glow, 120), 12 * s, 0, 2 * s);
    dl->AddRect(c0, c1, C(EDGE), 12 * s, 0, 1.5f * s);
    ImFont* font = ImGui::GetFont();
    float fs = std::clamp(u * 0.30f, 7.f * s, 13.f * s);
    float gap = std::max(1.5f, u * 0.08f);
    auto drawKey = [&](float x, float y, float w, float h, int light, int gkey, const std::string& label) {
        ImVec2 a(o.x + x * u + gap / 2, o.y + y * u + gap / 2), b(o.x + (x + w) * u - gap / 2, o.y + (y + h) * u - gap / 2);
        uint32_t cap = slim ? 0x262A3A : KEYCAP;
        uint32_t lit = 0;
        bool hasLight = false;
        if (colors && light) {
            auto it = colors->find(light);
            lit = it != colors->end() ? it->second : base;
            hasLight = true;
        }
        bool hot = (hotLight && light == hotLight) || (selGkey && gkey == selGkey);
        float r = (slim ? 0.22f : 0.14f) * u;
        dl->AddRectFilled(a + ImVec2(0, 2 * s), b + ImVec2(0, 2 * s), C(0x0B0C12), r);
        dl->AddRectFilled(a, b, C(hasLight ? mix(cap, lit, 0.55f) : cap), r);
        if (hasLight) dl->AddRectFilled(ImVec2(a.x + 2 * s, b.y - 3 * s), ImVec2(b.x - 2 * s, b.y - 1 * s), C(lit, 230), 2 * s);
        dl->AddRect(a, b, C(hot ? ACCENT : gkey ? 0x3D4466 : KEYCAP_HI), r, 0, hot ? 2 * s : 1 * s);
        if (!label.empty()) {
            ImVec2 ts = font->CalcTextSizeA(fs, 1e9f, 0, label.c_str());
            uint32_t tc = hasLight ? mix(0xC9CEDC, lit, 0.45f) : gkey ? 0xB7A8FF : 0x9AA1B5;
            if (ts.x < (b.x - a.x) - 2) dl->AddText(font, fs, ImVec2((a.x + b.x - ts.x) / 2, (a.y + b.y - ts.y) / 2), C(tc), label.c_str());
        }
        if (keys) keys->push_back({light, gkey, label, a, b});
    };
    float x0 = 0.3f + gCol, y0 = 0.3f + topRow;
    // M-keys / MR row above
    if (topRow > 0) {
        float x = x0;
        for (int i = 1; i <= mkeys; ++i, x += 1.05f) drawKey(x, 0.25f, 1, 0.62f, 0, 100 + i, "M" + std::to_string(i));
        if (mr) drawKey(x, 0.25f, 1, 0.62f, 0, 200, "MR");
    }
    // G-keys column
    for (int i = 0; i < gk; ++i) {
        float y = y0 + (sixty ? 0 : 1.25f) + i * (gk > 6 ? 0.55f : 0.85f);
        drawKey(0.3f, y, 1.0f, gk > 6 ? 0.52f : 0.8f, 180 + i, i + 1, "G" + std::to_string(i + 1));
    }
    // main block
    for (int r = sixty ? 1 : 0; r < 6; ++r) {
        float x = x0, y = y0 + (sixty ? r - 1 : r) + (r > 0 && !sixty ? 0.25f : 0);
        for (auto& k : kMain[r]) {
            if (k.w < 0) {
                x += -k.w;
                continue;
            }
            drawKey(x, y, k.w, 1, k.light, 0, k.label);
            x += k.w;
        }
    }
    if (!compact) {
        float nx = x0 + mainW + 0.25f;
        for (int r = 0; r < 6; ++r) {
            float x = nx, y = y0 + r + (r > 0 ? 0.25f : 0);
            for (auto& k : kNav[r]) {
                if (k.w < 0) {
                    x += -k.w;
                    continue;
                }
                drawKey(x, y, k.w, 1, k.light, 0, k.label);
                x += k.w;
            }
        }
        if (!tkl) {
            float px = nx + 3.25f;
            for (int r = 1; r < 6; ++r) {
                float x = px, y = y0 + r + 0.25f;
                for (auto& k : kPad[r]) {
                    if (r == 3 && x >= px + 3) break;
                    drawKey(x, y, k.w, k.h, k.light, 0, k.label);
                    x += k.w;
                }
            }
        }
    }
    (void)hotLight;
}

// ---------------------------------------------------------------- racing wheels
static ImVec2 rot(ImVec2 p, ImVec2 c, float ca, float sa) {
    ImVec2 d = p - c;
    return ImVec2(c.x + d.x * ca - d.y * sa, c.y + d.x * sa + d.y * ca);
}

void wheel(ImDrawList* dl, ImVec2 c, float R, const std::string& family, float steerDeg, int leds, float s) {
    float ang = steerDeg * PI / 180.f, ca = cosf(ang), sa = sinf(ang);
    auto P = [&](float x, float y) { return rot(ImVec2(c.x + x * R, c.y + y * R), c, ca, sa); };
    bool xbox = family == "g920", pro = family == "pro", old = family == "g27" || family == "dfgt" || family == "momo" || family == "df";
    // rim
    dl->AddCircle(c + ImVec2(0, 6 * s), R * 0.92f, IM_COL32(0, 0, 0, 70), 72, R * 0.16f);
    dl->AddCircle(c, R * 0.92f, C(0x1B1E2A), 72, R * 0.16f);
    dl->AddCircle(c, R * 0.92f, C(0x262A3B), 72, R * 0.10f);
    dl->AddCircle(c, R, C(EDGE), 72, 1.5f * s);
    dl->AddCircle(c, R * 0.84f, C(EDGE), 72, 1.5f * s);
    // grip stitching (leather wheels)
    if (!old)
        for (int i = 0; i < 48; ++i) {
            float t = i / 48.f * 2 * PI;
            ImVec2 a = c + ImVec2(cosf(t), sinf(t)) * R * 0.955f, b = c + ImVec2(cosf(t + 0.05f), sinf(t + 0.05f)) * R * 0.955f;
            dl->AddLine(a, b, C(0x3A3F57), 1 * s);
        }
    // top marker
    dl->AddLine(P(0, -1.0f), P(0, -0.84f), C(pro ? 0xFBBF24 : 0xE8EAF2, 200), 4 * s);
    // spokes
    auto spoke = [&](float x0, float y0, float x1, float y1, float w) {
        ImVec2 a = P(x0, y0), b = P(x1, y1);
        dl->AddLine(a, b, C(0x1F2333), w * R);
        dl->AddLine(a, b, C(0x2A2F43), w * R * 0.6f);
    };
    spoke(-0.86f, 0.05f, -0.30f, 0.0f, 0.20f);
    spoke(0.86f, 0.05f, 0.30f, 0.0f, 0.20f);
    spoke(0, 0.86f, 0, 0.25f, 0.22f);
    // hub
    std::vector<ImVec2> hub;
    for (int i = 0; i < 40; ++i) {
        float t = i / 40.f * 2 * PI;
        hub.push_back(P(0.42f * cosf(t), 0.30f * sinf(t) + 0.02f));
    }
    dl->AddConvexPolyFilled(hub.data(), (int)hub.size(), C(0x1C1F2C));
    dl->AddPolyline(hub.data(), (int)hub.size(), C(EDGE), ImDrawFlags_Closed, 1.5f * s);
    dl->AddCircleFilled(P(0, 0.02f), R * 0.085f, C(0x2B3048), 24);
    dl->AddCircle(P(0, 0.02f), R * 0.085f, C(EDGE), 24, 1 * s);
    // rev LEDs
    if (leds >= 0) {
        uint32_t lc[5] = {0x34D399, 0x34D399, 0xFBBF24, 0xFBBF24, 0xF87171};
        for (int i = 0; i < 5; ++i) {
            float x = -0.16f + i * 0.08f;
            bool on = i < leds;
            dl->AddCircleFilled(P(x, -0.20f), R * 0.026f, on ? C(lc[i]) : C(0x2A2F43), 12);
        }
    }
    // left: D-pad, right: four face buttons
    float bx = 0.62f, by = 0.0f;
    ImVec2 d = P(-bx, by);
    float k = R * 0.045f;
    for (int i = 0; i < 4; ++i) {
        float t = i * PI / 2 + ang;
        ImVec2 q = d + ImVec2(cosf(t), sinf(t)) * k * 1.4f;
        dl->AddCircleFilled(q, k * 0.75f, C(0x2E3450), 12);
    }
    ImVec2 f = P(bx, by);
    const uint32_t xcol[4] = {0x22C55E, 0xEF4444, 0x3B82F6, 0xEAB308};  // A B X Y
    for (int i = 0; i < 4; ++i) {
        float t = (i * PI / 2 + PI / 2) + ang;
        ImVec2 q = f + ImVec2(cosf(t), sinf(t)) * k * 1.4f;
        dl->AddCircleFilled(q, k * 0.75f, C(xbox ? mix(0x2E3450, xcol[i], 0.45f) : 0x2E3450), 12);
        if (!xbox && !old) {  // shapes: triangle / circle / cross / square
            float r = k * 0.38f;
            uint32_t sc = 0xAEB4C8;
            switch (i) {
                case 0: dl->AddCircle(q, r, C(sc), 10, 1 * s); break;
                case 1: dl->AddRect(q - ImVec2(r, r), q + ImVec2(r, r), C(sc), 0, 0, 1 * s); break;
                case 2: dl->AddLine(q - ImVec2(r, r), q + ImVec2(r, r), C(sc), 1 * s), dl->AddLine(q + ImVec2(-r, r), q + ImVec2(r, -r), C(sc), 1 * s); break;
                case 3: dl->AddTriangle(q + ImVec2(0, -r), q + ImVec2(r, r * 0.8f), q + ImVec2(-r, r * 0.8f), C(sc), 1 * s); break;
            }
        }
    }
}

void pedals(ImDrawList* dl, ImVec2 p0, ImVec2 size, const float* lv, int count, float s) {
    const char* names3[3] = {"Clutch", "Brake", "Accelerator"};
    float w = size.x / count;
    for (int i = 0; i < count; ++i) {
        ImVec2 a(p0.x + i * w + w * 0.18f, p0.y), b(p0.x + (i + 1) * w - w * 0.18f, p0.y + size.y - 22 * s);
        dl->AddRectFilled(a + ImVec2(0, 4 * s), b + ImVec2(0, 4 * s), IM_COL32(0, 0, 0, 70), 8 * s);
        dl->AddRectFilled(a, b, C(0x1B1E2A), 8 * s);
        float t = std::clamp(lv[i], 0.f, 1.f);
        if (t > 0.005f) dl->AddRectFilled(ImVec2(a.x, b.y - (b.y - a.y) * t), b, C(ACCENT, 200), 8 * s);
        for (int r = 1; r < 6; ++r) {
            float y = a.y + (b.y - a.y) * r / 6;
            dl->AddLine(ImVec2(a.x + 6 * s, y), ImVec2(b.x - 6 * s, y), C(0x2A2F43), 2 * s);
        }
        dl->AddRect(a, b, C(EDGE), 8 * s, 0, 1.5f * s);
        const char* n = count == 3 ? names3[i] : names3[i + 1];
        ImFont* f = ImGui::GetFont();
        float fs = ImGui::GetFontSize() * 0.85f;
        ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0, n);
        dl->AddText(f, fs, ImVec2((a.x + b.x - ts.x) / 2, b.y + 4 * s), C(MUTED), n);
    }
}

void thumb(ImDrawList* dl, ImVec2 p0, ImVec2 size, DevKind kind, const std::string& family, float s) {
    if (kind == DevKind::Mouse) {
        mouse(dl, p0, size, family, {}, -2, s, nullptr, false);
    } else if (kind == DevKind::Keyboard) {
        keyboard(dl, p0, size, family, family == "full" || family == "g910" ? 5 : 0, 0, false, nullptr, 0, 0, 0, s);
    } else {
        float r = std::min(size.x, size.y) * 0.46f;
        wheel(dl, p0 + size * 0.5f, r, family, 0, family == "g29" || family == "g27" ? 0 : -1, s);
    }
}

}  // namespace art
