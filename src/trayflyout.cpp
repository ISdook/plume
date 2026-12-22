// The tray menu: a dark flyout in Plume's style, drawn with Direct2D into a per-pixel-alpha window
// (rounded corners and a soft shadow on Windows 10 and 11). Everything runs on the tray thread.
// The drawing resources only exist while it is open.
#include "app.h"
#include "updater.h"
#include "theme.h"
#include "icons.h"
#include <d2d1.h>
#include <wincodec.h>
#include <dwrite.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace flyout {
using namespace app;

namespace {

// palette: the main window's theme (theme.h), loaded every time the flyout is laid out
uint32_t BG, PANEL, HOVER, PRESS, LINE, EDGE, TEXT, TEXT_SOFT, MUTED, DIM, CHIP, GREEN, AMBER, RED, TOGGLE_OFF;
uint32_t ACCENT,   // accent fill
    ACCENT_HI,     // accent fill, hovered
    ACCENT_DOWN,   // accent fill, pressed
    ACCENT_TX,     // accent as text / icons / focus outline
    ON_ACCENT,     // text on an accent fill
    EXIT_HOT, EXIT_DOWN;
const uint32_t WHITE = 0xFFFFFF;
void loadPalette() {
    theme::Palette t = theme::current();
    // OLED: the flyout floats over the desktop, so it is smoked glass rather than a black slab
    BG = t.mode == theme::Oled ? t.popup : t.bg, PANEL = t.card, HOVER = t.frameHover, PRESS = t.accentSubtle;
    LINE = t.divider, EDGE = t.border, TEXT = t.text, TEXT_SOFT = t.textSoft, MUTED = t.muted, DIM = t.dim, CHIP = t.frame;
    GREEN = t.green, AMBER = t.amber, RED = t.red, TOGGLE_OFF = t.toggleOff;
    ACCENT = t.accent, ACCENT_HI = t.accentHover, ACCENT_DOWN = t.accentActive, ACCENT_TX = t.accentText, ON_ACCENT = t.onAccent;
    EXIT_HOT = t.dangerBg, EXIT_DOWN = t.dangerHover;
}
// the same stroke icons as the main window (icons.h), drawn with Direct2D
const icons::Id IC_DESKTOP = icons::Monitor, IC_GAME = icons::Gamepad, IC_CHECK = icons::Check, IC_MORE = icons::More,
                IC_AUTO = icons::Auto, IC_BATTERY = icons::Battery, IC_DOWNLOAD = icons::Download, IC_SYNC = icons::Refresh,
                IC_OPEN = icons::External, IC_POWER = icons::Power, IC_BOLT = icons::Bolt, IC_GEAR = icons::Gear;

enum Kind { K_NONE, K_HEADER, K_PROFILE, K_MORE, K_STAGE, K_AUTO, K_BATT, K_UPDATE, K_CHECK, K_OPEN, K_SETTINGS, K_EXIT };
struct Item {
    Kind kind;
    int arg;
    D2D1_RECT_F r;
};

struct Snap {
    struct P {
        int id;
        std::wstring name;
    };
    std::vector<P> profiles;
    int activeId = 1;
    std::vector<int> stages;
    int stage = 0, dpi = 0;
    bool autoSwitch = true, trayBattery = false;
    DeviceStatus::State devState = DeviceStatus::NotFound;
    std::wstring devName, via;
    int battery = -1;
    bool charging = false;
    updater::Status up;
};

const int MAX_PROFILES = 6;
const float W = 336, MARGIN = 20, PAD = 12;  // panel width, shadow margin and inner padding (DIPs)

HWND g_wnd = nullptr;
ID2D1Factory* g_d2d = nullptr;
IDWriteFactory* g_dw = nullptr;
ID2D1DCRenderTarget* g_rt = nullptr;
ID2D1SolidColorBrush* g_br = nullptr;
ID2D1StrokeStyle* g_round = nullptr;  // round caps and joins for icon strokes
std::map<int, IDWriteTextFormat*> g_fmt;  // size*10 + weight flag
IDWriteInlineObject* g_ellipsis = nullptr;
std::wstring g_textFont = L"Segoe UI";
HDC g_mem = nullptr;
HBITMAP g_dib = nullptr, g_oldBmp = nullptr;
int g_dibW = 0, g_dibH = 0;
ID2D1Bitmap* g_feather = nullptr;  // the header's feather (see feather())
int g_featherPx = 0, g_featherFailedPx = 0;

float s = 1;                // DPI scale
POINT g_panelPos{};         // top-left of the panel on screen (pixels)
int g_dir = 1;              // taskbar side the panel slides away from: 0 top, 1 bottom, 2 left, 3 right
float g_height = 400;       // panel height (DIPs)
std::vector<Item> g_items;
int g_hot = -1, g_pressed = -1, g_focus = -1;
bool g_kbd = false, g_tracking = false;
float g_appear = 0, g_tAuto = 0, g_tBatt = 0;
ULONGLONG g_openedAt = 0, g_lastFrame = 0, g_closedAt = 0;
int g_pendStage = -1;
ULONGLONG g_pendUntil = 0;
Snap g_snap;

enum { TIMER_REFRESH = 1, TIMER_ANIM = 2 };

template <class T> void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

D2D1_COLOR_F col(uint32_t c, float a = 1) {
    return D2D1::ColorF(((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, a);
}
D2D1_RECT_F rc(float x, float y, float w, float h) { return D2D1::RectF(x * s, y * s, (x + w) * s, (y + h) * s); }
bool inside(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
float ease(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }

bool hasFamily(const wchar_t* name) {
    IDWriteFontCollection* fc = nullptr;
    if (FAILED(g_dw->GetSystemFontCollection(&fc, FALSE)) || !fc) return false;
    UINT32 i;
    BOOL ok = FALSE;
    fc->FindFamilyName(name, &i, &ok);
    fc->Release();
    return ok;
}

bool initFactories() {
    if (g_d2d) return true;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr, (void**)&g_d2d))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&g_dw))) {
        release(g_d2d);
        return false;
    }
    if (hasFamily(L"Segoe UI Variable Text")) g_textFont = L"Segoe UI Variable Text";
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                                  D2D1_LINE_JOIN_ROUND);
    g_d2d->CreateStrokeStyle(sp, nullptr, 0, &g_round);
    return true;
}

// weight: 0 regular, 1 semibold
IDWriteTextFormat* fmt(float size, int weight) {
    int key = (int)std::lround(size * 10) * 4 + weight;
    auto it = g_fmt.find(key);
    if (it != g_fmt.end()) return it->second;
    IDWriteTextFormat* f = nullptr;
    const wchar_t* fam = g_textFont.c_str();
    g_dw->CreateTextFormat(fam, nullptr, weight == 1 ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size * s, L"en-us", &f);
    if (f) {
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        // Centre the figures' ink, not the line box: one even line whose baseline sits half a
        // cap height below its middle, so a paragraph-centred line puts the caps on the centre.
        float cap = 0.70f;  // Segoe UI's cap height per em, used if the font can't be read
        IDWriteFontCollection* fc = nullptr;
        if (SUCCEEDED(g_dw->GetSystemFontCollection(&fc, FALSE)) && fc) {
            UINT32 idx = 0;
            BOOL has = FALSE;
            IDWriteFontFamily* ff = nullptr;
            IDWriteFont* fo = nullptr;
            if (SUCCEEDED(fc->FindFamilyName(fam, &idx, &has)) && has && SUCCEEDED(fc->GetFontFamily(idx, &ff)) && ff &&
                SUCCEEDED(ff->GetFirstMatchingFont(weight == 1 ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                                   DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &fo)) &&
                fo) {
                DWRITE_FONT_METRICS m{};
                fo->GetMetrics(&m);
                if (m.designUnitsPerEm && m.capHeight) cap = (float)m.capHeight / m.designUnitsPerEm;
            }
            release(fo);
            release(ff);
            fc->Release();
        }
        float px = size * s, ls = std::round(px * 1.3f);
        f->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, ls, ls / 2 + px * cap / 2);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        if (!g_ellipsis) g_dw->CreateEllipsisTrimmingSign(f, &g_ellipsis);
        DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        f->SetTrimming(&tr, g_ellipsis);
    }
    g_fmt[key] = f;
    return f;
}

void releaseDrawing() {
    for (auto& kv : g_fmt)
        if (kv.second) kv.second->Release();
    g_fmt.clear();
    release(g_ellipsis);
    release(g_feather);
    g_featherPx = g_featherFailedPx = 0;
    release(g_br);
    release(g_rt);
    if (g_mem) {
        SelectObject(g_mem, g_oldBmp);
        DeleteObject(g_dib);
        DeleteDC(g_mem);
    }
    g_mem = nullptr;
    g_dib = nullptr;
    g_dibW = g_dibH = 0;
}

bool ensureTarget() {
    if (g_rt) return true;
    D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    if (FAILED(g_d2d->CreateDCRenderTarget(&p, &g_rt))) return false;
    g_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);  // ClearType needs an opaque target
    g_rt->CreateSolidColorBrush(col(WHITE), &g_br);
    return g_br != nullptr;
}

bool ensureDib(int w, int h) {
    if (g_mem && w == g_dibW && h == g_dibH) return true;
    if (g_mem) {
        SelectObject(g_mem, g_oldBmp);
        DeleteObject(g_dib);
        DeleteDC(g_mem);
        g_mem = nullptr;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    g_mem = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    g_dib = CreateDIBSection(g_mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!g_mem || !g_dib) return false;
    g_oldBmp = (HBITMAP)SelectObject(g_mem, g_dib);
    g_dibW = w;
    g_dibH = h;
    return true;
}

Snap takeSnap() {
    Snap n;
    {
        std::lock_guard<std::recursive_mutex> lk(cfgMx);
        for (auto& p : cfg.profiles) n.profiles.push_back({p.id, toWide(p.name)});
        n.autoSwitch = cfg.s.autoSwitch;
        n.trayBattery = cfg.s.trayBattery;
    }
    n.activeId = activeProfileId;
    MouseSettings ms = activeSettings();
    n.stages = ms.stages;
    n.stage = currentStage;
    {
        std::lock_guard<std::mutex> lk(devMx);
        n.devState = dev.state;
        n.devName = toWide(dev.name);
        n.via = toWide(dev.via);
        n.battery = dev.battery;
        n.charging = dev.charging;
        n.dpi = dev.state == DeviceStatus::Connected ? dev.currentDpi : 0;
    }
    ULONGLONG now = GetTickCount64();
    if (g_pendStage >= 0) {
        if (now < g_pendUntil && n.stage != g_pendStage) n.stage = g_pendStage;
        else g_pendStage = -1;
    }
    if (n.stage >= 0 && n.stage < (int)n.stages.size() && (g_pendStage >= 0 || !n.dpi)) n.dpi = n.stages[n.stage];
    n.up = updater::status();
    return n;
}

// ---------------------------------------------------------------- drawing helpers
void fill(const D2D1_RECT_F& r, float rad, uint32_t c, float a = 1) {
    g_br->SetColor(col(c, a));
    g_rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad * s, rad * s), g_br);
}
void stroke(const D2D1_RECT_F& r, float rad, uint32_t c, float a = 1, float w = 1) {
    g_br->SetColor(col(c, a));
    g_rt->DrawRoundedRectangle(D2D1::RoundedRect(r, rad * s, rad * s), g_br, w * s);
}
D2D1_RECT_F inset(const D2D1_RECT_F& r, float px) { return D2D1::RectF(r.left + px, r.top + px, r.right - px, r.bottom - px); }

// Gradients (all in pixels). Direct2D paints them with gradient brushes. g_softGrad is only set by the demo build's
// pictures (tests run under Wine, whose Direct2D ignores a gradient's transparency): the same gradients are then
// painted as small solid cells, so the pictures show what Windows shows.
bool g_softGrad = false;
struct Stop {
    float t;
    uint32_t c;
    float a;
};
D2D1_COLOR_F sample(const Stop* st, int n, float t) {
    t = std::clamp(t, 0.f, 1.f);
    int i = 0;
    while (i < n - 2 && t > st[i + 1].t) ++i;
    float span = st[i + 1].t - st[i].t, k = span > 0 ? std::clamp((t - st[i].t) / span, 0.f, 1.f) : 0.f;
    D2D1_COLOR_F a = col(st[i].c, st[i].a), b = col(st[i + 1].c, st[i + 1].a);
    return D2D1::ColorF(a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, a.a + (b.a - a.a) * k);
}
ID2D1GradientStopCollection* stops(const Stop* st, int n) {
    D2D1_GRADIENT_STOP gs[8];
    n = std::min(n, 8);
    for (int i = 0; i < n; ++i) gs[i] = {st[i].t, col(st[i].c, st[i].a)};
    ID2D1GradientStopCollection* sc = nullptr;
    g_rt->CreateGradientStopCollection(gs, n, &sc);
    return sc;
}
bool inRound(const D2D1_RECT_F& r, float rad, float x, float y) {
    if (x < r.left || x >= r.right || y < r.top || y >= r.bottom) return false;
    float cx = std::clamp(x, r.left + rad, r.right - rad), cy = std::clamp(y, r.top + rad, r.bottom - rad);
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= rad * rad;
}
// Fills the rounded rectangle r (radius radPx) with a linear gradient from p0 to p1, or a radial one around p0 with
// radii rx, ry.
void gradFill(const D2D1_RECT_F& r, float radPx, bool radial, D2D1_POINT_2F p0, D2D1_POINT_2F p1, float rx, float ry,
              const Stop* st, int n) {
    if (!g_softGrad) {
        ID2D1GradientStopCollection* sc = stops(st, n);
        if (!sc) return;
        if (radial) {
            ID2D1RadialGradientBrush* b = nullptr;
            if (SUCCEEDED(g_rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(p0, D2D1::Point2F(0, 0), rx, ry), sc, &b)))
                g_rt->FillRoundedRectangle(D2D1::RoundedRect(r, radPx, radPx), b);
            release(b);
        } else {
            ID2D1LinearGradientBrush* b = nullptr;
            if (SUCCEEDED(g_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), sc, &b)))
                g_rt->FillRoundedRectangle(D2D1::RoundedRect(r, radPx, radPx), b);
            release(b);
        }
        release(sc);
        return;
    }
    const float c = 2;  // cell size
    float dx = p1.x - p0.x, dy = p1.y - p0.y, l2 = std::max(1e-3f, dx * dx + dy * dy);
    for (float y = r.top; y < r.bottom; y += c)
        for (float x = r.left; x < r.right; x += c) {
            float mx = x + c / 2, my = y + c / 2;
            if (!inRound(r, radPx, mx, my)) continue;
            float t = radial ? std::sqrt((mx - p0.x) * (mx - p0.x) / (rx * rx) + (my - p0.y) * (my - p0.y) / (ry * ry))
                             : ((mx - p0.x) * dx + (my - p0.y) * dy) / l2;
            D2D1_COLOR_F k = sample(st, n, t);
            if (k.a < 0.002f) continue;
            g_br->SetColor(k);
            g_rt->FillRectangle(D2D1::RectF(x, y, std::min(x + c, r.right), std::min(y + c, r.bottom)), g_br);
        }
}
// Strokes the rounded rectangle r with a linear gradient from p0 to p1 (the stroke is centred on r's edge).
void gradStroke(const D2D1_RECT_F& r, float radPx, D2D1_POINT_2F p0, D2D1_POINT_2F p1, const Stop* st, int n, float width) {
    if (!g_softGrad) {
        ID2D1GradientStopCollection* sc = stops(st, n);
        ID2D1LinearGradientBrush* b = nullptr;
        if (sc && SUCCEEDED(g_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), sc, &b)))
            g_rt->DrawRoundedRectangle(D2D1::RoundedRect(r, radPx, radPx), b, width);
        release(b);
        release(sc);
        return;
    }
    float dx = p1.x - p0.x, dy = p1.y - p0.y, l2 = std::max(1e-3f, dx * dx + dy * dy);
    auto dot = [&](float x, float y) {
        D2D1_COLOR_F k = sample(st, n, ((x - p0.x) * dx + (y - p0.y) * dy) / l2);
        if (k.a < 0.002f) return;
        g_br->SetColor(k);
        g_rt->FillRectangle(D2D1::RectF(x - width / 2, y - width / 2, x + width / 2, y + width / 2), g_br);
    };
    float rad = std::min(radPx, std::min(r.right - r.left, r.bottom - r.top) / 2), step = std::max(0.5f, width);
    for (float x = r.left + rad; x < r.right - rad; x += step) dot(x, r.top), dot(x, r.bottom);
    for (float y = r.top + rad; y < r.bottom - rad; y += step) dot(r.left, y), dot(r.right, y);
    const float pi = 3.14159265f;
    float da = step / std::max(1.f, rad);
    struct C {
        float x, y, a0;
    } cs[4] = {{r.left + rad, r.top + rad, pi}, {r.right - rad, r.top + rad, 1.5f * pi}, {r.right - rad, r.bottom - rad, 0},
               {r.left + rad, r.bottom - rad, 0.5f * pi}};
    for (const C& k : cs)
        for (float a = 0; a < pi / 2; a += da) dot(k.x + std::cos(k.a0 + a) * rad, k.y + std::sin(k.a0 + a) * rad);
}
// A straight line with a gradient along it.
void gradLine(D2D1_POINT_2F a, D2D1_POINT_2F b, const Stop* st, int n, float width) {
    if (!g_softGrad) {
        ID2D1GradientStopCollection* sc = stops(st, n);
        ID2D1LinearGradientBrush* br = nullptr;
        if (sc && SUCCEEDED(g_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(a, b), sc, &br))) g_rt->DrawLine(a, b, br, width);
        release(br);
        release(sc);
        return;
    }
    float len = std::hypot(b.x - a.x, b.y - a.y);
    for (float d = 0; d <= len; d += 1) {
        float t = len > 0 ? d / len : 0;
        D2D1_COLOR_F k = sample(st, n, t);
        if (k.a < 0.002f) continue;
        g_br->SetColor(k);
        float x = a.x + (b.x - a.x) * t, y = a.y + (b.y - a.y) * t;
        g_rt->FillRectangle(D2D1::RectF(x - 0.5f, y - width / 2, x + 0.5f, y + width / 2), g_br);
    }
}
// Liquid Glass rim on a rounded rectangle (px): light from the upper left catching the top-left bevel at `top`,
// fading through the sides to the softer bottom-right bounce at `bottom` (white alphas 0..1).
void glassRim(const D2D1_RECT_F& r, float radPx, float top, float bottom, float width = 1) {
    if (top <= 0 && bottom <= 0) return;
    const Stop st[4] = {{0.f, WHITE, top}, {0.42f, WHITE, 0}, {0.62f, WHITE, 0}, {1.f, WHITE, bottom}};
    float in = width * 0.5f;
    gradStroke(inset(r, in), std::max(0.f, radPx - in), D2D1::Point2F(r.left, r.top), D2D1::Point2F(r.right, r.bottom), st, 4, width);
}
bool g_liquid = false;  // the main window's glass style is Liquid Glass (set with the palette)
bool g_oled = false, g_solid = false;
float g_specTop = 0, g_specBottom = 0;
int g_hairA = 28, g_hoverA = 12;

void text(const std::wstring& t, float size, int weight, const D2D1_RECT_F& r, uint32_t c,
          DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING, float a = 1) {
    IDWriteTextFormat* f = fmt(size, weight);
    if (!f) return;
    f->SetTextAlignment(al);
    g_br->SetColor(col(c, a));
    g_rt->DrawText(t.c_str(), (UINT32)t.size(), f, r, g_br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
float textWidth(const std::wstring& t, float size, int weight) {
    IDWriteTextLayout* l = nullptr;
    IDWriteTextFormat* f = fmt(size, weight);
    if (!f || FAILED(g_dw->CreateTextLayout(t.c_str(), (UINT32)t.size(), f, 4000, 100, &l)) || !l) return 0;
    DWRITE_TEXT_METRICS m{};
    l->GetMetrics(&m);
    l->Release();
    return m.widthIncludingTrailingWhitespace / s;
}
// one icon from icons.h centred on (cx, cy), `size` DIPs square, at the set's single stroke weight
void icon(icons::Id id, float size, float cx, float cy, uint32_t c, float a = 1) {
    float k = size / 24.f * s, ox = (cx - size / 2) * s, oy = (cy - size / 2) * s;
    float w = std::max(1.25f * s, icons::kStroke * k);
    auto P = [&](float x, float y) { return D2D1::Point2F(ox + x * k, oy + y * k); };
    g_br->SetColor(col(c, a));
    for (const icons::Prim& p : icons::shape(id)) {
        switch (p.t) {
            case icons::Prim::Line:
                if (std::fabs(p.a - p.c) < 0.01f && std::fabs(p.b - p.d) < 0.01f)  // a point: a round dot of stroke width
                    g_rt->FillEllipse(D2D1::Ellipse(P(p.a, p.b), w / 2, w / 2), g_br);
                else g_rt->DrawLine(P(p.a, p.b), P(p.c, p.d), g_br, w, g_round);
                break;
            case icons::Prim::Circle: g_rt->DrawEllipse(D2D1::Ellipse(P(p.a, p.b), p.c * k, p.c * k), g_br, w, g_round); break;
            case icons::Prim::Dot: g_rt->FillEllipse(D2D1::Ellipse(P(p.a, p.b), p.c * k, p.c * k), g_br); break;
            case icons::Prim::Rect: {
                D2D1_POINT_2F a0 = P(p.a, p.b), a1 = P(p.a + p.c, p.b + p.d);
                g_rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(a0.x, a0.y, a1.x, a1.y), p.e * k, p.e * k), g_br, w, g_round);
                break;
            }
            case icons::Prim::Arc: {
                // drawn as cubic Béziers (a quarter turn or less each), which every Direct2D draws the same way
                const float rad = 3.14159265f / 180.f;
                ID2D1PathGeometry* g = nullptr;
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(g_d2d->CreatePathGeometry(&g)) && SUCCEEDED(g->Open(&sink))) {
                    float a0 = p.d * rad, a1 = p.e * rad;
                    int segs = std::max(1, (int)std::ceil((a1 - a0) / (90.f * rad) - 1e-4f));
                    float da = (a1 - a0) / segs, kk = 4.f / 3.f * std::tan(da / 4);
                    auto at = [&](float ang) { return P(p.a + p.c * std::cos(ang), p.b + p.c * std::sin(ang)); };
                    sink->BeginFigure(at(a0), D2D1_FIGURE_BEGIN_HOLLOW);
                    for (int i = 0; i < segs; ++i) {
                        float b0 = a0 + da * i, b1 = b0 + da;
                        D2D1_POINT_2F q0 = at(b0), q3 = at(b1);
                        D2D1_POINT_2F q1 = D2D1::Point2F(q0.x - std::sin(b0) * p.c * k * kk, q0.y + std::cos(b0) * p.c * k * kk);
                        D2D1_POINT_2F q2 = D2D1::Point2F(q3.x + std::sin(b1) * p.c * k * kk, q3.y - std::cos(b1) * p.c * k * kk);
                        sink->AddBezier(D2D1::BezierSegment(q1, q2, q3));
                    }
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    if (SUCCEEDED(sink->Close())) g_rt->DrawGeometry(g, g_br, w, g_round);
                }
                release(sink);
                release(g);
                break;
            }
        }
    }
}

// The feather from the app icon (resource 2, a PNG), as a Direct2D bitmap at exactly `px` pixels (WIC scales it, so
// it stays crisp). Belongs to the render target, so releaseDrawing() drops it.
ID2D1Bitmap* feather(int px) {
    if (!g_rt || px <= 0) return nullptr;
    if (g_feather && g_featherPx == px) return g_feather;
    if (g_featherFailedPx == px) return nullptr;
    release(g_feather);
    g_featherPx = 0, g_featherFailedPx = px;
    HMODULE inst = GetModuleHandleW(nullptr);
    HRSRC rs = FindResourceW(inst, MAKEINTRESOURCEW(2), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    HGLOBAL rg = rs ? LoadResource(inst, rs) : nullptr;
    const BYTE* data = rg ? (const BYTE*)LockResource(rg) : nullptr;
    DWORD size = rs ? SizeofResource(inst, rs) : 0;
    if (!data || !size) return nullptr;
    IWICImagingFactory* f = nullptr;
    IWICStream* st = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICBitmapScaler* sc = nullptr;
    IWICFormatConverter* cv = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
              SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromMemory((BYTE*)data, size)) &&
              SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) &&
              SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(f->CreateBitmapScaler(&sc)) &&
              SUCCEEDED(sc->Initialize(fr, px, px, WICBitmapInterpolationModeFant)) && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
              SUCCEEDED(cv->Initialize(sc, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
              SUCCEEDED(g_rt->CreateBitmapFromWicBitmap(cv, nullptr, &g_feather));
    for (IUnknown* u : {(IUnknown*)cv, (IUnknown*)sc, (IUnknown*)fr, (IUnknown*)dec, (IUnknown*)st, (IUnknown*)f})
        if (u) u->Release();
    if (!ok || !g_feather) {
        release(g_feather);
        return nullptr;
    }
    g_featherPx = px, g_featherFailedPx = 0;
    return g_feather;
}

void line(float x0, float y, float x1) {
    g_br->SetColor(col(LINE));
    g_rt->DrawLine(D2D1::Point2F(x0 * s, (y + 0.5f) * s), D2D1::Point2F(x1 * s, (y + 0.5f) * s), g_br, 1 * s);
}
// a section heading over a card, as in Settings: small capitals on the left, an optional note on the right
void sectionLabel(float y, const std::wstring& left, const std::wstring& right) {
    text(left, 11.5f, 1, rc(PAD + 8, y, 150, 18), DIM);
    if (!right.empty()) text(right, 12.5f, 0, rc(W - PAD - 8 - 170, y, 170, 18), DIM, DWRITE_TEXT_ALIGNMENT_TRAILING);
}
// a card that groups rows (r in pixels): faint glass with a hairline, as Settings' cards; OLED stays black
void card(const D2D1_RECT_F& r) {
    float rad = 14;
    if (!g_oled) fill(r, rad, WHITE, g_solid ? 0.05f : 0.035f);
    stroke(inset(r, 0.5f), rad, WHITE, g_hairA / 255.f * 0.8f, 1);
    if (g_liquid) glassRim(inset(r, 1), rad * s - 1, g_specTop * 0.55f, g_specBottom * 0.5f, std::max(1.f, s));
}
void toggleSwitch(float x, float y, float t) {  // 40 x 22, t = 0 off .. 1 on (Settings' switch, a little smaller)
    D2D1_COLOR_F off = col(TOGGLE_OFF), on = col(ACCENT);
    D2D1_COLOR_F m{off.r + (on.r - off.r) * t, off.g + (on.g - off.g) * t, off.b + (on.b - off.b) * t, 1};
    g_br->SetColor(m);
    g_rt->FillRoundedRectangle(D2D1::RoundedRect(rc(x, y, 40, 22), 11 * s, 11 * s), g_br);
    if (g_liquid) glassRim(rc(x, y, 40, 22), 11 * s, g_specTop * 0.6f, g_specBottom * 0.5f, std::max(1.f, s));
    g_br->SetColor(col(theme::mix(0xE8EAEE, ON_ACCENT == WHITE ? WHITE : 0xF4F5F7, t)));
    float cx = x + 11 + t * 18;
    g_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx * s, (y + 11) * s), 8 * s, 8 * s), g_br);
}
void battery(float x, float y, int pct, uint32_t c) {  // 20 x 10 body + nub
    stroke(rc(x, y, 18, 10), 2.5f, c, 0.9f, 1.3f);
    fill(rc(x + 18.5f, y + 3, 2, 4), 1, c, 0.9f);
    float w = 14 * std::max(0, std::min(100, pct)) / 100.f;
    if (w > 0.5f) fill(rc(x + 2, y + 2, w, 6), 1.2f, c);
}

// ---------------------------------------------------------------- layout + paint (one pass)
// The same look as the main window's Settings: rows grouped on glass cards with hairlines, small-capital headings,
// pill buttons and switches, the steel-blue (or chosen) accent, and the app's own feather in the header.
// With draw=false it only computes g_items and the panel height.
void build(const Snap& n, bool draw) {
    loadPalette();
    g_items.clear();
    auto add = [&](Kind k, int arg, D2D1_RECT_F r) {
        g_items.push_back({k, arg, r});
        return (int)g_items.size() - 1;
    };
    // a row's hover / press / focus pill; `base` drawn when it is neither (the active profile, say)
    auto rowBg = [&](int idx, float rad, uint32_t base = 0, float baseA = 0) {
        if (!draw) return;
        const Item& it = g_items[idx];
        bool hot = idx == g_hot, pressed = idx == g_pressed && hot;
        if (pressed) fill(it.r, rad, WHITE, (g_hoverA + 10) / 255.f);
        else if (hot) fill(it.r, rad, WHITE, g_hoverA / 255.f);
        else if (baseA > 0) fill(it.r, rad, base, baseA);
        if (g_liquid && (hot || pressed)) glassRim(it.r, rad * s, g_specTop * 0.9f, g_specBottom * 0.8f, std::max(1.f, s));
        if (g_kbd && idx == g_focus) stroke(it.r, rad, ACCENT_TX, 1, 1.5f);
    };
    const float cx0 = PAD, cw = W - 2 * PAD;  // cards' left edge and width
    float y = PAD;

    // header: the feather, name, mouse, battery
    {
        int i = add(K_HEADER, 0, rc(cx0, y, cw, 56));
        rowBg(i, 12);
        if (draw) {
            int fp = (int)std::lround(30 * s);
            if (ID2D1Bitmap* fb = feather(fp)) {
                float fx = std::round((cx0 + 12) * s), fy = std::round((y + 28) * s - fp / 2.f);
                g_rt->DrawBitmap(fb, D2D1::RectF(fx, fy, fx + fp, fy + fp), 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            } else {
                icon(icons::Mark, 26, cx0 + 27, y + 28, TEXT);
            }
            std::wstring sub;
            uint32_t subC = MUTED;
            if (n.devState == DeviceStatus::Connected) {
                sub = n.devName.empty() ? L"Logitech mouse" : n.devName;
            } else if (n.devState == DeviceStatus::Waiting) {
                sub = L"Waiting for the mouse", subC = AMBER;
            } else {
                sub = L"No mouse connected", subC = DIM;
            }
            float right = W - PAD - 12;
            if (n.devState == DeviceStatus::Connected && n.battery >= 0) {
                // colour only when it means something: low battery or charging
                uint32_t bc = n.charging ? GREEN : n.battery <= 15 ? RED : n.battery <= 35 ? AMBER : TEXT_SOFT;
                std::wstring pct = std::to_wstring(n.battery) + L"%";
                float tw = textWidth(pct, 13, 0);
                float pw = tw + 26 + (n.charging ? 14 : 0);
                float px = right - pw, py = y + 16;
                battery(px, py + 7, n.battery, bc);
                float tx = px + 26;
                if (n.charging) {
                    icon(IC_BOLT, 12, tx + 5, py + 12, bc);
                    tx += 14;
                }
                text(pct, 13, 0, rc(tx, py, tw + 4, 24), bc);
                right = px - 10;
            }
            text(L"Plume", 16, 1, rc(cx0 + 54, y + 8, right - cx0 - 54, 22), TEXT);
            text(sub, 13, 0, rc(cx0 + 54, y + 29, right - cx0 - 54, 19), subC);
        }
        y += 56 + 10;
    }

    // profiles: one card, a row each
    if (draw) sectionLabel(y, L"PROFILE", n.autoSwitch ? L"Follows your games" : L"");
    y += 22;
    int shown = (int)n.profiles.size() > MAX_PROFILES ? MAX_PROFILES - 1 : (int)n.profiles.size();
    // keep the active profile visible when the list is cut
    std::vector<int> order;
    for (int i = 0; i < (int)n.profiles.size(); ++i) order.push_back(i);
    if (shown < (int)n.profiles.size()) {
        for (int i = shown; i < (int)n.profiles.size(); ++i)
            if (n.profiles[i].id == n.activeId) std::swap(order[shown - 1], order[i]);
    }
    {
        const float rh = 40;
        int rows = shown + (shown < (int)n.profiles.size() ? 1 : 0);
        if (draw && rows > 0) card(rc(cx0, y, cw, rows * rh));
        for (int k = 0; k < shown; ++k) {
            int pi = order[k];
            const auto& p = n.profiles[pi];
            bool act = p.id == n.activeId;
            float ry = y + k * rh;
            if (draw && k > 0) line(cx0 + 14, ry, cx0 + cw - 14);
            int i = add(K_PROFILE, pi, rc(cx0 + 4, ry + 4, cw - 8, rh - 8));
            rowBg(i, 10, WHITE, act ? 0.06f : 0);
            if (draw) {
                icon(p.id == 1 ? IC_DESKTOP : IC_GAME, 16, cx0 + 24, ry + rh / 2, act ? TEXT : MUTED);
                text(p.name, 14, act ? 1 : 0, rc(cx0 + 44, ry, cw - 44 - 40, rh), act ? TEXT : TEXT_SOFT);
                if (act) icon(IC_CHECK, 14, cx0 + cw - 22, ry + rh / 2, ACCENT_TX);
            }
        }
        if (shown < (int)n.profiles.size()) {
            float ry = y + shown * rh;
            if (draw && shown > 0) line(cx0 + 14, ry, cx0 + cw - 14);
            int i = add(K_MORE, 0, rc(cx0 + 4, ry + 4, cw - 8, rh - 8));
            rowBg(i, 10);
            if (draw) {
                icon(IC_MORE, 16, cx0 + 24, ry + rh / 2, MUTED);
                text(L"All " + std::to_wstring(n.profiles.size()) + L" profiles", 13, 0, rc(cx0 + 44, ry, cw - 88, rh), MUTED);
            }
        }
        y += rows * rh + 14;
    }

    // DPI stages: a pill track with one pill per stage, the active one filled with the accent
    if (!n.stages.empty()) {
        if (draw) sectionLabel(y, L"DPI", n.dpi ? std::to_wstring(n.dpi) : L"");
        y += 22;
        int cnt = (int)n.stages.size();
        int perRow = std::min(cnt, 5);
        int rowsN = (cnt + perRow - 1) / perRow;
        const float in = 4, ph = 32, gap = 4;
        float trackH = rowsN * ph + (rowsN - 1) * gap + 2 * in;
        if (draw) {
            D2D1_RECT_F tr = rc(cx0, y, cw, trackH);
            float tRad = rowsN == 1 ? trackH / 2 : 14;
            if (!g_oled) fill(tr, tRad, WHITE, g_solid ? 0.05f : 0.035f);
            stroke(inset(tr, 0.5f), tRad, WHITE, g_hairA / 255.f * 0.8f, 1);
            if (g_liquid) glassRim(inset(tr, 1), tRad * s - 1, g_specTop * 0.55f, g_specBottom * 0.5f, std::max(1.f, s));
        }
        float pw = (cw - 2 * in - gap * (perRow - 1)) / perRow;
        for (int k = 0; k < cnt; ++k) {
            int r = k / perRow, c = k % perRow;
            int i = add(K_STAGE, k, rc(cx0 + in + c * (pw + gap), y + in + r * (ph + gap), pw, ph));
            if (draw) {
                bool sel = k == n.stage, hot = i == g_hot, pressed = i == g_pressed && hot;
                const D2D1_RECT_F& rr = g_items[i].r;
                if (sel) {
                    fill(rr, ph / 2, pressed ? ACCENT_DOWN : hot ? ACCENT_HI : ACCENT);
                    if (g_liquid) glassRim(rr, ph / 2 * s, g_specTop, g_specBottom * 0.8f, std::max(1.f, s));
                } else if (hot) {
                    fill(rr, ph / 2, WHITE, (pressed ? g_hoverA + 10 : g_hoverA) / 255.f);
                }
                if (g_kbd && i == g_focus) stroke(rr, ph / 2, sel ? ON_ACCENT : ACCENT_TX, 1, 1.5f);
                D2D1_RECT_F tr = rr;
                tr.left /= s, tr.top /= s, tr.right /= s, tr.bottom /= s;
                text(std::to_wstring(n.stages[k]), 14, sel ? 1 : 0, rc(tr.left, tr.top, tr.right - tr.left, tr.bottom - tr.top),
                     sel ? ON_ACCENT : TEXT_SOFT, DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        }
        y += trackH + 14;
    }

    // switches and updates: one card
    {
        const float rh = 44;
        float top = y;
        if (draw) card(rc(cx0, top, cw, rh * 3));
        auto toggleRow = [&](Kind k, icons::Id ic, const wchar_t* label, float t) {
            if (draw && y > top) line(cx0 + 14, y, cx0 + cw - 14);
            int i = add(k, 0, rc(cx0 + 4, y + 4, cw - 8, rh - 8));
            rowBg(i, 10);
            if (draw) {
                icon(ic, 16, cx0 + 24, y + rh / 2, MUTED);
                text(label, 14, 0, rc(cx0 + 44, y, cw - 44 - 64, rh), TEXT);
                toggleSwitch(cx0 + cw - 14 - 40, y + (rh - 22) / 2, t);
            }
            y += rh;
        };
        toggleRow(K_AUTO, IC_AUTO, L"Automatic game profiles", g_tAuto);
        toggleRow(K_BATT, IC_BATTERY, L"Battery level in tray icon", g_tBatt);

        using updater::State;
        const auto& u = n.up;
        bool busy = u.state == State::Checking || u.state == State::Downloading || u.state == State::Installing;
        Kind k = u.state == State::Available ? K_UPDATE : busy ? K_NONE : K_CHECK;
        if (draw) line(cx0 + 14, y, cx0 + cw - 14);
        int i = add(k, 0, rc(cx0 + 4, y + 4, cw - 8, rh - 8));
        if (k != K_NONE) rowBg(i, 10, WHITE, k == K_UPDATE ? 0.06f : 0);
        if (draw) {
            if (u.state == State::Available) {
                icon(IC_DOWNLOAD, 16, cx0 + 24, y + rh / 2, ACCENT_TX);
                text(L"Update to Plume " + toWide(u.latest), 14, 1, rc(cx0 + 44, y, cw - 44 - 36, rh), TEXT);
                g_br->SetColor(col(ACCENT));
                g_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F((cx0 + cw - 22) * s, (y + rh / 2) * s), 4 * s, 4 * s), g_br);
            } else if (busy) {
                icon(u.state == State::Checking ? IC_SYNC : IC_DOWNLOAD, 16, cx0 + 24, y + rh / 2, MUTED);
                std::wstring t = u.state == State::Checking ? L"Checking for updates"
                                 : u.state == State::Installing ? L"Installing the update"
                                                                : L"Downloading the update";
                text(t, 14, 0, rc(cx0 + 44, y, cw - 44 - 56, rh), MUTED);
                if (u.state == State::Downloading) {
                    text(std::to_wstring(u.progress) + L"%", 13, 1, rc(cx0 + cw - 74, y, 60, rh), ACCENT_TX, DWRITE_TEXT_ALIGNMENT_TRAILING);
                    fill(rc(cx0 + 44, y + rh - 9, cw - 44 - 14, 3), 1.5f, TOGGLE_OFF);
                    fill(rc(cx0 + 44, y + rh - 9, (cw - 44 - 14) * std::max(0, std::min(100, u.progress)) / 100.f, 3), 1.5f, ACCENT);
                }
            } else {
                icon(IC_SYNC, 16, cx0 + 24, y + rh / 2, MUTED);
                text(L"Check for updates", 14, 0, rc(cx0 + 44, y, cw - 44 - 100, rh), TEXT);
                if (u.state == State::UpToDate)
                    text(L"Up to date", 12.5f, 0, rc(cx0 + cw - 114, y, 100, rh), GREEN, DWRITE_TEXT_ALIGNMENT_TRAILING);
                else if (u.state == State::Error)
                    text(L"Couldn't check", 12.5f, 0, rc(cx0 + cw - 124, y, 110, rh), RED, DWRITE_TEXT_ALIGNMENT_TRAILING, 0.9f);
            }
        }
        y += rh + 14;
    }

    // footer pills: Open Plume (the accent), Settings (the main window's Settings page) and Exit
    {
        const float bh = 40;
        float exitW = 92, gap = 8, setW = bh, openW = cw - exitW - setW - gap * 2;
        auto glassPill = [&](int idx, uint32_t hotC, float hotA, uint32_t downC, float downA) {
            const Item& it = g_items[idx];
            bool hot = idx == g_hot, pressed = idx == g_pressed && hot;
            if (pressed) fill(it.r, bh / 2, downC, downA);
            else if (hot) fill(it.r, bh / 2, hotC, hotA);
            else fill(it.r, bh / 2, WHITE, g_oled ? 0.06f : 0.05f);
            stroke(inset(it.r, 0.5f), bh / 2, WHITE, g_hairA / 255.f, 1);
            if (g_liquid) glassRim(inset(it.r, 1), bh / 2 * s - 1, g_specTop * (hot ? 0.9f : 0.7f), g_specBottom * 0.7f, std::max(1.f, s));
            if (g_kbd && idx == g_focus) stroke(it.r, bh / 2, ACCENT_TX, 1, 1.5f);
        };
        int i = add(K_OPEN, 0, rc(cx0, y, openW, bh));
        if (draw) {
            bool hot = i == g_hot;
            fill(g_items[i].r, bh / 2, i == g_pressed && hot ? ACCENT_DOWN : hot ? ACCENT_HI : ACCENT);
            if (g_liquid) glassRim(inset(g_items[i].r, 1), bh / 2 * s - 1, g_specTop, g_specBottom * 0.8f, std::max(1.f, s));
            if (g_kbd && i == g_focus) stroke(g_items[i].r, bh / 2, ON_ACCENT, 1, 1.5f);
            float tw = textWidth(L"Open Plume", 14, 1) + 22;
            float x0 = cx0 + (openW - tw) / 2;
            icon(IC_OPEN, 14, x0 + 7, y + bh / 2, ON_ACCENT), x0 += 22;
            text(L"Open Plume", 14, 1, rc(x0, y, openW, bh), ON_ACCENT);
        }
        int g = add(K_SETTINGS, 0, rc(cx0 + openW + gap, y, setW, bh));
        if (draw) {
            bool hot = g == g_hot;
            glassPill(g, WHITE, (g_hoverA + 8) / 255.f, WHITE, (g_hoverA + 18) / 255.f);
            icon(IC_GEAR, 16, cx0 + openW + gap + setW / 2, y + bh / 2, hot ? TEXT : TEXT_SOFT);
        }
        float ex = cx0 + openW + gap + setW + gap;
        int e = add(K_EXIT, 0, rc(ex, y, exitW, bh));
        if (draw) {
            bool hot = e == g_hot;
            glassPill(e, EXIT_HOT, 1, EXIT_DOWN, 1);
            float tw = textWidth(L"Exit", 14, 0) + 22;
            float x0 = ex + (exitW - tw) / 2;
            uint32_t c = hot ? RED : TEXT;
            icon(IC_POWER, 14, x0 + 7, y + bh / 2, c), x0 += 22;
            text(L"Exit", 14, 0, rc(x0, y, exitW, bh), c);
        }
        y += bh + PAD;
    }
    g_height = y;
}
// ---------------------------------------------------------------- window
POINT framePos() {  // window top-left including the shadow margin and the slide-in offset
    float off = (1 - ease(g_appear)) * 10 * s;
    float dx = g_dir == 2 ? -off : g_dir == 3 ? off : 0, dy = g_dir == 0 ? -off : g_dir == 1 ? off : 0;
    return {g_panelPos.x - (LONG)std::lround(MARGIN * s) + (LONG)dx, g_panelPos.y - (LONG)std::lround(MARGIN * s) + (LONG)dy};
}

// Paints the panel (shadow margin included) into the DIB g_mem; false if Direct2D can't draw
bool paint(int& w, int& h) {
    if (!ensureTarget()) return false;
    build(g_snap, false);
    float m = MARGIN * s;
    w = (int)std::ceil(W * s + 2 * m), h = (int)std::ceil(g_height * s + 2 * m);
    if (!ensureDib(w, h)) return false;
    RECT r{0, 0, w, h};
    if (FAILED(g_rt->BindDC(g_mem, &r))) return false;
    g_rt->BeginDraw();
    g_rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    theme::Palette tp = theme::current();
    g_liquid = tp.glass == theme::Liquid, g_oled = tp.mode == theme::Oled, g_solid = tp.glass == theme::Solid;
    g_specTop = tp.lgSpecTop, g_specBottom = tp.lgSpecBottom;
    g_hairA = tp.hairlineAlpha, g_hoverA = std::max(12, tp.hoverAlpha + 4);
    const float rad = 18 * s;
    D2D1_RECT_F panel = D2D1::RectF(m, m, m + W * s, m + g_height * s);
    // soft shadow: stacked rounded rects fading outwards
    for (int i = 10; i >= 1; --i) {
        float k = i / 10.f, grow = k * (MARGIN - 4) * s;
        D2D1_RECT_F sr = D2D1::RectF(panel.left - grow, panel.top - grow + 4 * s, panel.right + grow, panel.bottom + grow + 4 * s);
        g_br->SetColor(D2D1::ColorF(0, 0, 0, 0.035f * (1 - k) + 0.006f));
        g_rt->FillRoundedRectangle(D2D1::RoundedRect(sr, rad + grow, rad + grow), g_br);
    }
    // The panel. OLED: pure black (its pixels stay off), with only a hairline and faint rims. Dark: smoked glass over
    // the desktop (this is a per-pixel alpha layered window), opaque in Solid or when Windows' transparency is off.
    g_br->SetColor(col(g_oled ? 0x000000 : BG, g_oled || g_solid ? 1.f : 0.94f));
    g_rt->FillRoundedRectangle(D2D1::RoundedRect(panel, rad, rad), g_br);
    float pw = panel.right - panel.left, ph = panel.bottom - panel.top;
    if (g_liquid && tp.ambientAlpha > 0 && !g_oled) {
        // Glow: the main window's coloured light behind the glass (its strength follows the Glow slider; 0 = none),
        // a pool from the top left and a softer one at the bottom right
        float a = tp.ambientAlpha / 255.f;
        const Stop p1[3] = {{0.f, tp.ambient, a * 0.75f}, {0.55f, tp.ambient, a * 0.3f}, {1.f, tp.ambient, 0}};
        gradFill(panel, rad, true, D2D1::Point2F(panel.left + pw * 0.18f, panel.top + ph * 0.1f), {}, pw * 0.95f, pw * 0.85f, p1, 3);
        const Stop p2[3] = {{0.f, theme::mix(tp.ambient, 0x7FB4FF, 0.25f), a * 0.5f}, {0.6f, tp.ambient, a * 0.15f}, {1.f, tp.ambient, 0}};
        gradFill(panel, rad, true, D2D1::Point2F(panel.right - pw * 0.1f, panel.bottom - ph * 0.08f), {}, pw * 0.8f, pw * 0.7f, p2, 3);
    }
    if (g_liquid && tp.ambientAlpha > 0 && g_oled) {
        // OLED Glow: no lit areas, only a thin faint halo just inside the panel's edge (as the main window's panels)
        float a = tp.ambientAlpha / 255.f;
        g_br->SetColor(col(tp.ambient, a));
        g_rt->DrawRoundedRectangle(D2D1::RoundedRect(inset(panel, 1.5f * s), rad - 1.5f * s, rad - 1.5f * s), g_br, 1.5f * s);
        g_br->SetColor(col(tp.ambient, a * 0.45f));
        g_rt->DrawRoundedRectangle(D2D1::RoundedRect(inset(panel, 3.f * s), rad - 3 * s, rad - 3 * s), g_br, 1.5f * s);
    }
    if (tp.sheenAlpha > 0 && !g_oled) {  // faint vertical sheen at the top of the glass
        const Stop st[2] = {{0.f, tp.specular, tp.sheenAlpha / 255.f}, {1.f, tp.specular, 0}};
        gradFill(panel, rad, false, D2D1::Point2F(0, panel.top), D2D1::Point2F(0, panel.top + std::min(ph, 220 * s) * 0.55f), 0, 0, st, 2);
    }
    g_br->SetColor(col(tp.hairline, tp.popupHairlineAlpha / 255.f * (g_oled ? 0.8f : 1.f)));
    g_rt->DrawRoundedRectangle(D2D1::RoundedRect(inset(panel, 0.5f), rad - 0.5f, rad - 0.5f), g_br, 1);
    if (g_liquid) {
        // Liquid Glass edge (its strength follows the Glass strength slider): a Fresnel rim just inside the hairline,
        // the top-left specular bevel with its softer bottom-right bounce, and on Dark an accent-tinted reflection
        D2D1_RECT_F in1 = inset(panel, 1);
        g_br->SetColor(col(WHITE, tp.lgRim * (g_oled ? 0.3f : 0.5f)));
        g_rt->DrawRoundedRectangle(D2D1::RoundedRect(in1, rad - 1, rad - 1), g_br, 1.5f * s);
        glassRim(in1, rad - 1, tp.lgSpecTop * (g_oled ? 0.7f : 1.f), tp.lgSpecBottom * (g_oled ? 0.6f : 1.f), std::max(1.f, s));
        if (!g_oled) {
            g_br->SetColor(col(tp.accentText, tp.lgAccentRim * 0.45f));
            g_rt->DrawRoundedRectangle(D2D1::RoundedRect(inset(panel, 3 * s), rad - 3 * s, rad - 3 * s), g_br, 1.f);
        }
    } else if (tp.specularAlpha > 0) {  // Frosted: light catching the top edge, brightest in the middle
        const Stop st[3] = {{0.f, tp.specular, 0}, {0.5f, tp.specular, tp.specularAlpha / 255.f}, {1.f, tp.specular, 0}};
        gradLine(D2D1::Point2F(panel.left + rad * 0.6f, panel.top + 1.f), D2D1::Point2F(panel.right - rad * 0.6f, panel.top + 1.f), st, 3, 1);
    }
    g_rt->SetTransform(D2D1::Matrix3x2F::Translation(m, m));
    build(g_snap, true);
    g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    if (g_rt->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) {
        releaseDrawing();
        return false;
    }
    return true;
}
void render() {
    if (!g_wnd) return;
    int w = 0, h = 0;
    if (!paint(w, h)) return;
    POINT pos = framePos(), zero{0, 0};
    SIZE sz{w, h};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, (BYTE)std::lround(255 * ease(g_appear)), AC_SRC_ALPHA};
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(g_wnd, screen, &pos, &sz, g_mem, &zero, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

bool animating() {
    return g_appear < 1 || std::fabs(g_tAuto - (g_snap.autoSwitch ? 1.f : 0.f)) > 0.001f ||
           std::fabs(g_tBatt - (g_snap.trayBattery ? 1.f : 0.f)) > 0.001f;
}
void startAnim() {
    g_lastFrame = GetTickCount64();
    SetTimer(g_wnd, TIMER_ANIM, 10, nullptr);
}
void stepAnim() {
    ULONGLONG now = GetTickCount64();
    float dt = std::min(0.05f, (now - g_lastFrame) / 1000.f);
    g_lastFrame = now;
    auto approach = [&](float& v, float target, float speed) {
        if (v < target) v = std::min(target, v + dt * speed);
        else v = std::max(target, v - dt * speed);
    };
    approach(g_appear, 1, 1 / 0.16f);
    approach(g_tAuto, g_snap.autoSwitch ? 1.f : 0.f, 1 / 0.14f);
    approach(g_tBatt, g_snap.trayBattery ? 1.f : 0.f, 1 / 0.14f);
    render();
    if (!animating()) KillTimer(g_wnd, TIMER_ANIM);
}

void destroy(bool byDeactivate) {
    if (!g_wnd) return;
    HWND w = g_wnd;
    g_wnd = nullptr;
    if (GetCapture() == w) ReleaseCapture();
    DestroyWindow(w);
    releaseDrawing();
    g_closedAt = byDeactivate ? GetTickCount64() : 0;
}

void activate(int idx) {
    if (idx < 0 || idx >= (int)g_items.size()) return;
    Item it = g_items[idx];
    switch (it.kind) {
        case K_HEADER:
        case K_OPEN:
        case K_MORE:
            destroy(false);
            tray::command(1);
            return;
        case K_SETTINGS:
            destroy(false);
            tray::command(7);
            return;
        case K_EXIT:
            destroy(false);
            tray::command(9);
            return;
        case K_PROFILE: tray::command(1000 + it.arg, true); break;
        case K_STAGE:
            g_pendStage = it.arg;
            g_pendUntil = GetTickCount64() + 1500;
            tray::command(2000 + it.arg, true);
            break;
        case K_AUTO: tray::command(3, true); break;
        case K_BATT: tray::command(4, true); break;
        case K_UPDATE: tray::command(5, true); break;
        case K_CHECK: tray::command(6, true); break;
        default: return;
    }
    g_snap = takeSnap();  // (the updater changes its state on its own thread; the refresh timer picks that up)
    render();
    if (animating()) startAnim();
}

int hitTest(int x, int y) {
    float px = x - MARGIN * s, py = y - MARGIN * s;
    for (int i = 0; i < (int)g_items.size(); ++i)
        if (g_items[i].kind != K_NONE && inside(g_items[i].r, px, py)) return i;
    return -1;
}
bool inPanel(int x, int y) {
    float px = x - MARGIN * s, py = y - MARGIN * s;
    return px >= 0 && py >= 0 && px < W * s && py < g_height * s;
}

void moveFocus(int dir) {
    std::vector<int> nav;
    for (int i = 0; i < (int)g_items.size(); ++i)
        if (g_items[i].kind != K_NONE) nav.push_back(i);
    if (nav.empty()) return;
    int pos = -1;
    for (int i = 0; i < (int)nav.size(); ++i)
        if (nav[i] == g_focus) pos = i;
    if (pos < 0) pos = dir > 0 ? 0 : (int)nav.size() - 1;
    else pos = (pos + dir + (int)nav.size()) % (int)nav.size();
    g_focus = nav[pos];
}

LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (h != g_wnd && msg != WM_NCCREATE && msg != WM_CREATE) return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
        case WM_MOUSEMOVE: {
            if (!g_tracking) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
                TrackMouseEvent(&tme);
                g_tracking = true;
            }
            int hot = hitTest((short)LOWORD(lp), (short)HIWORD(lp));
            if (hot != g_hot || g_kbd) {
                g_hot = hot;
                g_kbd = false;
                if (hot >= 0) g_focus = hot;
                render();
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            g_tracking = false;
            if (g_hot != -1) {
                g_hot = -1;
                render();
            }
            return 0;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            if (!inPanel(x, y)) {  // the shadow counts as outside (it can overlap the tray icon: don't reopen)
                destroy(true);
                return 0;
            }
            g_pressed = hitTest(x, y);
            SetCapture(h);
            render();
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP: {
            if (GetCapture() == h) ReleaseCapture();
            int hit = hitTest((short)LOWORD(lp), (short)HIWORD(lp));
            int p = g_pressed;
            g_pressed = -1;
            if (p >= 0 && hit == p) activate(p);
            else render();
            return 0;
        }
        case WM_KEYDOWN:
            switch (wp) {
                case VK_ESCAPE: destroy(false); return 0;
                case VK_DOWN:
                case VK_TAB:
                    moveFocus(wp == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1);
                    break;
                case VK_UP: moveFocus(-1); break;
                case VK_LEFT:
                case VK_RIGHT: {
                    int d = wp == VK_RIGHT ? 1 : -1;
                    if (g_focus >= 0 && g_focus < (int)g_items.size() && g_items[g_focus].kind == K_STAGE) {
                        int n = g_focus + d;
                        if (n >= 0 && n < (int)g_items.size() && g_items[n].kind == K_STAGE) g_focus = n;
                    } else if (g_focus >= 0 && g_focus < (int)g_items.size() &&
                               (g_items[g_focus].kind == K_OPEN || g_items[g_focus].kind == K_SETTINGS ||
                                g_items[g_focus].kind == K_EXIT)) {  // the footer row: Open, Settings, Exit
                        int n = g_focus + d;
                        if (n >= 0 && n < (int)g_items.size() && (g_items[n].kind == K_OPEN || g_items[n].kind == K_SETTINGS ||
                                                                 g_items[n].kind == K_EXIT))
                            g_focus = n;
                    }
                    break;
                }
                case VK_RETURN:
                case VK_SPACE:
                    if (g_focus >= 0) activate(g_focus);
                    return 0;
                default: return 0;
            }
            g_kbd = true;
            g_hot = -1;
            render();
            return 0;
        case WM_TIMER:
            if (wp == TIMER_ANIM) stepAnim();
            else if (wp == TIMER_REFRESH) {
                // lost the foreground without a deactivate message (e.g. Windows refused to give it to us): close
                if (GetForegroundWindow() != h && GetTickCount64() - g_openedAt > 600) {
                    destroy(true);
                    return 0;
                }
                g_snap = takeSnap();
                render();
                if (animating()) startAnim();
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) destroy(true);
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_SETCURSOR:
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
            return TRUE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

UINT monitorDpi(HMONITOR mon) {
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static Fn fn = [] {
        HMODULE m = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m ? (Fn)GetProcAddress(m, "GetDpiForMonitor") : nullptr;
    }();
    UINT x = 96, y = 96;
    if (fn && SUCCEEDED(fn(mon, 0, &x, &y)) && x) return x;
    HDC dc = GetDC(nullptr);
    x = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return x ? x : 96;
}

}  // namespace

bool toggle(POINT anchor) {
    if (g_wnd) {
        destroy(false);
        return true;
    }
    if (g_closedAt && GetTickCount64() - g_closedAt < 350) {  // a click on the tray icon closed it: keep it closed
        g_closedAt = 0;
        return true;
    }
    if (!initFactories()) return false;
    static bool registered = false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = inst;
        wc.lpszClassName = L"PlumeTrayFlyout";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        if (!RegisterClassW(&wc)) return false;
        registered = true;
    }
    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    s = monitorDpi(mon) / 96.f;

    g_hot = g_pressed = g_focus = -1;
    g_kbd = g_tracking = false;
    g_appear = 0;
    g_snap = takeSnap();
    g_tAuto = g_snap.autoSwitch ? 1.f : 0.f;
    g_tBatt = g_snap.trayBattery ? 1.f : 0.f;
    for (auto& kv : g_fmt)
        if (kv.second) kv.second->Release();
    g_fmt.clear();
    release(g_ellipsis);
    // measure (text sizes need the factories only)
    g_d2d->ReloadSystemMetrics();
    build(g_snap, false);

    // place it next to the taskbar, like Windows' own flyouts
    RECT wk = mi.rcWork, mn = mi.rcMonitor;
    int pw = (int)std::lround(W * s), ph = (int)std::lround(g_height * s), gap = (int)std::lround(12 * s);
    int x = anchor.x - pw / 2, y;
    if (anchor.y >= wk.bottom || (wk.bottom < mn.bottom && anchor.y > wk.bottom - 4)) g_dir = 1;
    else if (anchor.y < wk.top || (wk.top > mn.top && anchor.y < wk.top + 4)) g_dir = 0;
    else if (anchor.x < wk.left) g_dir = 2;
    else if (anchor.x >= wk.right) g_dir = 3;
    else g_dir = anchor.y > (wk.top + wk.bottom) / 2 ? 1 : 0;  // auto-hide taskbar: open towards the middle
    if (g_dir == 1) y = std::min((int)anchor.y, (int)wk.bottom) - ph - gap;
    else if (g_dir == 0) y = std::max((int)anchor.y, (int)wk.top) + gap;
    else {
        y = anchor.y - ph + gap * 2;
        x = g_dir == 2 ? wk.left + gap : wk.right - pw - gap;
    }
    x = std::max((int)wk.left + gap, std::min(x, (int)wk.right - pw - gap));
    y = std::max((int)wk.top + gap, std::min(y, (int)wk.bottom - ph - gap));
    g_panelPos = {x, y};

    POINT fp = framePos();
    int m = (int)std::lround(MARGIN * s);
    g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"PlumeTrayFlyout", L"Plume", WS_POPUP, fp.x, fp.y,
                            pw + 2 * m, ph + 2 * m, trayHwnd, nullptr, inst, nullptr);
    if (!g_wnd) return false;
    render();
    if (!g_rt) {  // Direct2D didn't work here: let the caller show the classic menu
        HWND w = g_wnd;
        g_wnd = nullptr;
        DestroyWindow(w);
        releaseDrawing();
        return false;
    }
    ShowWindow(g_wnd, SW_SHOW);
    SetForegroundWindow(g_wnd);
    SetFocus(g_wnd);
    g_openedAt = GetTickCount64();
    SetTimer(g_wnd, TIMER_REFRESH, 500, nullptr);
    startAnim();
    return true;
}

void refresh() {
    if (!g_wnd) return;
    g_snap = takeSnap();
    render();
    if (animating()) startAnim();
}

void close() { destroy(false); }

#ifdef PLUME_STRESS
// Demo build only: the panel as it opens (fully shown), painted off screen and written as a top-down 32-bit BMP
// with premultiplied alpha, so the tray menu can be checked where no tray exists (Wine).
bool shot(const wchar_t* path, int hot) {
    if (!initFactories()) return false;
    s = 1;
    g_appear = 1;
    g_softGrad = true;  // Wine's Direct2D ignores gradients' transparency
    g_snap = takeSnap();
    g_tAuto = g_snap.autoSwitch ? 1.f : 0.f;
    g_tBatt = g_snap.trayBattery ? 1.f : 0.f;
    g_hot = hot, g_pressed = -1, g_focus = -1, g_kbd = false;
    int w = 0, h = 0;
    if (!paint(w, h)) return false;
    BITMAP bm{};
    GetObject(g_dib, sizeof bm, &bm);
    if (!bm.bmBits) return false;
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof ih, ih.biWidth = w, ih.biHeight = -h, ih.biPlanes = 1, ih.biBitCount = 32;
    fh.bfType = 0x4D42, fh.bfOffBits = sizeof fh + sizeof ih, fh.bfSize = fh.bfOffBits + (DWORD)w * h * 4;
    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&ih, sizeof ih, 1, f);
    fwrite(bm.bmBits, 4, (size_t)w * h, f);
    fclose(f);
    return true;
}
#endif

}  // namespace flyout
