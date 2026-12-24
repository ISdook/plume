// The tray menu and the small on-screen popup ("Game · 1600 DPI"), in the main window's Liquid Glass look and motion.
// Both are per-pixel-alpha windows: Direct2D paints the pane and its text into a bitmap, then softglass.h lays the
// glass over it (the edge light, the hover lens, the sliding drops), bending what is under it. Everything runs on the
// tray thread; the drawing resources only exist while one of them is on screen.
#include "app.h"
#include "updater.h"
#include "backdrop.h"
#include "theme.h"
#include "icons.h"
#include "motion.h"
#include "softglass.h"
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

theme::Palette T;       // the main window's theme, loaded for every frame
bool g_liquid = false;  // the Liquid Glass style (glass drops); Dark and OLED use plain translucent shapes
bool g_oled = false, g_solid = false;
const uint32_t WHITE = 0xFFFFFF;
void loadPalette() {
    T = theme::current();
    g_liquid = T.glass == theme::Liquid, g_oled = T.mode == theme::Oled, g_solid = T.glass == theme::Solid;
}

enum Kind { K_NONE, K_HEADER, K_PROFILE, K_MORE, K_STAGE, K_AUTO, K_BATT, K_UPDATE, K_CHECK, K_OPEN, K_SETTINGS, K_EXIT };
struct Item {
    Kind kind;
    int arg;
    D2D1_RECT_F r;  // px, from the panel's top left
    float rad;      // of the hover lens, DIPs
};

struct Snap {
    struct P {
        int id;
        std::wstring name;
        bool operator==(const P& o) const { return id == o.id && name == o.name; }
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
    bool operator==(const Snap& o) const {
        return profiles == o.profiles && activeId == o.activeId && stages == o.stages && stage == o.stage && dpi == o.dpi &&
               autoSwitch == o.autoSwitch && trayBattery == o.trayBattery && devState == o.devState && devName == o.devName &&
               via == o.via && battery == o.battery && charging == o.charging && up.state == o.up.state &&
               up.latest == o.up.latest && up.progress == o.up.progress;
    }
};

const int MAX_PROFILES = 6;
const float W = 304, PAD = 7;  // panel width and inner padding (DIPs)
const float MARGIN = 36;       // room around it for the shadow and for a drop that overshoots

HWND g_wnd = nullptr, g_popWnd = nullptr;
ID2D1Factory* g_d2d = nullptr;
IDWriteFactory* g_dw = nullptr;
ID2D1DCRenderTarget* g_rt = nullptr;
ID2D1SolidColorBrush* g_br = nullptr;
ID2D1StrokeStyle* g_round = nullptr;  // round caps and joins for icon strokes
std::map<int, IDWriteTextFormat*> g_fmt;  // by size, weight and DPI
IDWriteInlineObject* g_ellipsis = nullptr;
std::wstring g_textFont = L"Segoe UI";
ID2D1BitmapBrush* g_backBr = nullptr;  // Liquid Glass: the picture behind the glass (see backdropBrush())
ID2D1Bitmap* g_feather = nullptr;  // the header's feather (see feather())
int g_featherPx = 0, g_featherFailedPx = 0;

float s = 1;                // DPI scale of what is being painted
float g_menuS = 1;          // the menu's
POINT g_panelPos{};         // top-left of the panel on screen (pixels)
RECT g_menuMon{}, g_popMon{};  // the monitor the menu, and the popup, is on
POINT g_popPos{};           // top-left of the popup's bitmap on screen
D2D1_POINT_2F g_seed{};     // where the menu's drop swells from and drains back to (DIPs in the panel): by the tray icon
float g_height = 400;       // panel height (DIPs)
std::vector<Item> g_items;
int g_hot = -1, g_pressed = -1, g_focus = -1;
bool g_kbd = false, g_tracking = false;
bool g_shown = false, g_closing = false;
float g_mouseX = 0, g_pressX = 0;  // px in the panel
bool g_dragStage = false;
ULONGLONG g_openedAt = 0, g_closedAt = 0;
int g_pendStage = -1;
ULONGLONG g_pendUntil = 0;
Snap g_snap;

enum { TIMER_REFRESH = 1, TIMER_ANIM = 2, TIMER_HOLD = 3 };

template <class T> void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

// ---------------------------------------------------------------- motion: the same springs as the main window
struct Stage {  // the menu's springs, or the popup's
    motion::Springs sp;
    uint64_t frame = 0;
    ULONGLONG last = 0;
    float dt = 0.016f;
    bool moving = false;
    // f: how fast (rad/s), z: damping, under 1 overshoots a little
    float get(uint32_t id, float to, float f, float z, const float* from = nullptr) {
        return sp.get(id, to, theme::motionEnabled() ? f : 0.f, z, dt, frame, &moving, from);
    }
};
Stage g_menuSt, g_popSt;
Stage* g_st = &g_menuSt;
enum Spr { S_X = 1, S_Y, S_W, S_H, S_A, S_T, S_HOT, S_TICK, S_ON, S_HELD, S_PRESS, S_LX, S_LY, S_LW, S_LH, S_LA, S_LP };
uint32_t sid(Spr what, int kind = 0, int arg = 0) { return (uint32_t)what << 24 | (uint32_t)kind << 16 | (uint32_t)(arg & 0xFFFF); }
float sat(float v) { return std::clamp(v, 0.f, 1.f); }
float mixf(float a, float b, float t) { return a + (b - a) * t; }

// ---------------------------------------------------------------- drawing resources
float g_fade = 1;  // how far the content has faded in
D2D1_COLOR_F col(uint32_t c, float a = 1) {
    return D2D1::ColorF(((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, a);
}
D2D1_COLOR_F ink(uint32_t c, float a = 1) { return col(c, a * g_fade); }
D2D1_RECT_F rc(float x, float y, float w, float h) { return D2D1::RectF(x * s, y * s, (x + w) * s, (y + h) * s); }
bool inside(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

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
    int key = ((int)std::lround(size * 10) * 4 + weight) * 1024 + (int)std::lround(s * 96);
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

struct Dib {  // a 32-bit top-down bitmap with premultiplied alpha
    HDC dc = nullptr;
    HBITMAP bmp = nullptr, old = nullptr;
    uint32_t* bits = nullptr;
    int w = 0, h = 0;
    void free() {
        if (dc) {
            SelectObject(dc, old);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        *this = {};
    }
    bool ensure(int nw, int nh) {
        if (dc && nw == w && nh == h) return true;
        free();
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = nw;
        bi.bmiHeader.biHeight = -nh;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        HDC screen = GetDC(nullptr);
        dc = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
        if (!dc || !bmp) {
            if (bmp) DeleteObject(bmp);
            if (dc) DeleteDC(dc);
            *this = {};
            return false;
        }
        old = (HBITMAP)SelectObject(dc, bmp);
        w = nw, h = nh;
        return true;
    }
};
Dib g_menuDib, g_popDib;

void releaseDrawing() {
    for (auto& kv : g_fmt)
        if (kv.second) kv.second->Release();
    g_fmt.clear();
    release(g_ellipsis);
    release(g_feather);
    release(g_backBr);
    g_featherPx = g_featherFailedPx = 0;
    release(g_br);
    release(g_rt);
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
    g_br->SetColor(ink(c, a));
    g_rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad * s, rad * s), g_br);
}
void stroke(const D2D1_RECT_F& r, float rad, uint32_t c, float a = 1, float w = 1) {
    g_br->SetColor(ink(c, a));
    g_rt->DrawRoundedRectangle(D2D1::RoundedRect(r, rad * s, rad * s), g_br, w * s);
}
D2D1_RECT_F inset(const D2D1_RECT_F& r, float px) { return D2D1::RectF(r.left + px, r.top + px, r.right - px, r.bottom - px); }
D2D1_RECT_F grown(const D2D1_RECT_F& r, float dx, float dy) { return D2D1::RectF(r.left - dx, r.top - dy, r.right + dx, r.bottom + dy); }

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

// ---- glass: shapes are queued while Direct2D draws, and laid over the finished picture in that order
std::vector<softglass::Shape> g_glass;
std::vector<uint32_t> g_glassTmp;
float g_glassX = 0, g_glassY = 0;  // the content's offset in the bitmap (px)
float g_riseY = 0;                 // and how far below its place the current row still is
softglass::Shape edgeLight(const D2D1_RECT_F& r, float rad) {
    softglass::Shape g;
    g.x0 = r.left + g_glassX, g.y0 = r.top + g_glassY + g_riseY, g.x1 = r.right + g_glassX, g.y1 = r.bottom + g_glassY + g_riseY, g.radius = rad * s;
    // as lgShape() in ui.cpp; at Glass strength 0 a faint line stays, as the outline
    g.top = 0.24f + T.lgSpecTop * 1.3f, g.bottom = 0.15f + T.lgSpecBottom * 1.7f, g.rim = 0.07f + T.lgRim * 0.15f;
    g.line = 1.1f * std::max(1.f, s), g.alpha = g_fade;
    return g;
}
// A clear drop of glass over what is already drawn (glassDrop() in ui.cpp): the hover lens and the sliding part of
// the switches and the DPI stages. `fill` is how white it is, `zoom` magnifies, `bend` is how strongly the edge bends.
struct Drop {
    float fill = 0.15f, zoom = 1.f, bend = 1.f, alpha = 1.f;
};
void drop(const D2D1_RECT_F& r, float rad, const Drop& d) {
    if (d.alpha <= 0.01f || r.right - r.left < 1 || r.bottom - r.top < 1) return;
    float hh = (r.bottom - r.top) / 2;
    rad = std::min({rad, hh / s, (r.right - r.left) / 2 / s});
    if (!g_liquid) {
        fill(r, rad, WHITE, sat(d.fill > 0.5f ? d.fill : std::max(d.fill, 0.12f)) * d.alpha);
        if (d.fill < 0.9f) stroke(inset(r, 0.5f), rad, T.hairline, T.popupHairlineAlpha / 255.f * d.alpha);
        return;
    }
    softglass::Shape g = edgeLight(r, rad);
    g.bezel = std::min(hh * 0.55f, 12 * s);
    g.refract = g.bezel * 1.25f * d.bend * (0.45f + 0.55f * std::min(1.f, T.lgStrength));
    // a wide drop magnifies less, so what is near its ends isn't pushed out of it
    g.zoom = std::min(d.zoom, 1 + 10 * s / (r.right - r.left)), g.fill = sat(d.fill), g.line = 0.95f * std::max(1.f, s), g.alpha = d.alpha * g_fade;
    float k = mixf(1.f, 0.35f, g.fill) * mixf(0.55f, 1.f, sat(d.bend));
    g.top *= k, g.bottom *= k, g.rim *= k;
    g.shadow = 0.16f * sat(d.fill + d.bend * 0.5f), g.shadowR = 3 * s;
    g_glass.push_back(g);
}
// Liquid Glass: the picture behind the glass (backdrop.h), laid out the way the wallpaper fills the screen, so the menu
// looks like clear glass over the desktop.
int g_backW = 0, g_backH = 0;
uint32_t g_backGen = 0;
RECT g_screen{};  // the monitor, in px from the bitmap's top left
bool backdropBrush() {
    uint32_t gen = 0;
    std::shared_ptr<const backdrop::Image> im = backdrop::get(&gen);
    if (!im) return false;
    if (g_backBr && gen == g_backGen) return true;
    release(g_backBr);
    ID2D1Bitmap* bm = nullptr;
    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    if (FAILED(g_rt->CreateBitmap(D2D1::SizeU(im->w, im->h), im->px.data(), im->w * 4, &bp, &bm))) return false;
    g_rt->CreateBitmapBrush(bm, &g_backBr);  // (edges repeat outwards, linear sampling)
    release(bm);
    g_backGen = gen, g_backW = im->w, g_backH = im->h;
    return g_backBr != nullptr;
}
// The pane a menu or popup is drawn on (r in the bitmap's px): its shadow, smoke or picture, Glow and edge.
void pane(const D2D1_RECT_F& r, float rad) {
    // Dark lets a little of the desktop through (Windows can't blur behind this kind of window); OLED is pure black
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, rad * s, rad * s);
    bool plain = g_solid || g_liquid;
    g_br->SetColor(ink(g_oled ? 0x000000 : plain ? T.popup : theme::mix(T.bg, T.popup, 0.5f), g_oled || plain ? 1.f : 0.95f));
    g_rt->FillRoundedRectangle(rr, g_br);
    float w = r.right - r.left, h = r.bottom - r.top;
    if (g_liquid && backdropBrush()) {
        float sw = (float)std::max(1L, g_screen.right - g_screen.left), sh = (float)std::max(1L, g_screen.bottom - g_screen.top);
        float k = std::max(sw / g_backW, sh / g_backH);
        g_backBr->SetTransform(D2D1::Matrix3x2F(k, 0, 0, k, g_screen.left + (sw - g_backW * k) / 2, g_screen.top + (sh - g_backH * k) / 2));
        g_rt->FillRoundedRectangle(rr, g_backBr);
        g_br->SetColor(ink(T.lgPopupTint, T.lgPopupTintA));
        g_rt->FillRoundedRectangle(rr, g_br);
    }
    if (g_liquid && T.ambientAlpha > 0) {  // Glow: the main window's light behind the glass, from the top left and the bottom right
        float a = T.ambientAlpha / 255.f;
        const Stop p1[3] = {{0.f, T.ambient, a * 0.7f}, {0.55f, T.ambient, a * 0.28f}, {1.f, T.ambient, 0}};
        gradFill(r, rad * s, true, D2D1::Point2F(r.left + w * 0.18f, r.top + h * 0.1f), {}, w * 0.95f, w * 0.85f, p1, 3);
        const Stop p2[2] = {{0.f, T.ambient, a * 0.4f}, {1.f, T.ambient, 0}};
        gradFill(r, rad * s, true, D2D1::Point2F(r.right - w * 0.1f, r.bottom - h * 0.08f), {}, w * 0.8f, w * 0.7f, p2, 2);
    }
    if (!g_liquid) stroke(inset(r, 0.5f), rad, T.hairline, T.popupHairlineAlpha / 255.f);
    softglass::Shape g = edgeLight(r, rad);
    if (!g_liquid) g.top = g.bottom = g.rim = 0;
    else g.lift = 0.045f * (0.4f + 0.6f * T.lgStrength), g.bezel = 26 * s;
    g.shadow = 0.42f, g.shadowR = 8 * s;
    g_glass.push_back(g);
}
void layGlass(const Dib& d) {
    GdiFlush();
    for (const softglass::Shape& g : g_glass) softglass::draw({d.bits, d.w, d.h}, g, g_glassTmp);
    g_glass.clear();
}

void text(const std::wstring& t, float size, int weight, const D2D1_RECT_F& r, uint32_t c,
          DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING, float a = 1) {
    IDWriteTextFormat* f = fmt(size, weight);
    if (!f) return;
    f->SetTextAlignment(al);
    g_br->SetColor(ink(c, a));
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
    g_br->SetColor(ink(c, a));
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
void battery(float x, float y, int pct, uint32_t c) {  // 20 x 10 body + nub
    stroke(rc(x, y, 18, 10), 2.5f, c, 0.9f, 1.3f);
    fill(rc(x + 18.5f, y + 3, 2, 4), 1, c, 0.9f);
    float w = 14 * std::max(0, std::min(100, pct)) / 100.f;
    if (w > 0.5f) fill(rc(x + 2, y + 2, w, 6), 1.2f, c);
}

// ---------------------------------------------------------------- the menu: layout + paint (one pass)
// A single pane, as every menu in the main window: rows with a tick in front of the chosen one, small grey notes, thin
// lines between groups, a segmented control for the DPI stages, switches and pill buttons. With draw=false it only
// computes g_items and the panel height.
void build(const Snap& n, bool draw) {
    g_items.clear();
    float y = PAD;
    int order = 0;  // rows rise into place one after the other as the menu opens
    auto add = [&](Kind k, int arg, D2D1_RECT_F r, float rad) {
        g_items.push_back({k, arg, r, rad});
        return (int)g_items.size() - 1;
    };
    auto rise = [&] {
        g_riseY = draw ? std::round((1 - g_fade) * (6 + order * 3.5f) * s) : 0.f;
        if (draw) g_rt->SetTransform(D2D1::Matrix3x2F::Translation(g_glassX, g_glassY + g_riseY));
        ++order;
    };
    auto hotness = [&](int i) {  // 0..1: how lit a row is, from the pointer or the keyboard
        const Item& it = g_items[i];
        return sat(g_st->get(sid(S_HOT, it.kind, it.arg), i == g_hot || (g_kbd && i == g_focus) ? 1.f : 0.f, 20.f, 0.7f));
    };
    auto note = [&](const wchar_t* left, const std::wstring& right) {
        rise();
        if (draw) {
            text(left, 12, 0, rc(PAD + 11, y, 150, 22), T.muted);
            if (!right.empty()) text(right, 12, 0, rc(W - PAD - 11 - 170, y, 170, 22), T.muted, DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        y += 24;
    };
    auto line = [&] {
        if (draw) {
            g_br->SetColor(ink(WHITE, 0.16f));
            float ly = std::round((y + 5) * s), lh = std::max(1.f, std::floor(s));
            g_rt->FillRectangle(D2D1::RectF((PAD + 9) * s, ly, (W - PAD - 9) * s, ly + lh), g_br);
        }
        y += 11;
    };
    // one row of a menu: label from x = 32 (room for the tick) or from the left edge, a grey hint on the right
    auto row = [&](Kind k, int arg, const std::wstring& label, bool ticked, bool indent, const std::wstring& hint, uint32_t hintC, float h) {
        rise();
        int i = add(k, arg, rc(PAD, y, W - 2 * PAD, h), 12);
        if (draw) {
            float hv = k == K_NONE ? 0.f : hotness(i);
            float ck = g_st->get(sid(S_TICK, k, arg), ticked ? 1.f : 0.f, 18.f, 0.55f);
            if (ck > 0.02f) icon(icons::Check, 15 * std::min(ck, 1.2f), PAD + 17, y + h / 2, T.text, sat(ck));
            float hw = hint.empty() ? 0 : textWidth(hint, 12.5f, 0) + 8;
            float x = PAD + (indent ? 32 : 11) + hv * 2;
            text(label, 14, ticked ? 1 : 0, rc(x, y, W - PAD - 11 - hw - x, h), theme::mix(T.textSoft, T.text, std::max(hv, sat(ck))));
            if (hw > 0) text(hint, 12.5f, 0, rc(W - PAD - 11 - hw, y, hw, h), hintC, DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        y += h;
        return i;
    };

    // header: the feather, name, mouse, battery
    {
        rise();
        int i = add(K_HEADER, 0, rc(PAD, y, W - 2 * PAD, 52), 13);
        if (draw) {
            hotness(i);
            int fp = (int)std::lround(28 * s);
            if (ID2D1Bitmap* fb = feather(fp)) {
                float fx = std::round((PAD + 9) * s), fy = std::round((y + 26) * s - fp / 2.f);
                g_rt->DrawBitmap(fb, D2D1::RectF(fx, fy, fx + fp, fy + fp), g_fade, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            } else {
                icon(icons::Mark, 24, PAD + 23, y + 26, T.text);
            }
            std::wstring sub = n.devName.empty() ? L"Logitech mouse" : n.devName;
            uint32_t subC = T.muted;
            if (n.devState == DeviceStatus::Waiting) sub = L"Waiting for the mouse", subC = T.amber;
            else if (n.devState != DeviceStatus::Connected) sub = L"No mouse connected";
            float right = W - PAD - 11;
            if (n.devState == DeviceStatus::Connected && n.battery >= 0) {
                // colour only when it means something: low battery or charging
                uint32_t bc = n.charging ? T.green : n.battery <= 15 ? T.red : n.battery <= 35 ? T.amber : T.textSoft;
                std::wstring pct = std::to_wstring(n.battery) + L"%";
                float tw = textWidth(pct, 13, 0), pw = tw + 26 + (n.charging ? 14 : 0);
                float px = right - pw, py = y + 14, tx = px + 26;
                battery(px, py + 7, n.battery, bc);
                if (n.charging) icon(icons::Bolt, 12, tx + 5, py + 12, bc), tx += 14;
                text(pct, 13, 0, rc(tx, py, tw + 4, 24), bc);
                right = px - 10;
            }
            text(L"Plume", 15.5f, 1, rc(PAD + 47, y + 6, right - PAD - 47, 21), T.text);
            text(sub, 12.5f, 0, rc(PAD + 47, y + 26, right - PAD - 47, 18), subC);
        }
        y += 52;
    }
    line();

    // profiles
    note(L"Profile", n.autoSwitch ? L"Follows your games" : L"");
    {
        int count = (int)n.profiles.size(), shown = count > MAX_PROFILES ? MAX_PROFILES - 1 : count;
        std::vector<int> pick;
        for (int i = 0; i < count; ++i) pick.push_back(i);
        for (int i = shown; i < count && shown > 0; ++i)  // keep the active profile visible when the list is cut
            if (n.profiles[i].id == n.activeId) std::swap(pick[shown - 1], pick[i]);
        for (int k = 0; k < shown; ++k) {
            const auto& p = n.profiles[pick[k]];
            row(K_PROFILE, pick[k], p.name, p.id == n.activeId, true, L"", 0, 33);
        }
        if (shown < count) row(K_MORE, 0, L"All profiles", false, true, std::to_wstring(count), T.muted, 33);
    }
    line();

    // DPI stages: a pill track with a drop of glass over the current one, which can be dragged along it
    if (!n.stages.empty()) {
        note(L"DPI", n.dpi ? std::to_wstring(n.dpi) : L"");
        rise();
        int cnt = (int)n.stages.size(), per = std::min(cnt, 5), rows = (cnt + per - 1) / per;
        const float in = 3, ph = 28;
        float x0 = PAD + 4, tw = W - 2 * x0, th = rows * ph + 2 * in, iw = (tw - 2 * in) / per;
        if (draw) fill(rc(x0, y, tw, th), rows == 1 ? th / 2 : 17, T.tint, T.fieldAlpha / 255.f);
        int first = (int)g_items.size();
        for (int k = 0; k < cnt; ++k) add(K_STAGE, k, rc(x0 + in + iw * (k % per), y + in + ph * (k / per), iw, ph), ph / 2);
        if (draw) {
            bool has = n.stage >= 0 && n.stage < cnt, held = g_pressed >= first && g_pressed < first + cnt;
            int cur = has ? n.stage : 0;
            bool drag = g_dragStage && held && rows == 1;
            float tx = drag ? std::clamp((g_mouseX / s - x0 - in) / iw - 0.5f, 0.f, per - 1.f) : (float)(cur % per);
            float l = g_st->get(sid(S_HELD, K_STAGE), held && (drag || g_pressed == first + cur) ? 1.f : 0.f, 20.f, 0.6f);
            float px = g_st->get(sid(S_X, K_STAGE), tx, drag ? 34.f : 19.f, 0.66f);
            float py = g_st->get(sid(S_Y, K_STAGE), (float)(cur / per), 19.f, 0.66f);
            float pa = g_st->get(sid(S_A, K_STAGE), has ? 1.f : 0.f, 22.f, 1.f);
            float st = motion::stretch(g_st->sp.vel(sid(S_X, K_STAGE)) * iw, 0.028f, 30.f), go = sat(st / 12 + l), g = go * 4;
            Drop d;
            d.fill = mixf(0.17f, 0.04f, go), d.zoom = 1 + 0.1f * go, d.bend = 0.35f + 0.65f * go, d.alpha = sat(pa);
            D2D1_RECT_F dr = grown(rc(x0 + in + px * iw, y + in + py * ph, iw, ph), (st + g) / 2 * s, (g - st * 0.12f) * s);
            if (!g_liquid) drop(dr, 99, d);
            for (int k = 0; k < cnt; ++k) {
                float hv = hotness(first + k);
                float on = sat(1 - std::hypot(px - k % per, py - k / per) / 0.6f) * sat(pa);
                text(std::to_wstring(n.stages[k]), 13.5f, 1, rc(x0 + in + iw * (k % per), y + in + ph * (k / per), iw, ph),
                     theme::mix(T.muted, T.text, std::max(on, 0.5f * hv)), DWRITE_TEXT_ALIGNMENT_CENTER);
                if (g_kbd && g_focus == first + k) stroke(inset(g_items[first + k].r, s), ph / 2 - 1, T.accentText, 1, 1.5f);
            }
            if (g_liquid) drop(dr, 99, d);
        }
        y += th + 5;
        line();
    }

    // switches
    auto toggleRow = [&](Kind k, const wchar_t* label, bool on) {
        const float h = 36, tw = 38, th = 22;
        int i = row(k, 0, label, false, false, L"", 0, h);
        if (!draw) return;
        float t = g_st->get(sid(S_ON, k), on ? 1.f : 0.f, 22.f, 0.62f), c = sat(t);
        float l = g_st->get(sid(S_HELD, k), i == g_pressed && i == g_hot ? 1.f : 0.f, 20.f, 0.6f);
        float x = W - PAD - 9 - tw, ty = y - h + (h - th) / 2;
        fill(rc(x, ty, tw, th), th / 2, T.tint, 0.17f);
        if (c > 0) fill(rc(x, ty, tw, th), th / 2, T.accent, 0.94f * c);
        if (T.accentEdge && c > 0) stroke(rc(x, ty, tw, th), th / 2, T.accentBorder, c);
        float st = motion::stretch(g_st->sp.vel(sid(S_ON, k)), 0.9f, 8.f);
        float kh = th - 6 + l * 9 - st * 0.3f, kw = th - 1 + l * 14 + st;
        float kx = x + 3 + (th - 1) / 2 + t * (tw - th - 5), ky = ty + th / 2;
        Drop d;
        d.fill = g_liquid ? 1 - sat(l) * 0.94f : 1.f, d.zoom = 1 + l * 0.12f, d.bend = sat(l);
        drop(rc(kx - kw / 2, ky - kh / 2, kw, kh), 99, d);
    };
    toggleRow(K_AUTO, L"Automatic game profiles", n.autoSwitch);
    toggleRow(K_BATT, L"Battery level in tray icon", n.trayBattery);

    // updates
    {
        using updater::State;
        const auto& u = n.up;
        const float h = 33;
        if (u.state == State::Available) {
            row(K_UPDATE, 0, L"Update to Plume " + toWide(u.latest), false, false, L"", 0, h);
            if (draw) fill(rc(W - PAD - 22, y - h / 2 - 4, 8, 8), 4, T.accent);
        } else if (u.state == State::Downloading) {
            row(K_NONE, 0, L"Downloading the update", false, false, std::to_wstring(u.progress) + L"%", T.accentText, h);
            if (draw) {
                float bw = W - 2 * PAD - 22;
                fill(rc(PAD + 11, y - 4, bw, 3), 1.5f, T.tint, 0.17f);
                fill(rc(PAD + 11, y - 4, bw * std::clamp(u.progress, 0, 100) / 100.f, 3), 1.5f, T.accent);
            }
        } else if (u.state == State::Checking || u.state == State::Installing) {
            row(K_NONE, 0, u.state == State::Checking ? L"Checking for updates\u2026" : L"Installing the update\u2026", false, false, L"", 0, h);
        } else {
            bool ok = u.state == State::UpToDate, bad = u.state == State::Error;
            row(K_CHECK, 0, L"Check for updates", false, false, ok ? L"Up to date" : bad ? L"Couldn't check" : L"", ok ? T.green : T.red, h);
        }
    }
    line();

    // footer pills: Open Plume (the accent), Settings (the main window's Settings page) and Exit
    {
        rise();
        const float h = 34, gap = 6, x0 = PAD + 4, exitW = 70, setW = h, openW = W - 2 * x0 - exitW - setW - 2 * gap;
        auto pill = [&](Kind k, float x, float w, uint32_t c, float a) {
            int i = add(k, 0, rc(x, y, w, h), h / 2);
            if (!draw) return 0.f;
            float hv = hotness(i), p = g_st->get(sid(S_PRESS, k), i == g_pressed && i == g_hot ? 1.f : 0.f, 30.f, 0.4f);
            D2D1_RECT_F r = grown(rc(x, y, w, h), -w * 0.02f * p * s, -h * 0.04f * p * s);
            fill(r, h / 2, c, a + 0.05f * hv);
            if (g_liquid) {
                softglass::Shape g = edgeLight(r, h / 2);
                g.top *= 0.55f, g.bottom *= 0.55f, g.rim *= 0.55f;
                g_glass.push_back(g);
            }
            return hv;
        };
        float hv = pill(K_OPEN, x0, openW, T.accent, 0.94f);
        if (draw) text(L"Open Plume", 14, 1, rc(x0, y, openW, h), T.onAccent, DWRITE_TEXT_ALIGNMENT_CENTER);
        hv = pill(K_SETTINGS, x0 + openW + gap, setW, WHITE, 0.13f);
        if (draw) icon(icons::Gear, 16, x0 + openW + gap + setW / 2, y + h / 2, theme::mix(T.textSoft, T.text, hv));
        hv = pill(K_EXIT, x0 + openW + setW + 2 * gap, exitW, WHITE, 0.13f);
        if (draw) text(L"Exit", 14, 0, rc(x0 + openW + setW + 2 * gap, y, exitW, h), theme::mix(T.text, T.red, hv), DWRITE_TEXT_ALIGNMENT_CENTER);
        y += h + 4 + PAD;
    }
    g_height = y;
    g_riseY = 0;
}

// The hover lens: one drop of glass that appears on the row under the pointer, flows to the next one, stretches with
// its speed and squashes on a press.
void lens() {
    int i = g_kbd ? g_focus : g_hot;
    bool on = !g_closing && i >= 0 && i < (int)g_items.size() && g_items[i].kind != K_NONE && g_items[i].kind != K_STAGE;
    float a = g_st->sp.value(sid(S_LA), 0);
    static D2D1_RECT_F to{};
    static float rad = 12;
    if (on) {
        to = g_items[i].r, rad = g_items[i].rad;
        if (a < 0.03f) {  // it shows up in place, a little smaller
            float cx = (to.left + to.right) / 2 / s, cy = (to.top + to.bottom) / 2 / s;
            g_st->sp.snap(sid(S_LX), cx, g_st->frame), g_st->sp.snap(sid(S_LY), cy, g_st->frame);
            g_st->sp.snap(sid(S_LW), (to.right - to.left) / s * 0.94f, g_st->frame), g_st->sp.snap(sid(S_LH), (to.bottom - to.top) / s * 0.8f, g_st->frame);
        }
    }
    bool down = on && g_pressed == i && g_hot == i;
    float p = g_st->get(sid(S_LP), down ? 1.f : 0.f, 30.f, 0.45f);
    float x = g_st->get(sid(S_LX), (to.left + to.right) / 2 / s, 24.f, 0.74f), y = g_st->get(sid(S_LY), (to.top + to.bottom) / 2 / s, 24.f, 0.74f);
    float w = g_st->get(sid(S_LW), (to.right - to.left) / s, 22.f, 0.62f), h = g_st->get(sid(S_LH), (to.bottom - to.top) / s, 22.f, 0.62f);
    a = g_st->get(sid(S_LA), on ? 1.f : 0.f, on ? 22.f : 16.f, 1.f);
    if (a <= 0.01f) return;
    float sx = motion::stretch(g_st->sp.vel(sid(S_LX)), 0.022f, 26.f), sy = motion::stretch(g_st->sp.vel(sid(S_LY)), 0.022f, 16.f);
    w = (w + sx - sy * 0.5f) * (1 - 0.045f * p), h = (h + sy - sx * 0.2f) * (1 - 0.11f * p);
    Drop d;
    d.fill = 0.045f + 0.05f * p, d.zoom = 1.03f + 0.08f * p, d.bend = 0.42f, d.alpha = sat(a);
    D2D1_RECT_F r = rc(x - w / 2, y - h / 2, w, h);
    drop(r, rad, d);
    if (g_kbd && on) stroke(r, rad, T.accentText, 1, 1.5f);
}

// Paints one frame of the menu into g_menuDib; `alpha` is how visible the whole window is. False if Direct2D can't draw.
bool paintMenu(float& alpha) {
    if (!ensureTarget()) return false;
    s = g_menuS, g_st = &g_menuSt, g_fade = 1, g_glassX = g_glassY = 0;
    loadPalette();
    build(g_snap, false);
    float m = std::round(MARGIN * s);
    if (!g_menuDib.ensure((int)std::ceil(W * s + 2 * m), (int)std::ceil(g_height * s + 2 * m))) return false;
    RECT r{0, 0, g_menuDib.w, g_menuDib.h};
    if (FAILED(g_rt->BindDC(g_menuDib.dc, &r))) return false;
    // the pane swells out of a drop by the tray icon, and drains back into it
    const float seedD = 26, zero = 0;
    float sx = g_seed.x - seedD / 2, sy = g_seed.y - seedD / 2, f = g_closing ? 26.f : 19.f, z = g_closing ? 1.f : 0.72f;
    float x = g_st->get(sid(S_X), g_closing ? sx : 0.f, f, z, &sx), y = g_st->get(sid(S_Y), g_closing ? sy : 0.f, f * 0.96f, z, &sy);
    float w = g_st->get(sid(S_W), g_closing ? seedD : W, f, z, &seedD), h = g_st->get(sid(S_H), g_closing ? seedD : g_height, f * 0.9f, z, &seedD);
    alpha = sat(g_st->get(sid(S_A), g_closing ? 0.f : 1.f, g_closing ? 15.f : 34.f, 1.f, &zero));
    float ta = sat(g_st->get(sid(S_T), g_closing ? 0.f : 1.f, g_closing ? 40.f : 13.f, 1.f, &zero));
    w = std::max(w, 8.f), h = std::max(h, 8.f);
    D2D1_RECT_F pr = D2D1::RectF(m + x * s, m + y * s, m + (x + w) * s, m + (y + h) * s);

    g_rt->BeginDraw();
    g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    g_rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    g_glass.clear();
    g_screen = g_menuMon;
    OffsetRect(&g_screen, (int)m - g_panelPos.x, (int)m - g_panelPos.y);
    pane(pr, std::min({18.f, w / 2, h / 2}));
    if (ta > 0.01f) {
        g_fade = ta;
        g_rt->PushAxisAlignedClip(inset(pr, 1), D2D1_ANTIALIAS_MODE_ALIASED);
        g_glassX = std::round(m + x * s), g_glassY = std::round(m + y * s);
        if (!g_liquid) g_rt->SetTransform(D2D1::Matrix3x2F::Translation(g_glassX, g_glassY)), lens();
        build(g_snap, true);
        g_rt->SetTransform(D2D1::Matrix3x2F::Translation(g_glassX, g_glassY));
        if (g_liquid) lens();
        for (size_t i = 1; i < g_glass.size(); ++i)  // all but the pane itself stay inside it while it grows
            g_glass[i].cx0 = pr.left, g_glass[i].cy0 = pr.top, g_glass[i].cx1 = pr.right, g_glass[i].cy1 = pr.bottom;
        g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
        g_rt->PopAxisAlignedClip();
        g_fade = 1;
    }
    if (g_rt->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) {
        releaseDrawing();
        return false;
    }
    layGlass(g_menuDib);
    return true;
}

// ---------------------------------------------------------------- the popup: a glass pill that swells up near the bottom of the screen
std::wstring g_popText;
float g_popS = 1;
bool g_popShown = false, g_popLeaving = false;
const float kPopH = 40, kPopMaxW = 560;
bool paintPopup(float& alpha) {
    if (!ensureTarget()) return false;
    s = g_popS, g_st = &g_popSt, g_fade = 1, g_glassX = g_glassY = 0;
    loadPalette();
    float m = std::round(MARGIN * s);
    if (!g_popDib.ensure((int)std::ceil(kPopMaxW * s + 2 * m), (int)std::ceil(kPopH * s + 2 * m))) return false;
    RECT r{0, 0, g_popDib.w, g_popDib.h};
    if (FAILED(g_rt->BindDC(g_popDib.dc, &r))) return false;
    const float seed = 26, zero = 0, low = 16;
    float tw = std::min(textWidth(g_popText, 15.5f, 1) + 1, kPopMaxW - 44), full = std::max(tw + 44, 120.f);
    float w = g_st->get(sid(S_W), g_popLeaving ? full * 0.8f : full, 15.f, 0.68f, &seed);
    float h = g_st->get(sid(S_H), kPopH, 17.f, 0.6f, &seed);
    float dy = g_st->get(sid(S_Y), g_popLeaving ? low : 0.f, 15.f, 0.68f, &low);
    alpha = sat(g_st->get(sid(S_A), g_popLeaving ? 0.f : 1.f, g_popLeaving ? 15.f : 24.f, 1.f, &zero));
    float ta = sat(g_st->get(sid(S_T), g_popLeaving ? 0.f : 1.f, 15.f, 1.f, &zero));
    float cx = g_popDib.w / 2.f, cy = m + (kPopH / 2 + dy) * s;
    D2D1_RECT_F pr = D2D1::RectF(cx - w / 2 * s, cy - h / 2 * s, cx + w / 2 * s, cy + h / 2 * s);
    g_rt->BeginDraw();
    g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    g_rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    g_glass.clear();
    g_screen = g_popMon;
    OffsetRect(&g_screen, -g_popPos.x, -g_popPos.y);
    pane(pr, std::min(w, h) / 2);
    g_fade = ta;
    g_rt->PushAxisAlignedClip(inset(pr, 6 * s), D2D1_ANTIALIAS_MODE_ALIASED);
    text(g_popText, 15.5f, 1, D2D1::RectF(cx - tw / 2 * s - 2, pr.top, cx + tw / 2 * s + 2, pr.bottom), T.text, DWRITE_TEXT_ALIGNMENT_CENTER);
    g_rt->PopAxisAlignedClip();
    g_fade = 1;
    if (g_rt->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) {
        releaseDrawing();
        return false;
    }
    layGlass(g_popDib);
    return true;
}

// ---------------------------------------------------------------- windows
void present(HWND w, const Dib& d, POINT pos, float alpha) {
    POINT zero{0, 0};
    SIZE sz{d.w, d.h};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, (BYTE)std::lround(255 * alpha), AC_SRC_ALPHA};
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(w, screen, &pos, &sz, d.dc, &zero, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}
void beginFrame(Stage& st, float dt) {
    ++st.frame, st.dt = dt, st.moving = false;
    st.sp.gc(st.frame, 240);
}
// the time since the last frame while something moves; after a pause it counts as one ordinary step
float frameTime(Stage& st) {
    ULONGLONG now = GetTickCount64(), d = now - st.last;
    st.last = now;
    return st.moving ? std::clamp<ULONGLONG>(d, 1, 34) / 1000.f : 0.016f;
}

void destroyNow() {
    g_shown = g_closing = false;
    HWND w = g_wnd;
    g_wnd = nullptr;
    if (w) {
        if (GetCapture() == w) ReleaseCapture();
        DestroyWindow(w);
    }
    g_menuDib.free();
    g_menuSt.sp.clear();
    if (!g_popShown) releaseDrawing();
}
// one frame, and a timer for the next one while something still moves
void menuFrame() {
    if (!g_wnd) return;
    beginFrame(g_menuSt, frameTime(g_menuSt));
    float alpha = 0;
    if (!paintMenu(alpha)) {
        if (g_closing) destroyNow();
        return;
    }
    if (g_closing && alpha <= 0.03f) {
        destroyNow();
        return;
    }
    int m = (int)std::lround(MARGIN * g_menuS);
    present(g_wnd, g_menuDib, {g_panelPos.x - m, g_panelPos.y - m}, alpha);
    if (g_menuSt.moving) SetTimer(g_wnd, TIMER_ANIM, 10, nullptr);
    else KillTimer(g_wnd, TIMER_ANIM);
}
void destroy(bool byDeactivate) {
    if (!g_shown || g_closing) return;
    g_closedAt = byDeactivate ? GetTickCount64() : 0;
    g_hot = g_pressed = -1, g_kbd = false;
    if (!theme::motionEnabled()) {
        destroyNow();
        return;
    }
    g_closing = true;
    if (!g_wnd) return;
    KillTimer(g_wnd, TIMER_REFRESH);
    if (GetCapture() == g_wnd) ReleaseCapture();
    // while it drains away, clicks go to what is under it
    SetWindowLongPtrW(g_wnd, GWL_EXSTYLE, GetWindowLongPtrW(g_wnd, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
    menuFrame();
}

void activate(int idx) {
    if (idx < 0 || idx >= (int)g_items.size()) return;
    Item it = g_items[idx];
    auto leave = [](int cmd) {
        bool real = g_wnd != nullptr;
        destroy(false);
        if (real) tray::command(cmd);
    };
    switch (it.kind) {
        case K_HEADER:
        case K_OPEN:
        case K_MORE: leave(1); return;
        case K_SETTINGS: leave(7); return;
        case K_EXIT: leave(9); return;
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
}

int hitTest(float px, float py) {
    if (g_closing) return -1;
    for (int i = 0; i < (int)g_items.size(); ++i)
        if (g_items[i].kind != K_NONE && inside(g_items[i].r, px, py)) return i;
    return -1;
}
// pointer input, in px from the panel's top left
bool pointerMove(float x, float y) {  // true: something changed
    g_mouseX = x;
    bool stage = g_pressed >= 0 && g_pressed < (int)g_items.size() && g_items[g_pressed].kind == K_STAGE;
    if (stage && !g_dragStage && std::fabs(x - g_pressX) > 4 * g_menuS) g_dragStage = true;
    int hot = hitTest(x, y);
    if (hot == g_hot && !g_kbd) return g_dragStage;
    g_hot = hot;
    g_kbd = false;
    if (hot >= 0) g_focus = hot;
    return true;
}
void pointerDown(float x, float y) {
    pointerMove(x, y);
    g_pressed = hitTest(x, y), g_pressX = x, g_dragStage = false;
}
void pointerUp(float x, float y) {
    int p = g_pressed, hit = hitTest(x, y);
    bool drag = g_dragStage;
    g_pressed = -1, g_dragStage = false;
    if (drag && p >= 0) {  // the DPI drop was dragged: the stage it was let go over
        for (int i = 0; i < (int)g_items.size(); ++i) {
            const Item& it = g_items[i];
            if (it.kind != K_STAGE) continue;
            bool last = i + 1 >= (int)g_items.size() || g_items[i + 1].kind != K_STAGE;
            if (x < it.r.right || last) {
                if (it.arg != g_snap.stage) activate(i);
                break;
            }
        }
    } else if (p >= 0 && hit == p) {
        activate(p);
    }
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
    float mx = (short)LOWORD(lp) - std::round(MARGIN * g_menuS), my = (short)HIWORD(lp) - std::round(MARGIN * g_menuS);
    if (g_closing && msg != WM_TIMER) return msg == WM_MOUSEACTIVATE ? MA_NOACTIVATE : DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
        case WM_MOUSEMOVE:
            if (!g_tracking) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
                TrackMouseEvent(&tme);
                g_tracking = true;
            }
            if (pointerMove(mx, my)) menuFrame();
            return 0;
        case WM_MOUSELEAVE:
            g_tracking = false;
            if (g_hot != -1) {
                g_hot = -1;
                menuFrame();
            }
            return 0;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
            // the shadow counts as outside (it can overlap the tray icon: don't reopen)
            if (mx < 0 || my < 0 || mx >= W * g_menuS || my >= g_height * g_menuS) {
                destroy(true);
                return 0;
            }
            pointerDown(mx, my);
            SetCapture(h);
            menuFrame();
            return 0;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
            if (GetCapture() == h) ReleaseCapture();
            pointerUp(mx, my);
            menuFrame();
            return 0;
        case WM_KEYDOWN:
            switch (wp) {
                case VK_ESCAPE: destroy(false); return 0;
                case VK_DOWN:
                case VK_TAB:
                    moveFocus(wp == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1);
                    break;
                case VK_UP: moveFocus(-1); break;
                case VK_LEFT:
                case VK_RIGHT: {  // along the DPI stages, or the buttons at the bottom
                    int n = g_focus + (wp == VK_RIGHT ? 1 : -1), c = (int)g_items.size();
                    auto group = [](Kind k) { return k == K_STAGE ? 1 : k == K_OPEN || k == K_SETTINGS || k == K_EXIT ? 2 : 0; };
                    if (g_focus >= 0 && g_focus < c && n >= 0 && n < c && group(g_items[g_focus].kind) &&
                        group(g_items[g_focus].kind) == group(g_items[n].kind))
                        g_focus = n;
                    break;
                }
                case VK_RETURN:
                case VK_SPACE:
                    if (g_focus >= 0) activate(g_focus);
                    menuFrame();
                    return 0;
                default: return 0;
            }
            g_kbd = true;
            g_hot = -1;
            menuFrame();
            return 0;
        case WM_TIMER:
            if (wp == TIMER_ANIM) menuFrame();
            else if (wp == TIMER_REFRESH && !g_closing) {
                // lost the foreground without a deactivate message (e.g. Windows refused to give it to us): close
                if (GetForegroundWindow() != h && GetTickCount64() - g_openedAt > 600) {
                    destroy(true);
                    return 0;
                }
                Snap n = takeSnap();
                if (!(n == g_snap)) {  // nothing new: nothing to draw
                    g_snap = std::move(n);
                    menuFrame();
                }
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

void popupHide() {
    g_popShown = g_popLeaving = false;
    if (g_popWnd) {
        KillTimer(g_popWnd, TIMER_ANIM);
        KillTimer(g_popWnd, TIMER_HOLD);
        ShowWindow(g_popWnd, SW_HIDE);
    }
    g_popDib.free();
    g_popSt.sp.clear();
    if (!g_shown) releaseDrawing();
}
void popupFrame() {
    if (!g_popShown) return;
    beginFrame(g_popSt, frameTime(g_popSt));
    float alpha = 0;
    if (!paintPopup(alpha) || (g_popLeaving && alpha <= 0.03f)) {
        popupHide();
        return;
    }
    present(g_popWnd, g_popDib, g_popPos, alpha);
    if (g_popSt.moving) SetTimer(g_popWnd, TIMER_ANIM, 10, nullptr);
    else KillTimer(g_popWnd, TIMER_ANIM);
}
LRESULT CALLBACK popProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TIMER) {
        if (wp == TIMER_HOLD) {
            KillTimer(h, TIMER_HOLD);
            g_popLeaving = true;
            if (!theme::motionEnabled()) {
                popupHide();
                return 0;
            }
        }
        popupFrame();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
// a new text while one is still up: the same drop takes it, with a small push
void popupText(const std::wstring& t) {
    g_popText = t;
    if (g_popShown) {
        g_popSt.sp.kick(sid(S_H), 90);
        if (!g_popLeaving) g_popSt.sp.snap(sid(S_T), 0.35f, g_popSt.frame);
    }
    g_popShown = true, g_popLeaving = false;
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

bool registerClass(const wchar_t* name, WNDPROC p) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = p;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = name;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    return RegisterClassW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}
void resetMenu(float scale) {
    g_menuS = s = scale;
    g_hot = g_pressed = g_focus = -1;
    g_kbd = g_tracking = g_closing = g_dragStage = false;
    g_menuSt.sp.clear();
    g_snap = takeSnap();
    loadPalette();
    build(g_snap, false);  // measure (needs the factories only)
}

}  // namespace

bool toggle(POINT anchor) {
    if (g_shown && !g_closing) {
        destroy(false);
        return true;
    }
    if (g_closedAt && GetTickCount64() - g_closedAt < 350) {  // a click on the tray icon closed it: keep it closed
        g_closedAt = 0;
        return true;
    }
    destroyNow();
    if (!initFactories()) return false;
    static bool registered = registerClass(L"PlumeTrayFlyout", proc);
    if (!registered) return false;
    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    g_d2d->ReloadSystemMetrics();
    resetMenu(monitorDpi(mon) / 96.f);

    // place it next to the taskbar, like Windows' own flyouts. side: where the taskbar is: 0 top, 1 bottom, 2 left, 3 right
    RECT wk = mi.rcWork, mn = mi.rcMonitor;
    int pw = (int)std::lround(W * s), ph = (int)std::lround(g_height * s), gap = (int)std::lround(12 * s);
    int x = anchor.x - pw / 2, y, side;
    if (anchor.y >= wk.bottom || (wk.bottom < mn.bottom && anchor.y > wk.bottom - 4)) side = 1;
    else if (anchor.y < wk.top || (wk.top > mn.top && anchor.y < wk.top + 4)) side = 0;
    else if (anchor.x < wk.left) side = 2;
    else if (anchor.x >= wk.right) side = 3;
    else side = anchor.y > (wk.top + wk.bottom) / 2 ? 1 : 0;  // auto-hide taskbar: open towards the middle
    if (side == 1) y = std::min((int)anchor.y, (int)wk.bottom) - ph - gap;
    else if (side == 0) y = std::max((int)anchor.y, (int)wk.top) + gap;
    else {
        y = anchor.y - ph + gap * 2;
        x = side == 2 ? wk.left + gap : wk.right - pw - gap;
    }
    x = std::max((int)wk.left + gap, std::min(x, (int)wk.right - pw - gap));
    y = std::max((int)wk.top + gap, std::min(y, (int)wk.bottom - ph - gap));
    g_panelPos = {x, y}, g_menuMon = mn;
    backdrop::recheck();
    g_seed = {std::clamp((anchor.x - x) / s, 15.f, W - 15), std::clamp((anchor.y - y) / s, 15.f, g_height - 15)};

    int m = (int)std::lround(MARGIN * s);
    g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"PlumeTrayFlyout", L"Plume", WS_POPUP, x - m, y - m,
                            pw + 2 * m, ph + 2 * m, trayHwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!g_wnd) return false;
    g_shown = true;
    menuFrame();
    if (!g_rt) {  // Direct2D didn't work here: let the caller show the classic menu
        destroyNow();
        return false;
    }
    ShowWindow(g_wnd, SW_SHOW);
    SetForegroundWindow(g_wnd);
    SetFocus(g_wnd);
    g_openedAt = GetTickCount64();
    SetTimer(g_wnd, TIMER_REFRESH, 500, nullptr);
    return true;
}

void refresh() {
    if (!g_wnd || g_closing) return;
    g_snap = takeSnap();
    menuFrame();
}

void close() {
    if (g_wnd) destroyNow();
    popupHide();
    if (g_popWnd) DestroyWindow(g_popWnd);
    g_popWnd = nullptr;
}

void popup(const std::wstring& t) {
    if (!initFactories()) return;
    if (!g_popWnd) {
        if (!registerClass(L"PlumeOsdWnd", popProc)) return;
        g_popWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, L"PlumeOsdWnd",
                                   L"Plume", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!g_popWnd) return;
    }
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    g_popS = monitorDpi(mon) / 96.f;
    popupText(t);
    g_popMon = mi.rcMonitor;
    g_popPos = {(mi.rcWork.left + mi.rcWork.right - (LONG)std::ceil(kPopMaxW * g_popS + 2 * std::round(MARGIN * g_popS))) / 2,
                mi.rcWork.bottom - (LONG)std::lround((kPopH + 84) * g_popS) - (LONG)std::round(MARGIN * g_popS)};
    popupFrame();
    if (!g_popShown) return;
    SetWindowPos(g_popWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(g_popWnd, TIMER_HOLD, 1400, nullptr);
}

#ifdef PLUME_STRESS
// Demo build only: the menu and the popup without windows, stepped by hand, so their looks and animations can be
// rendered where no tray exists (Wine). Pointer positions are in px from the bitmap's top left.
void demoMenu(bool open, float scale) {
    g_softGrad = true;  // Wine's Direct2D ignores gradients' transparency
    if (!open) {
        destroy(false);
        return;
    }
    if (!initFactories()) return;
    resetMenu(scale);
    g_shown = true;
    g_seed = {W * 0.72f, g_height - 15};
}
void demoPopup(const std::wstring& t, float scale) {
    g_softGrad = true;
    if (!initFactories()) return;
    g_popS = scale;
    if (t.empty()) g_popLeaving = true;
    else popupText(t);
}
void demoStage(int w, int h, float scale) {  // where stress.inc draws the two bitmaps
    int m = (int)std::round(MARGIN * scale);
    g_menuMon = g_popMon = {0, 0, w, h};
    g_panelPos = {(w - g_menuDib.w) / 2 + m, (h - g_menuDib.h) / 2 + m};
    g_popPos = {(w - g_popDib.w) / 2, h - g_popDib.h - (int)(20 * scale)};
}
DemoImage demoMenuFrame(float dt, float x, float y, int button) {  // button: 1 pressed now, -1 let go now, 0 neither
    if (!g_shown) return {};
    float m = std::round(MARGIN * g_menuS);
    g_snap = takeSnap();
    g_snap.up.state = updater::State::UpToDate;  // whatever GitHub says to this machine
    if (!g_closing) {
        pointerMove(x - m, y - m);
        if (button > 0) pointerDown(x - m, y - m);
        if (button < 0) pointerUp(x - m, y - m);
    }
    beginFrame(g_menuSt, dt);
    float alpha = 0;
    if (!paintMenu(alpha) || (g_closing && alpha <= 0.03f)) {
        destroyNow();
        return {};
    }
    return {g_menuDib.bits, g_menuDib.w, g_menuDib.h, alpha};
}
DemoImage demoPopupFrame(float dt) {
    if (!g_popShown) return {};
    beginFrame(g_popSt, dt);
    float alpha = 0;
    if (!paintPopup(alpha) || (g_popLeaving && alpha <= 0.03f)) {
        popupHide();
        return {};
    }
    return {g_popDib.bits, g_popDib.w, g_popDib.h, alpha};
}
#endif

}  // namespace flyout
