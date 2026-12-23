// Plume main window: borderless DirectX 11 window rendered with Dear ImGui.
// Renders only when something changes, and is fully destroyed when closed (tray mode uses ~no RAM/GPU).
#define IMGUI_DEFINE_MATH_OPERATORS
#include "app.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "backends/imgui_impl_win32.h"
#include "backends/imgui_impl_dx11.h"
#include "misc/cpp/imgui_stdlib.h"
#include "updater.h"
#include "art.h"
#include "theme.h"
#include "motion.h"
#include "icons.h"
#include "liquidglass.h"
#include <d3d11.h>
#include <wincodec.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <set>
#include <cmath>
#include <unordered_map>
#ifdef PLUME_STRESS
#include <psapi.h>
#include <random>
#include <thread>
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace ui {

// ---------------------------------------------------------------- palette
static ImU32 rawC(uint32_t rgb, int a = 255) { return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, std::clamp(a, 0, 255)); }
// Colours for custom drawing follow ImGui's style alpha like ImGui's own widgets do, so fades and disabled
// states also apply to what Plume draws itself.
static ImU32 C(uint32_t rgb, int a = 255) { return rawC(rgb, GImGui ? (int)(a * GImGui->Style.Alpha + 0.5f) : a); }
// style colours (ImGui applies the style alpha to these itself)
static ImVec4 V(uint32_t rgb, float a = 1.f) { return ImGui::ColorConvertU32ToFloat4(rawC(rgb, (int)(a * 255))); }
// Theme tokens (theme.h). Filled by loadTheme() from the current palette; switching the theme only
// changes these values and ImGui's style colours, so the next frame simply draws with the new ones.
static theme::Palette T;
static uint32_t g_themeGen = 0;
static uint32_t BG, SIDEBAR, CARD, CARD_HI, BORDER, FRAME, TEXT, MUTED, DIM, GREEN, AMBER, RED;
static uint32_t ACCENT,   // accent fill
    ACCENT_HI,            // accent fill, hovered
    ON_ACCENT,            // text / icons on an accent fill
    ACCENT_TEXT,          // accent used as text, icons and outlines
    ACCENT_BORDER;
static uint32_t POPUP, WELL, DIVIDER, TEXT_SOFT, TEXT_NAV, ICON_LINE, HOVER_OVL, TOGGLE_OFF, TOGGLE_OFF_HI, BADGE, BADGE_LINE,
    BTN_HI, DANGER_BG, DANGER_HI, DANGER_TEXT;
static int HOVER_A = 10;
static void loadTheme(const theme::Palette& pal) {
    T = pal;
    BG = T.bg, SIDEBAR = T.sidebar, CARD = T.card, CARD_HI = T.cardHi, BORDER = T.border, FRAME = T.frame;
    TEXT = T.text, MUTED = T.muted, DIM = T.dim, GREEN = T.green, AMBER = T.amber, RED = T.red;
    ACCENT = T.accent, ACCENT_HI = T.accentHover, ON_ACCENT = T.onAccent, ACCENT_TEXT = T.accentText;
    ACCENT_BORDER = T.accentBorder;
    POPUP = T.popup, WELL = T.well, DIVIDER = T.divider, TEXT_SOFT = T.textSoft, TEXT_NAV = T.textNav, ICON_LINE = T.iconLine;
    HOVER_OVL = T.hoverOverlay, HOVER_A = T.hoverAlpha, TOGGLE_OFF = T.toggleOff, TOGGLE_OFF_HI = T.toggleOffHover;
    BADGE = T.badge, BADGE_LINE = T.badgeLine, BTN_HI = T.buttonHover;
    DANGER_BG = T.dangerBg, DANGER_HI = T.dangerHover, DANGER_TEXT = T.dangerText;
    art::setTheme(T.accent, T.muted, T.dim);
}

// Plume's own stroke icons (icons.h), baked into every UI font at U+E000 + icons::Id by buildFonts()
#define I_BOLT "\xEE\x80\x9B"  // Bolt
#define I_MOUSE "\xEE\x80\x80"  // Mouse
#define I_KEYBOARD "\xEE\x80\x81"  // Keyboard
#define I_GAME "\xEE\x80\x82"  // Gamepad
#define I_GEAR "\xEE\x80\x83"  // Gear
#define I_ADD "\xEE\x80\x84"  // Plus
#define I_DELETE "\xEE\x80\x85"  // Trash
#define I_COPY "\xEE\x80\x86"  // Copy
#define I_UP "\xEE\x80\x87"  // ChevronUp
#define I_DOWN "\xEE\x80\x88"  // ChevronDown
#define I_RECORD "\xEE\x80\x89"  // Record
#define I_STOP "\xEE\x80\x8A"  // Stop
#define I_FOLDER "\xEE\x80\x8B"  // Folder
#define I_CLOSE "\xEE\x80\x8C"  // Close
#define I_MIN "\xEE\x80\x8D"  // Minimize
#define I_CHECK "\xEE\x80\x8E"  // Check
#define I_REFRESH "\xEE\x80\x8F"  // Refresh
#define I_TIMER "\xEE\x80\x90"  // Timer
#define I_PLAY "\xEE\x80\x91"  // Play
#define I_EDIT "\xEE\x80\x92"  // Pencil
#define I_INFO "\xEE\x80\x93"  // Info
#define I_SHIELD "\xEE\x80\x94"  // Shield
#define I_POWER "\xEE\x80\x95"  // Power
#define I_HOME "\xEE\x80\x96"  // Home
#define I_COLOR "\xEE\x80\x97"  // Sun
#define I_CAR "\xEE\x80\x98"  // Wheel
#define I_TEST "\xEE\x80\x99"  // Gauge
#define I_CANCEL "\xEE\x80\x9A"  // Ban
#define I_SEARCH "\xEE\x80\x9C"  // Search
#define I_MARK "\xEE\x80\x9D"  // Mark
#define I_BACK "\xEE\x80\xA4"  // ChevronLeft
#define I_OPEN_EXT "\xEE\x80\xA2"  // External

// ---------------------------------------------------------------- state
static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static IDXGISwapChain* g_sc = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static HWND g_hwnd = nullptr;
static float s = 1.f;  // UI scale: Windows' DPI scale times Plume's zoom
static float g_dpiS = 1.f;  // Windows' DPI scale for the window (96 dpi = 1)
static int g_zoom = 100;    // Plume's own zoom, % (Settings > Appearance, Ctrl+plus / minus / 0, Ctrl+wheel)
static int g_zoomWant = 0;  // a zoom asked for this frame, applied before the next frame is laid out
static double g_zoomToastAt = -1;
static bool g_zoomSnap = false;  // the zoom just changed: lay out at the new size at once (no sliding)
static bool g_rebuildFonts = false, g_running = false;
static UINT g_resizeW = 0, g_resizeH = 0;
static ImFont *fBody, *fSemi, *fHead, *fTitle, *fBig, *fSmall;
static ImFont *fPage, *fTiny, *fBold;  // Settings: 22px page titles, 11.5px group headings, bold 16px
// the type scale (unscaled px, see buildFonts)
static constexpr float kFontBody = 16.f, kFontSmall = 14.f, kFontHead = 18.f, kFontTitle = 26.f, kFontBig = 48.f;
// a list row with a title and a line under it (macros, profiles, macro templates)
static constexpr float kListRowH = 56.f;

enum Page {
    P_HOME, P_DPI, P_BUTTONS, P_MLIGHT,       // home, mouse pages
    P_KKEYS, P_KLIGHT, P_KSET,                 // keyboard pages
    P_WHEEL, P_WBUTTONS, P_WTEST,              // racing wheel pages
    P_MACROS, P_PROFILES, P_SETTINGS, P_COUNT  // for every device
};
static int g_page = P_HOME;
static DevKind g_devKind = DevKind::Mouse;  // device opened from the home screen
static bool g_devPicked = false;
static std::string g_editKbd, g_editWheel;
static int g_selKey = KEY_G_BASE + 1, g_selWheelBtn = WHEEL_BTN_BASE;
static uint32_t g_paint = 0x7C5CFF;
static std::vector<KeyboardStatus> g_kbStatus;   // copied every frame
static std::vector<WheelStatus> g_wheelStatus;
static int g_editId = 1;     // profile being edited
static int g_selStage = 0;
static int g_selBtn = BTN_BACK;
static std::string g_editMouse;  // mouse whose settings the DPI and Buttons pages edit
static int g_lastActive = -1, g_lastStage = -1;
static std::string g_lastMouseKey = "\x01";

static MouseModel editModel() {
    const MouseModel* m = app::cfg.model(g_editMouse);
    return m ? *m : genericModel();
}
static MouseSettings& editSettings(Profile& p) { return app::cfg.mouseSettings(p, g_editMouse); }
// true when edits should be applied to the mouse right away
static bool editingLive(const Profile& p) { return p.id == app::activeProfileId && g_editMouse == app::mouseKey; }
static int g_selMacro = -1;  // macro id
static int g_selProfile = -1;
static bool g_dirty = false;

// Settings pages, in the order the sidebar lists them, under small group headings (AniTrack's layout).
enum SetCat { SC_STARTUP, SC_LOOK, SC_DEVICES, SC_UPDATES, SC_DATA, SC_ADVANCED, SC_ABOUT, SC_COUNT };
struct SetCatInfo { const char* icon; const char* name; const char* sub; };
static const SetCatInfo kSetCats[SC_COUNT] = {
    {I_POWER, "General", "Starting with Windows, closing the window and the tray icon."},
    {I_COLOR, "Appearance", "Theme, glass and accent colour."},
    {I_MOUSE, "Devices & profiles", "Your mouse and how game profiles switch."},
    {I_REFRESH, "Updates", "New versions and what changed."},
    {I_FOLDER, "Backup & data", "Where your profiles, macros and settings are kept."},
    {I_SHIELD, "Advanced", "Administrator rights, and closing Plume completely."},
    {I_INFO, "About", "What Plume is and where it comes from."},
};
struct SetGroup { const char* name; int first; };
static const SetGroup kSetGroups[] = {{"GENERAL", SC_STARTUP}, {"DEVICES", SC_DEVICES}, {"APP", SC_UPDATES}};
static int g_setCat = SC_LOOK;
static std::string g_setSearch;  // the Settings search box
static const char* g_rowId = nullptr;  // the setting the next settings row belongs to (rowBegin / toggleSetting use it)
static void jumpToSetting(const char* id);  // open a setting's page, scroll to it and light it
static int g_setSub = 0;  // a page inside a Settings page (1 = Updates > What's new), with a back arrow
static int g_beforeSettings = P_HOME;  // the page Settings was opened from (its Done button goes back there)
static bool g_navFilled = false;       // navigation pills drawn as filled accent pills (the Settings sidebar)

// key capture (target resolved every frame so it can't dangle)
struct CaptureTarget {
    int type = 0;  // 0 none, 1 binding (a=profile id, b=button), 2 macro step (a=macro id, b=step index),
                   // 3 macro's key (a=macro id), 4 macro's start/stop key (a=macro id)
    int a = 0, b = 0;
    bool operator==(const CaptureTarget& o) const { return type == o.type && a == o.a && b == o.b; }
};
static CaptureTarget g_capture;
static int g_capturedVk = -1;

// ---------------------------------------------------------------- D3D
static void createRT() {
    ID3D11Texture2D* bb = nullptr;
    g_sc->GetBuffer(0, IID_PPV_ARGS(&bb));
    if (bb) {
        g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv);
        lg::setBackbuffer(bb);  // the Liquid Glass pass copies its backdrop from here (it keeps its own reference)
        bb->Release();
    }
}
static void cleanupRT() {
    lg::setBackbuffer(nullptr);  // every reference to the back buffer goes before ResizeBuffers
    if (g_rtv) g_rtv->Release();
    g_rtv = nullptr;
}
static bool createDevice(HWND h) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate = {60, 1};
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = h;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL fls[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, fls, 3, D3D11_SDK_VERSION,
                                               &sd, &g_sc, &g_dev, &fl, &g_ctx);
    bool software = false;
    if (hr == DXGI_ERROR_UNSUPPORTED) {  // no GPU driver: software rasterizer
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, fls, 3, D3D11_SDK_VERSION, &sd,
                                           &g_sc, &g_dev, &fl, &g_ctx);
        software = true;
    }
    if (FAILED(hr)) return false;
    // The Liquid Glass shaders. Without them (or on the CPU rasterizer, where the blur would cost real CPU time) glass
    // falls back to the layered ImGui fills, which look like Frosted.
    if (!software) lg::init(g_dev, g_ctx);
    createRT();
    return true;
}
static ID3D11ShaderResourceView* g_markSrv = nullptr;  // the sidebar's feather (app icon art), at g_markPx
static int g_markPx = 0;
static int g_markFailedPx = 0;  // the size the feather last failed to load at (not tried again every frame)
static void releaseMark() {
    if (g_markSrv) g_markSrv->Release();
    g_markSrv = nullptr, g_markPx = 0;
}
// The feather from the app icon (resource 2, a PNG), scaled by WIC to exactly `px` pixels for the current zoom and
// DPI, so it stays as crisp as the text beside it. Made again only when that size changes.
static ID3D11ShaderResourceView* markTexture(int px) {
    if (!g_dev || px <= 0) return nullptr;
    if (g_markSrv && g_markPx == px) return g_markSrv;
    if (g_markFailedPx == px) return nullptr;  // the sidebar shows the feather glyph instead
    releaseMark();
    g_markFailedPx = px;  // cleared below once it loads
    HMODULE inst = GetModuleHandleW(nullptr);
    HRSRC rs = FindResourceW(inst, MAKEINTRESOURCEW(2), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    HGLOBAL rg = rs ? LoadResource(inst, rs) : nullptr;
    const BYTE* data = rg ? (const BYTE*)LockResource(rg) : nullptr;
    DWORD size = rs ? SizeofResource(inst, rs) : 0;
    if (!data || !size) return nullptr;
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IWICImagingFactory* f = nullptr;
    IWICStream* st = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICBitmapScaler* sc = nullptr;
    IWICFormatConverter* cv = nullptr;
    std::vector<BYTE> px4((size_t)px * px * 4);
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
              SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromMemory((BYTE*)data, size)) &&
              SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) &&
              SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(f->CreateBitmapScaler(&sc)) &&
              SUCCEEDED(sc->Initialize(fr, px, px, WICBitmapInterpolationModeFant)) && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
              SUCCEEDED(cv->Initialize(sc, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
              SUCCEEDED(cv->CopyPixels(nullptr, px * 4, (UINT)px4.size(), px4.data()));
    for (IUnknown* u : {(IUnknown*)cv, (IUnknown*)sc, (IUnknown*)fr, (IUnknown*)dec, (IUnknown*)st, (IUnknown*)f})
        if (u) u->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    if (!ok) return nullptr;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = d.Height = px;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd{px4.data(), (UINT)px * 4, 0};
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(g_dev->CreateTexture2D(&d, &sd, &tex))) return nullptr;
    g_dev->CreateShaderResourceView(tex, nullptr, &g_markSrv);
    tex->Release();
    if (g_markSrv) g_markPx = px, g_markFailedPx = 0;
    return g_markSrv;
}

static void destroyDevice() {
    releaseMark();
    g_markFailedPx = 0;  // a new device gets a fresh try
    cleanupRT();
    lg::shutdown();
    if (g_sc) g_sc->Release();
    if (g_ctx) g_ctx->Release();
    if (g_dev) g_dev->Release();
    g_sc = nullptr;
    g_ctx = nullptr;
    g_dev = nullptr;
}

static bool g_dxReady = false;  // ImGui's DirectX 11 backend is set up on the current device

static void applyStyle();  // below, with the fonts
static bool liquid();      // Liquid Glass is in use (with the glass helpers)
// The GPU driver was updated, crashed or the GPU was removed: Present() reports the device lost. Build a new
// device and hand it to ImGui, or the window would stay black until Plume restarts.
static void forgetGhosts();  // fading-out popups keep texture ids of the device that is going away
static bool recreateDevice() {
    forgetGhosts();
    if (g_dxReady) ImGui_ImplDX11_Shutdown();
    g_dxReady = false;
    destroyDevice();
    if (!createDevice(g_hwnd)) {
        destroyDevice();
        return false;
    }
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    g_dxReady = true;
    applyStyle();  // whether Liquid Glass runs on the new device decides how popups are filled
    return true;
}

// ---------------------------------------------------------------- fonts + style
static bool fileExists(const char* p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }

// Type scale (unscaled px, whole pixels so every line sits on the pixel grid): body 16 regular / semibold, small 14
// (descriptions, captions), card headings 18 semibold, page titles 26 semibold, and 48 semibold for the big DPI
// readout. Every text size, and every line height derived from one, comes from these constants. Segoe UI's figures are tabular (every digit has the same
// width), so numbers that change in place don't jitter. Plume's stroke icons (icons.h) are rasterized straight
// into the atlas for every text font at U+E000 + id, sized to the font and centred on its capital letters.
static std::unordered_map<ImFont*, float> g_figMid;  // per font: the figures' ink middle, in glyph y
static void buildFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    static ImVector<ImWchar> ranges;
    ranges.clear();
    ImFontGlyphRangesBuilder rb;
    rb.AddRanges(io.Fonts->GetGlyphRangesDefault());
    rb.AddText("\xC2\xB7\xE2\x80\x94\xE2\x80\x93\xE2\x80\xA2\xE2\x80\xA6\xE2\x86\x90\xE2\x86\x92\xE2\x86\x91\xE2\x86\x93\xC3\x97\xE2\x88\x92\xE2\x80\x9C\xE2\x80\x9D\xE2\x80\x99");  // · — – • … ← → ↑ ↓ × − “ ” ’
    rb.BuildRanges(&ranges);

    char win[MAX_PATH];
    GetWindowsDirectoryA(win, MAX_PATH);
    std::string fonts = std::string(win) + "\\Fonts\\";
    std::string reg = fonts + "segoeui.ttf", semi = fonts + "seguisb.ttf", bold = fonts + "segoeuib.ttf";
    if (!fileExists(semi.c_str())) semi = reg;
    if (!fileExists(bold.c_str())) bold = semi;

    // Sharper text: stb_truetype draws Segoe UI without hinting, so small sizes come out thin and grey. Three
    // horizontal subpixel positions keep letter spacing even and edges crisp; a little extra coverage (strongest on
    // the smallest sizes) gives strokes the weight Windows' own text has. Text is always drawn on whole pixels.
    auto add = [&](const std::string& path, float px, const ImWchar* glyphs = nullptr) -> ImFont* {
        ImFontConfig fc;
        fc.OversampleH = 3;
        fc.OversampleV = 1;
        fc.RasterizerMultiply = px <= kFontBody ? 1.2f : 1.08f;
        if (fileExists(path.c_str())) return io.Fonts->AddFontFromFileTTF(path.c_str(), px * s, &fc, glyphs ? glyphs : ranges.Data);
        fc.SizePixels = px * s;
        return io.Fonts->AddFontDefault(&fc);
    };
    fBody = add(reg, kFontBody);
    fSemi = add(semi, kFontBody);
    fSmall = add(reg, kFontSmall);
    fHead = add(semi, kFontHead);
    fTitle = add(semi, kFontTitle);
    fPage = add(bold, 22.f);
    fTiny = add(semi, 11.5f);
    fBold = add(bold, kFontBody);
    // the big font only ever shows DPI numbers: baking just those glyphs keeps the font atlas (and startup) small
    static const ImWchar bigGlyphs[] = {0x0020, 0x0020, 0x002C, 0x0039, 0};  // space , - . / 0-9
    fBig = add(semi, kFontBig, bigGlyphs);

    struct IconRect {
        ImFont* font;
        int id, rect, px;
    };
    std::vector<IconRect> rects;
    // ImFont::FontSize is only set by Build(), so size the icons from the sizes the fonts were requested at
    const std::pair<ImFont*, float> iconFonts[] = {{fBody, kFontBody}, {fSemi, kFontBody}, {fSmall, kFontSmall}, {fHead, kFontHead}, {fTitle, kFontTitle}, {fPage, 22.f}, {fBold, kFontBody}};
    for (auto [f, size] : iconFonts) {
        int px = std::max(10, (int)std::lround(size * s * 1.15f));
        for (int i = 0; i < icons::Count; ++i)
            rects.push_back({f, i, io.Fonts->AddCustomRectFontGlyph(f, (ImWchar)(icons::kFirstCodepoint + i), px, px, (float)px), px});
    }
    io.Fonts->Build();
    unsigned char* tex = nullptr;
    int tw = 0, th = 0;
    io.Fonts->GetTexDataAsRGBA32(&tex, &tw, &th);
    std::vector<unsigned char> cov;
    for (const IconRect& r : rects) {
        const ImFontAtlasCustomRect* rc = io.Fonts->GetCustomRectByIndex(r.rect);
        if (!rc || !rc->IsPacked() || !tex) continue;
        cov.assign(r.px * r.px, 0);
        icons::rasterize((icons::Id)r.id, r.px, cov.data(), r.px);
        for (int y = 0; y < r.px; ++y)
            for (int x = 0; x < r.px; ++x) {
                unsigned char* d = tex + ((rc->Y + y) * tw + rc->X + x) * 4;
                d[0] = d[1] = d[2] = 255;
                d[3] = cov[y * r.px + x];
            }
        // centre the icon on the font's capital letters, on whole pixels so its strokes stay crisp
        const ImFontGlyph* H = r.font->FindGlyphNoFallback('H');
        ImFontGlyph* g = const_cast<ImFontGlyph*>(r.font->FindGlyphNoFallback((ImWchar)(icons::kFirstCodepoint + r.id)));
        if (!g) continue;
        float mid = H ? (H->Y0 + H->Y1) * 0.5f : r.font->FontSize * 0.55f;
        g->X0 = 0, g->X1 = (float)r.px;
        g->Y0 = std::round(mid - r.px * 0.5f), g->Y1 = g->Y0 + r.px;
    }
    // Numbers sit in the middle of their boxes: ImGui centres a line of text by its line height, which has more room
    // above the figures than below (Segoe UI's figures sit about 1 px low at 16 px, 2 px at 48). Move every glyph of
    // each font (icons included, so they stay on the figures) by whole pixels until the figures' middle is the
    // line's middle. Whole pixels keep the text crisp; what's left over is under half a pixel.
    // The glyph's box is rounded outward, so the figures' true middle is read from the drawn "0" in the atlas: the
    // first and last rows that are more than half covered.
    g_figMid.clear();
    for (ImFont* f : {fBody, fSemi, fSmall, fHead, fTitle, fPage, fTiny, fBold, fBig}) {
        const ImFontGlyph* z = f ? f->FindGlyphNoFallback('0') : nullptr;
        if (!z) continue;
        float mid = (z->Y0 + z->Y1) * 0.5f;
        if (tex && z->V1 > z->V0) {
            int ax0 = (int)std::lround(z->U0 * tw), ax1 = (int)std::lround(z->U1 * tw);
            int ay0 = (int)std::lround(z->V0 * th), ay1 = (int)std::lround(z->V1 * th);
            int top = -1, bot = -1;
            for (int y = ay0; y < ay1; ++y) {
                int peak = 0;
                for (int x = ax0; x < ax1; ++x) peak = std::max(peak, (int)tex[(y * tw + x) * 4 + 3]);
                if (peak >= 128) bot = y, top = top < 0 ? y : top;
            }
            if (top >= 0) {
                float k = (z->Y1 - z->Y0) / (float)(ay1 - ay0);
                mid = z->Y0 + ((top - ay0) + (bot + 1 - ay0)) * 0.5f * k;
            }
        }
        float d = std::round(f->FontSize * 0.5f - mid);
        g_figMid[f] = mid + d;
        if (d == 0.f) continue;
        for (ImFontGlyph& g : f->Glyphs) g.Y0 += d, g.Y1 += d;
    }
}

// Where a string's ink is, relative to where AddText would start it, in the current font: figures have side
// bearings ("1" sits right of its slot) and the line has room above and below, so centring CalcTextSize can leave
// a number a pixel or more off. Vertically the figures' height is used, so a "%" or a letter doesn't move it.
static ImVec4 inkBounds(const char* t) {
    ImFont* f = ImGui::GetFont();
    float k = ImGui::GetFontSize() / f->FontSize, x = 0, x0 = 1e9f, x1 = -1e9f;
    for (const char* c = t; *c;) {
        unsigned int ch = 0;
        c += ImTextCharFromUtf8(&ch, c, nullptr);
        const ImFontGlyph* g = f->FindGlyph((ImWchar)ch);
        if (!g) continue;
        if (g->Visible) x0 = std::min(x0, x + g->X0 * k), x1 = std::max(x1, x + g->X1 * k);
        x += g->AdvanceX * k;
    }
    const ImFontGlyph* z = f->FindGlyphNoFallback('0');
    float y0 = z ? z->Y0 * k : 0.f, y1 = z ? z->Y1 * k : ImGui::GetFontSize();
    auto m = g_figMid.find(f);  // the figures' true middle, measured from the atlas
    if (m != g_figMid.end()) {
        float h = (y1 - y0) * 0.5f;
        y0 = m->second * k - h, y1 = m->second * k + h;
    }
    if (x0 > x1) x0 = 0, x1 = x;
    return ImVec4(x0, y0, x1, y1);
}
// Draw `t` with its ink centred on `c` (whole pixels); `onlyY` keeps x as given (left edge) and centres it vertically
static void textCentred(ImDrawList* dl, ImVec2 c, ImU32 col, const char* t, bool onlyY = false) {
    ImVec4 b = inkBounds(t);
    float x = onlyY ? c.x : c.x - (b.x + b.z) * 0.5f;
    dl->AddText(ImVec2(std::round(x), std::round(c.y - (b.y + b.w) * 0.5f)), col, t);
}

static void applyStyle() {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    ImGui::StyleColorsDark(&st);
    // One geometry for everything (unscaled px, 4/8 grid): 12px cards, 8px controls (buttons, fields, segmented,
    // tooltips, menus' items), 10px menus and dialogs, round slider knobs and slim round scrollbar thumbs. Floating
    // glass draws its own hairline (glassWindow), so ImGui's popup border is off.
    st.WindowRounding = 0;
    st.ChildRounding = 12;
    st.FrameRounding = 8;
    st.PopupRounding = 10;
    st.GrabRounding = 999;  // ImGui clamps every rounding to half the shape's size, so 999 means "fully round"
    st.ScrollbarRounding = 999;
    st.TabRounding = 8;
    st.FramePadding = ImVec2(12, 7);
    st.ItemSpacing = ImVec2(8, 8);
    st.ItemInnerSpacing = ImVec2(8, 4);
    st.WindowPadding = ImVec2(8, 8);
    st.ScrollbarSize = 8;
    st.WindowBorderSize = 0;
    st.ChildBorderSize = 0;
    st.PopupBorderSize = 0;
    st.FrameBorderSize = 1;
    st.GrabMinSize = 16;
    st.SelectableTextAlign = ImVec2(0, 0.5f);
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = V(TEXT);
    c[ImGuiCol_TextDisabled] = V(MUTED);
    c[ImGuiCol_WindowBg] = V(BG);
    c[ImGuiCol_ChildBg] = V(0, 0);
    // with Liquid Glass the GPU pass draws the popup's smoked glass under its content, so ImGui's own fill is clear
    c[ImGuiCol_PopupBg] = V(POPUP, liquid() ? 0.f : T.popupAlpha / 255.f);
    // one hairline for fields and frames
    c[ImGuiCol_Border] = V(T.hairline, T.hairlineAlpha / 255.f);
    c[ImGuiCol_BorderShadow] = V(0, 0);
    // recessed fields and glass buttons: white at a low alpha over whatever is underneath
    c[ImGuiCol_FrameBg] = V(T.tint, T.fieldAlpha / 255.f);
    c[ImGuiCol_FrameBgHovered] = V(T.tint, T.fieldHoverAlpha / 255.f);
    c[ImGuiCol_FrameBgActive] = V(T.tint, T.fieldActiveAlpha / 255.f);
    c[ImGuiCol_Button] = V(T.tint, T.ctlAlpha / 255.f);
    c[ImGuiCol_ButtonHovered] = V(T.tint, T.ctlHoverAlpha / 255.f);
    c[ImGuiCol_ButtonActive] = V(T.tint, T.ctlActiveAlpha / 255.f);
    c[ImGuiCol_Header] = V(T.tint, T.navAlpha / 255.f);
    c[ImGuiCol_HeaderHovered] = V(T.tint, (T.navAlpha + 6) / 255.f);
    c[ImGuiCol_HeaderActive] = V(T.tint, (T.navAlpha + 12) / 255.f);
    c[ImGuiCol_SliderGrab] = V(ACCENT);
    c[ImGuiCol_SliderGrabActive] = V(ACCENT_HI);
    c[ImGuiCol_CheckMark] = V(ACCENT_TEXT);
    c[ImGuiCol_ScrollbarBg] = V(0, 0);
    c[ImGuiCol_ScrollbarGrab] = V(T.tint, 0.12f);
    c[ImGuiCol_ScrollbarGrabHovered] = V(T.tint, 0.20f);
    c[ImGuiCol_ScrollbarGrabActive] = V(T.tint, 0.28f);
    c[ImGuiCol_Separator] = V(BORDER);
    c[ImGuiCol_SeparatorHovered] = V(ACCENT_TEXT, 0.6f);
    c[ImGuiCol_SeparatorActive] = V(ACCENT_TEXT);
    c[ImGuiCol_ResizeGrip] = V(0, 0);
    c[ImGuiCol_ResizeGripHovered] = V(ACCENT_TEXT, 0.5f);
    c[ImGuiCol_ResizeGripActive] = V(ACCENT_TEXT);
    c[ImGuiCol_Tab] = V(T.tint, T.ctlAlpha / 255.f);
    c[ImGuiCol_TabHovered] = V(T.tint, T.ctlHoverAlpha / 255.f);
    c[ImGuiCol_TabSelected] = V(T.tint, T.ctlActiveAlpha / 255.f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBgCollapsed] = V(SIDEBAR);
    c[ImGuiCol_MenuBarBg] = V(SIDEBAR);
    c[ImGuiCol_TableHeaderBg] = V(CARD_HI);
    c[ImGuiCol_TableBorderStrong] = V(BORDER);
    c[ImGuiCol_TableBorderLight] = V(DIVIDER);
    c[ImGuiCol_TableRowBgAlt] = V(HOVER_OVL, HOVER_A / 255.f);
    c[ImGuiCol_PlotLines] = c[ImGuiCol_PlotHistogram] = V(ACCENT_TEXT);
    c[ImGuiCol_PlotLinesHovered] = c[ImGuiCol_PlotHistogramHovered] = V(ACCENT_HI);
    c[ImGuiCol_DragDropTarget] = V(ACCENT_TEXT);
    c[ImGuiCol_TextLink] = V(ACCENT_TEXT);
    c[ImGuiCol_TextSelectedBg] = V(ACCENT, 0.35f);
    c[ImGuiCol_NavCursor] = V(T.focus);
    c[ImGuiCol_NavWindowingHighlight] = V(T.focus, 0.7f);
    c[ImGuiCol_NavWindowingDimBg] = c[ImGuiCol_ModalWindowDimBg] = V(0x000000, T.dimAlpha);
    st.ScaleAllSizes(s);
}

// ---------------------------------------------------------------- motion + glass
static ImDrawList* DL() { return ImGui::GetWindowDrawList(); }

// Plume only draws frames when something changes. Anything mid-transition sets g_animating so the loop keeps
// drawing until it settles, then goes back to sleep. All timing and easing comes from motion.h.
//
// Animations only ever move, scale or fade vertices that are already laid out (the immediate-mode equivalent of
// animating CSS transform and opacity): no widget changes size or position for layout or hit-testing while it
// animates, so nothing reflows. With Windows' "Show animations" off (reduced motion), movement is instant and
// fades are short opacity changes only.
static bool g_motion = true;
static bool g_animating = false;
static motion::Tweens g_tw;
static uint64_t g_frameNo = 0;
static bool g_layoutSnap = false;  // the window is being resized: layout follows the size at once
using motion::Ease;

static ImGuiID subId(ImGuiID id, const char* tag) { return ImHashStr(tag, 0, id); }
// durations: movement goes instant with reduced motion; fades are capped to a short opacity change
static float mv(float d) { return g_motion ? d : 0.f; }
static float fd(float d) { return g_motion ? d : std::min(d, motion::kFast); }
static float tw(ImGuiID id, float target, float dur, Ease e = Ease::Out, const float* init = nullptr, float delay = 0) {
    bool run = false;
    float v = g_tw.get(id, target, dur, e, ImGui::GetTime(), g_frameNo, &run, init, delay);
    if (run) g_animating = true;
    return v;
}
static void twStart(ImGuiID id, float from, float to, float dur, Ease e, float delay = 0) {
    g_tw.start(id, from, to, dur, e, ImGui::GetTime(), g_frameNo, delay);
    if (dur > 0) g_animating = true;
}
// ---- zoom: the whole UI (text, icons, spacing, glass radii) is laid out at s = DPI scale x zoom. A change rebuilds
// the font atlas at the new size (crisp text, nothing stretched) between two frames; nothing redraws on its own.
// the zoom steps (the shared Settings spec: 67% to 150%, like a browser's)
static constexpr int kZoomSteps[] = {67, 75, 80, 90, 100, 110, 125, 150};
static constexpr int kZoomMin = 67, kZoomMax = 150, kZoomStep = 1;  // kZoomStep: one step along kZoomSteps
static int zoomNearest(int z) {
    int best = 100;
    for (int v : kZoomSteps)
        if (std::abs(v - z) < std::abs(best - z)) best = v;
    return best;
}
static POINT minWindowSize(HWND h) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    LONG wx = mi.rcWork.right - mi.rcWork.left, wy = mi.rcWork.bottom - mi.rcWork.top;
    return {std::min<LONG>((LONG)(940 * s), wx), std::min<LONG>((LONG)(640 * s), wy)};
}
static void zoomTo(int z) {
    z = zoomNearest(std::clamp(z, kZoomMin, kZoomMax));
    g_zoomWant = z;
    g_animating = true;  // one more frame, which applies it
}
static void zoomBy(int d) {  // d steps along kZoomSteps
    int cur = zoomNearest(g_zoomWant ? g_zoomWant : g_zoom), n = IM_ARRAYSIZE(kZoomSteps), i = 0;
    while (i < n && kZoomSteps[i] != cur) ++i;
    zoomTo(kZoomSteps[std::clamp(i + (d > 0 ? 1 : d < 0 ? -1 : 0), 0, n - 1)]);
}
static void applyZoom() {
    int z = g_zoomWant;
    g_zoomWant = 0;
    g_zoomToastAt = ImGui::GetTime();
    if (z == g_zoom) return;
    g_zoom = z;
    {
        std::lock_guard<std::recursive_mutex> lk(app::cfgMx);  // the tray thread saves the settings file
        app::cfg.s.zoom = z;
    }
    app::markDirty();
    s = g_dpiS * g_zoom / 100.f;
    g_rebuildFonts = true;
    g_zoomSnap = true;
    // zooming in grows a window that would be too small for the bigger layout (as far as the screen allows)
    RECT wr;
    GetWindowRect(g_hwnd, &wr);
    POINT mn = minWindowSize(g_hwnd);
    if (!IsZoomed(g_hwnd) && (wr.right - wr.left < mn.x || wr.bottom - wr.top < mn.y)) {
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        LONG w = std::max<LONG>(wr.right - wr.left, mn.x), hh = std::max<LONG>(wr.bottom - wr.top, mn.y);
        // keep it on the screen; a window already bigger than the screen one way stays at the screen's edge that way
        LONG x = std::clamp<LONG>(wr.left, mi.rcWork.left, std::max<LONG>(mi.rcWork.left, mi.rcWork.right - w));
        LONG y = std::clamp<LONG>(wr.top, mi.rcWork.top, std::max<LONG>(mi.rcWork.top, mi.rcWork.bottom - hh));
        SetWindowPos(g_hwnd, nullptr, x, y, w, hh, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

static bool seenLastFrame(ImGuiID id) { return g_tw.lastSeen(id) + 1 >= g_frameNo; }
// first frames after the window opens draw everything in place: no entrance effects, so no launch flicker
static bool launching() { return g_frameNo < 4; }

// transform the vertices [from, end) of a draw list: scale about `c`, then move by `off`, and fade by `a`
static void xformVerts(ImDrawList* dl, int from, float a, ImVec2 off, ImVec2 c = ImVec2(0, 0), float sc = 1.f) {
    if (!dl || (a >= 1.f && off.x == 0 && off.y == 0 && sc == 1.f)) return;
    a = std::clamp(a, 0.f, 1.f);
    for (int i = from; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer.Data[i];
        if (sc != 1.f) v.pos = c + (v.pos - c) * sc;
        v.pos += off;
        if (a < 1.f) {
            uint32_t al = (v.col >> IM_COL32_A_SHIFT) & 0xFF;
            v.col = (v.col & ~IM_COL32_A_MASK) | ((ImU32)(al * a + 0.5f) << IM_COL32_A_SHIFT);
        }
    }
}
// a finished window and every child window inside it (popups and tooltips are separate layers)
static void xformWindowTree(ImGuiWindow* w, float a, ImVec2 off) {
    if (!w || !w->Active) return;
    xformVerts(w->DrawList, 0, a, off);
    for (ImGuiWindow* ch : w->DC.ChildWindows)
        if (!(ch->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip))) xformWindowTree(ch, a, off);
}

// ---- views: a page, or a tab's panel, rises and fades in when it changes (never from blank)
static std::unordered_map<ImGuiID, int> g_viewVal;
static void viewMotion(ImGuiWindow* host, const char* key, int value) {
    if (!host) return;
    ImGuiID k = ImHashStr(key);
    auto it = g_viewVal.find(k);
    bool changed = it != g_viewVal.end() && it->second != value && !launching();
    g_viewVal[k] = value;
    ImGuiID ka = subId(k, "a"), ky = subId(k, "y");
    if (changed) {  // interruptible: a quick second switch starts from whatever is showing now
        twStart(ka, std::min(g_tw.value(ka, 1.f), motion::kViewFrom), 1.f, fd(motion::kStandard), Ease::Out);
        twStart(ky, 1.f, 0.f, mv(motion::kStandard), Ease::Weighted);
    }
    float a = tw(ka, 1.f, fd(motion::kStandard), Ease::Out), y = tw(ky, 0.f, mv(motion::kStandard), Ease::Weighted);
    xformWindowTree(host, a, ImVec2(0, std::round(y * motion::kShiftView * s)));
}

// ---- items: cards and list rows fade and rise in when they appear (staggered when several appear together),
// and slide from their old place when the list around them changes (add, remove, reorder, filter)
static int g_revealIdx = 0;  // items revealed this frame, for the stagger
struct ItemFx {
    ImGuiID id;
    ImDrawList* dl;
    int vtx;
    ImGuiWindow* child;  // card: its child window; row: null
};
static ImVector<ItemFx> g_itemFx;
static void itemFxBegin(ImGuiID id, ImGuiWindow* child = nullptr) {
    g_itemFx.push_back({id, DL(), DL()->VtxBuffer.Size, child});
}
// `pos` is where the item is laid out, relative to its window's scrolled content
static void itemFxEnd(ImVec2 pos) {
    if (g_itemFx.empty()) return;
    ItemFx fx = g_itemFx.back();
    g_itemFx.pop_back();
    ImGuiID ka = subId(fx.id, "a"), kx = subId(fx.id, "x"), ky = subId(fx.id, "y");
    if (!seenLastFrame(ka) && !launching()) {  // appeared: fade and rise in
        float delay = g_motion ? std::min(g_revealIdx++, motion::kStaggerMax) * motion::kStagger : 0.f;
        twStart(ka, motion::kItemFrom, 1.f, fd(motion::kStandard), Ease::Out, delay);
        g_tw.start(kx, pos.x, pos.x, 0, Ease::Decel, ImGui::GetTime(), g_frameNo);
        g_tw.start(ky, pos.y + motion::kShiftItem * s, pos.y, mv(motion::kStandard), Ease::Weighted, ImGui::GetTime(), g_frameNo, delay);
    }
    float d = g_layoutSnap ? 0.f : mv(motion::kStandard);
    float a = tw(ka, 1.f, fd(motion::kStandard), Ease::Out);
    float x = tw(kx, pos.x, d, Ease::Weighted, &pos.x), y = tw(ky, pos.y, d, Ease::Weighted, &pos.y);
    ImVec2 off(std::round(x - pos.x), std::round(y - pos.y));
    xformVerts(fx.dl, fx.vtx, a, off);
    if (fx.child) xformWindowTree(fx.child, a, off);
}
// a list rearranged its rows by index (e.g. a step moved up): start that row `dy` away from its new place
static void itemFxKick(ImGuiID id, float dy) {
    ImGuiID ky = subId(id, "y");
    if (!g_tw.has(ky) || !g_motion) return;
    float y = g_tw.value(ky, 0);
    twStart(ky, y + dy, y, motion::kStandard, Ease::Weighted);
}
static ImVec2 localPos(ImVec2 screen) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    return screen - w->Pos + w->Scroll;
}

// ---- Liquid Glass (liquidglass.h): the GPU pass, used when the Glass setting is Liquid and the shaders built.
// A shape is queued with its parameters and drawn by a draw-list callback at this point of the draw order. Its
// on-screen rectangle and fade travel in two zero-area marker triangles (they cover no pixels), so every motion
// transform that moves, scales or fades the surrounding vertices (pages, cards, dialogs, presses) moves the glass too.
enum class LG { Panel, Popup, Pill, Droplet };
static lg::Shape lgShape(LG kind, float r) {
    lg::Shape sh;
    sh.radius = r;
    sh.accent = ACCENT_TEXT;
    sh.saturate = T.lgSaturate;
    sh.specTop = T.lgSpecTop, sh.specBottom = T.lgSpecBottom, sh.rim = T.lgRim, sh.accentRim = T.lgAccentRim;
    switch (kind) {
        case LG::Panel:  // cards, the sidebar, the device card: frosted smoked crystal
            sh.tint = T.lgTint, sh.tintA = T.lgTintA, sh.blur = T.lgBlur * s, sh.refract = T.lgRefract * s, sh.bezel = T.lgBezel * s;
            break;
        case LG::Popup:  // menus, dialogs, tooltips: more blur and denser smoke behind text
            sh.tint = T.lgPopupTint, sh.tintA = T.lgPopupTintA, sh.blur = T.lgBlur * 1.3f * s, sh.refract = T.lgRefract * s;
            sh.bezel = T.lgBezel * s, sh.specTop *= 1.15f;
            break;
        case LG::Pill:  // controls on glass: clear lenses, so they never stack a second frosted layer
            sh.tint = T.lgPillTint, sh.tintA = T.lgPillTintA, sh.blur = 3 * s * T.lgStrength, sh.clarity = 0.85f;
            sh.refract = std::min(r * 0.9f, 10 * s) * T.lgStrength, sh.bezel = std::max(r, 8 * s);
            sh.specTop *= 1.5f, sh.specBottom *= 1.3f, sh.rim *= 1.4f, sh.accentRim *= 0.8f;
            break;
        case LG::Droplet:  // a knob being dragged: a clear lens that magnifies the track under it
            sh.tint = 0xFFFFFF, sh.tintA = 0.04f, sh.blur = 0, sh.clarity = 1.f, sh.refract = r * 0.55f * T.lgStrength, sh.bezel = r;
            sh.specTop *= 1.6f, sh.specBottom *= 1.4f, sh.rim *= 1.6f, sh.accentRim = 0;
            break;
    }
    return sh;
}
static bool liquid() { return T.glass == theme::Liquid && lg::ready(); }
// the pointer sheen for an interactive glass control that is hovered by `hv` (0..1)
static void lgPointer(lg::Shape& sh, float hv) {
    if (hv <= 0.f || !ImGui::IsMousePosValid()) return;
    ImVec2 m = ImGui::GetIO().MousePos;
    sh.pointerX = m.x, sh.pointerY = m.y, sh.pointerA = hv * T.lgStrength;
}
// queue `sh` over [a, b] in `dl`; `fade` multiplies its opacity (on top of the style alpha)
static void liquidAt(ImDrawList* dl, ImVec2 a, ImVec2 b, lg::Shape sh, float fade = 1.f) {
    if (!dl || b.x - a.x < 1 || b.y - a.y < 1 || fade <= 0.f) return;
    sh.markerVtx = dl->VtxBuffer.Size;
    ImU32 col = C(0xFFFFFF, (int)(255 * std::min(1.f, fade) + 0.5f));
    ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(6, 6);
    ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;  // after PrimReserve: a new vertex offset may have reset it
    for (int i = 0; i < 6; ++i) dl->PrimWriteIdx((ImDrawIdx)(base + i));
    for (int i = 0; i < 6; ++i) dl->PrimWriteVtx(i < 3 ? a : b, uv, col);
    int idx = lg::add(sh);
    dl->AddCallback(lg::drawCallback, (void*)(intptr_t)idx);
    dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

// ---- overlays (dialogs, dropdowns, popovers, menus, tooltips): animated after every window has been drawn.
// Entrances fade and slide into place. Immediate-mode popups vanish the frame they close, so each one's last
// frame is kept and faded out on top ("ghost") until its exit finishes; reopening it mid-exit simply reverses.
struct GhostList {
    ImVector<ImDrawCmd> cmds;
    ImVector<ImDrawVert> vtx;
    ImVector<ImDrawIdx> idx;
};
struct Ghost {
    std::vector<GhostList> lists;
    bool modal = false, tooltip = false;
    uint64_t frame = 0;
    bool glass = false;  // drawn on Liquid Glass: the exit keeps its glass (the GPU pass isn't part of the snapshot)
    ImVec2 ga, gb;
    float gr = 0;
};
static std::unordered_map<ImGuiID, Ghost> g_ghosts;
static void forgetGhosts() { g_ghosts.clear(); }
static void snapWindowTree(ImGuiWindow* w, std::vector<GhostList>& out) {
    if (!w->Active || !w->DrawList) return;
    GhostList gl;
    for (const ImDrawCmd& c : w->DrawList->CmdBuffer)
        if (!c.UserCallback && c.ElemCount) gl.cmds.push_back(c);
    gl.vtx = w->DrawList->VtxBuffer;
    gl.idx = w->DrawList->IdxBuffer;
    out.push_back(std::move(gl));
    for (ImGuiWindow* ch : w->DC.ChildWindows)
        if (!(ch->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip))) snapWindowTree(ch, out);
}
static void drawGhost(ImDrawList* fg, const Ghost& gh, float a, ImVec2 off) {
    for (const GhostList& gl : gh.lists)
        for (const ImDrawCmd& c : gl.cmds) {
            fg->PushClipRect(ImVec2(c.ClipRect.x, c.ClipRect.y) + off, ImVec2(c.ClipRect.z, c.ClipRect.w) + off, false);
            fg->PushTextureID(c.GetTexID());
            for (unsigned done = 0; done < c.ElemCount;) {
                unsigned n = std::min(c.ElemCount - done, 30000u);  // stays inside 16-bit indices
                fg->PrimReserve((int)n, (int)n);
                for (unsigned i = 0; i < n; ++i) {
                    const ImDrawVert& v = gl.vtx[c.VtxOffset + gl.idx[c.IdxOffset + done + i]];
                    uint32_t al = (v.col >> IM_COL32_A_SHIFT) & 0xFF;
                    fg->PrimVtx(v.pos + off, v.uv, (v.col & ~IM_COL32_A_MASK) | ((ImU32)(al * a + 0.5f) << IM_COL32_A_SHIFT));
                }
                done += n;
            }
            fg->PopTextureID();
            fg->PopClipRect();
        }
}
static void glassWindow(ImGuiWindow* w);  // below, with the other glass helpers
static void overlayMotion() {
    ImGuiContext& g = *GImGui;
    for (ImGuiWindow* w : g.Windows) {
        if (!w->Active || w->Hidden || (w->Flags & ImGuiWindowFlags_ChildWindow)) continue;
        if (!(w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip))) continue;
        bool modal = w->Flags & ImGuiWindowFlags_Modal, tip = w->Flags & ImGuiWindowFlags_Tooltip;
        glassWindow(w);  // before the snapshot, so a closing popup fades out as the same glass
        Ghost& gh = g_ghosts[w->ID];  // this frame's image, kept in case it closes before the next one
        gh.lists.clear();
        snapWindowTree(w, gh.lists);
        gh.modal = modal, gh.tooltip = tip, gh.frame = g_frameNo;
        gh.glass = liquid() && !(w->Flags & ImGuiWindowFlags_NoBackground);
        gh.ga = w->Pos, gh.gb = w->Pos + w->Size, gh.gr = w->WindowRounding;
        float dur = modal ? motion::kEmphasis : tip ? motion::kFast : motion::kStandard;
        float zero = launching() ? 1.f : 0.f;
        float a = tw(subId(w->ID, "ov"), 1.f, fd(dur), Ease::Weighted, &zero);
        float dist = modal ? motion::kShiftModal : tip ? motion::kShiftPopup * 0.5f : -motion::kShiftPopup;  // dropdowns drop down
        float dy = g_motion ? std::round((1.f - a) * dist * s) : 0.f;
        xformWindowTree(w, a, ImVec2(0, dy));
        if (modal) g.DimBgRatio = std::min(g.DimBgRatio, a);  // the dim behind a dialog fades with it
    }
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    for (auto it = g_ghosts.begin(); it != g_ghosts.end();) {
        Ghost& gh = it->second;
        if (gh.frame == g_frameNo) { ++it; continue; }  // still open
        float dur = gh.modal ? motion::kStandard : motion::kFast;
        float a = tw(subId(it->first, "ov"), 0.f, fd(dur), Ease::In);
        if (a <= 0.004f || launching()) { it = g_ghosts.erase(it); continue; }
        if (gh.modal) {
            ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_ModalWindowDimBg);
            dim.w *= a;
            ImGuiViewport* vp = ImGui::GetMainViewport();
            fg->AddRectFilled(vp->Pos, vp->Pos + vp->Size, ImGui::ColorConvertFloat4ToU32(dim));
        }
        float dist = gh.modal ? motion::kShiftModal * 0.6f : gh.tooltip ? 0.f : -motion::kShiftPopup;
        ImVec2 off(0, g_motion ? std::round((1.f - a) * dist * s) : 0.f);
        if (gh.glass && liquid()) liquidAt(fg, gh.ga + off, gh.gb + off, lgShape(LG::Popup, gh.gr), a);
        drawGhost(fg, gh, a, off);
        ++it;
    }
}

// fresh state each time the window opens (ImGui's clock restarts with its context)
static void forgetTimedEffects();  // the zoom pill and a lit Settings row, which hold ImGui times
static void motionReset() {
    forgetTimedEffects();
    g_tw.clear();
    g_viewVal.clear();
    g_ghosts.clear();
    g_itemFx.clear();
    g_frameNo = 0;
}
static uint32_t lerpCol(uint32_t a, uint32_t b, float t) { return theme::mix(a, b, t); }

// Vertical glass sheen: lightens the colour of vertices [from, end) toward `tint`, strongest at y0 and gone by
// 55% of the way to y1 (light falling on the upper part of the glass). Only colours change, never alpha or
// positions, so it costs nothing extra to draw and stays out of the way of the motion system.
static void sheenVerts(ImDrawList* dl, int from, float y0, float y1, uint32_t tint, int strength, int to = -1) {
    if (!dl || strength <= 0 || y1 <= y0) return;
    if (to < 0 || to > dl->VtxBuffer.Size) to = dl->VtxBuffer.Size;
    float tr = (float)((tint >> 16) & 255), tg = (float)((tint >> 8) & 255), tb = (float)(tint & 255);
    for (int i = from; i < to; ++i) {
        ImDrawVert& v = dl->VtxBuffer.Data[i];
        float t = std::clamp((v.pos.y - y0) / ((y1 - y0) * 0.55f), 0.f, 1.f);
        float k = strength / 255.f * (1.f - t) * (1.f - t);
        if (k <= 0.f) continue;
        ImU32 c = v.col;
        auto ch = [&](int sh, float to) { return (ImU32)std::lround(((c >> sh) & 255) * (1 - k) + to * k) << sh; };
        v.col = (c & IM_COL32_A_MASK) | ch(IM_COL32_R_SHIFT, tr) | ch(IM_COL32_G_SHIFT, tg) | ch(IM_COL32_B_SHIFT, tb);
    }
}
// light catching the top edge of a rounded glass surface: brightest in the middle, curving down into both corners
static void specularEdge(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, int alpha) {
    if (alpha <= 0 || r <= 2 || b.x - a.x < 2 * r) return;
    float lw = std::max(1.f, s), in = lw * 0.5f;
    dl->PathArcTo(ImVec2(a.x + r, a.y + r), r - in, IM_PI * 1.22f, IM_PI * 1.5f, 6);
    dl->PathArcTo(ImVec2(b.x - r, a.y + r), r - in, IM_PI * 1.5f, IM_PI * 1.78f, 6);
    dl->PathStroke(C(T.specular, alpha), 0, lw);
}
// the softer opposite rim: light bouncing back through the glass along the inside of the bottom edge
static void bounceEdge(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, int alpha) {
    if (alpha <= 0 || r <= 2 || b.x - a.x < 2 * r || b.y - a.y < 2 * r) return;
    float lw = std::max(1.f, s), in = lw * 0.5f;
    dl->PathArcTo(ImVec2(b.x - r, b.y - r), r - in, IM_PI * 0.22f, IM_PI * 0.5f, 6);
    dl->PathArcTo(ImVec2(a.x + r, b.y - r), r - in, IM_PI * 0.5f, IM_PI * 0.78f, 6);
    dl->PathStroke(C(T.specular, alpha), 0, lw);
}

// A glass surface: soft diffused shadow (Dark only), translucent fill with a faint vertical sheen, a 1px white
// hairline and a white specular line along the inside of the top edge. `edge` overrides the hairline (e.g. the
// selected row's accent outline).
// With Liquid Glass the fill, sheen and specular line come from the GPU pass (frosted smoked crystal; `clarity` > 0
// for glass sitting on other glass), and the hairline is drawn on top; `hv` > 0 adds the pointer sheen.
static void glassPanel(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, uint32_t fill, int alpha, bool shadow = true,
                       uint32_t edge = 0, int edgeAlpha = 0, float clarity = 0.f, float hv = 0.f) {
    if (b.x - a.x < 1 || b.y - a.y < 1) return;
    bool lgOn = liquid() && (fill == CARD || fill == CARD_HI);
    // The shadow is drawn as rings that start at the panel's edge and go outwards (and a little down). Filled
    // shapes would also sit under the translucent fill and darken the glass from inside.
    if (shadow && T.shadowAlpha > 0)
        for (int i = 3; i >= 1; --i) {
            float g = i * 3.f * s, h = g * 0.5f;
            dl->AddRect(a - ImVec2(h, h - g * 0.35f), b + ImVec2(h, h + g * 0.35f), C(0x000000, T.shadowAlpha / (i * 2 + 1)), r + h, 0, g);
        }
    float lw = std::max(1.f, s);
    if (lgOn) {
        if (T.mode == theme::Oled && T.ambientAlpha > 0) {
            // OLED's light: a thin faint halo hugging this panel's edge, under the glass so its rim bends it
            lg::Shape h;
            h.halo = true, h.radius = r, h.tint = T.ambient, h.tintA = T.ambientAlpha / 255.f;
            h.haloOut = 12 * s, h.haloIn = 7 * s;
            liquidAt(dl, a, b, h);
        }
        lg::Shape sh = lgShape(LG::Panel, r);
        sh.clarity = clarity;
        if (fill == CARD_HI) sh.tintA = std::min(0.9f, sh.tintA + 0.08f), sh.accentRim *= 2.2f;  // selected: lifted, accent-lit edge
        lgPointer(sh, hv);
        liquidAt(dl, a, b, sh);
        if (edgeAlpha > 0) dl->AddRect(a, b, C(edge, edgeAlpha), r, 0, lw);
        else dl->AddRect(a, b, C(T.hairline, T.hairlineAlpha), r, 0, lw);
        return;
    }
    int vtx = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, C(fill, alpha), r);
    sheenVerts(dl, vtx, a.y, std::min(b.y, a.y + 200 * s), T.specular, T.sheenAlpha);
    if (edgeAlpha > 0) dl->AddRect(a, b, C(edge, edgeAlpha), r, 0, lw);
    else dl->AddRect(a, b, C(T.hairline, T.hairlineAlpha), r, 0, lw);
    specularEdge(dl, a, b, r, T.specularAlpha);
    bounceEdge(dl, a, b, r, T.bounceAlpha);
}

// Menus, dropdowns, popovers, tooltips and dialogs are drawn by Dear ImGui itself as one flat fill. Once a frame
// is laid out, turn that fill into floating glass: a vertical sheen on its own vertices, a soft shadow, a slightly
// brighter hairline than cards get, and the top-edge highlight. Content colours are left alone.
static void glassWindow(ImGuiWindow* w) {
    ImDrawList* dl = w ? w->DrawList : nullptr;
    if (!dl || dl->VtxBuffer.Size == 0) return;
    // the window's background is the first thing in its draw list: every vertex of that one colour, from the start
    // (a window without a background starts with its content instead: no sheen there)
    int n = 0;
    if (!(w->Flags & ImGuiWindowFlags_NoBackground)) {
        ImU32 rgb = dl->VtxBuffer.Data[0].col & ~IM_COL32_A_MASK;
        while (n < dl->VtxBuffer.Size && (dl->VtxBuffer.Data[n].col & ~IM_COL32_A_MASK) == rgb) ++n;
    }
    float r = w->WindowRounding;  // popups, menus and dialogs each have their own
    ImVec2 a = w->Pos, b = w->Pos + w->Size;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    if (n > 0 && liquid()) {
        // Liquid Glass: the GPU pass has to run before anything of the popup is drawn, so its callback goes to the
        // front of the popup's draw list (after the modal dim ImGui puts there later, so a dialog's glass shows the
        // dimmed page). The markers go at the end; motion transforms reach them like every other vertex.
        lg::Shape sh = lgShape(LG::Popup, r);
        sh.markerVtx = dl->VtxBuffer.Size;
        ImU32 col = C(0xFFFFFF);
        ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        dl->PushClipRect(vp->Pos, vp->Pos + vp->Size, false);
        dl->PrimReserve(6, 6);
        ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
        for (int i = 0; i < 6; ++i) dl->PrimWriteIdx((ImDrawIdx)(base + i));
        for (int i = 0; i < 6; ++i) dl->PrimWriteVtx(i < 3 ? a : b, uv, col);
        dl->PopClipRect();
        ImDrawCmd cb = dl->CmdBuffer[0];
        cb.ClipRect = ImVec4(vp->Pos.x, vp->Pos.y, vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y);
        cb.ElemCount = 0, cb.IdxOffset = 0;
        cb.UserCallback = lg::drawCallback;
        cb.UserCallbackData = (void*)(intptr_t)lg::add(sh);
        cb.UserCallbackDataSize = 0, cb.UserCallbackDataOffset = -1;
        ImDrawCmd rs = cb;
        rs.UserCallback = ImDrawCallback_ResetRenderState, rs.UserCallbackData = nullptr;
        dl->CmdBuffer.push_front(rs);
        dl->CmdBuffer.push_front(cb);
    } else if (n > 0) {
        sheenVerts(dl, 0, a.y, std::min(b.y, a.y + 220 * s), T.specular, T.sheenAlpha, n);
    }
    dl->PushClipRect(vp->Pos, vp->Pos + vp->Size, false);
    // soft elevation shadow: rings going outwards from the edge, so nothing darkens the frosted fill itself
    if (T.shadowAlpha > 0 && n > 0)
        for (int i = 4; i >= 1; --i) {
            float g = i * 3.5f * s, h = g * 0.5f + 1.f;  // +1: leave the hairline at the edge untouched
            dl->AddRect(a - ImVec2(h, h), b + ImVec2(h, h + g * 0.4f), C(0x000000, T.shadowAlpha * 2 / (i * 2 + 2)), r + h, 0, g);
        }
    // the 1px hairline: without it a black OLED dialog or menu would melt into the black page behind it
    if (n > 0 && T.popupHairlineAlpha > 0)
        dl->AddRect(ImFloor(a) + ImVec2(0.5f, 0.5f), ImFloor(b) - ImVec2(0.5f, 0.5f), C(T.hairline, T.popupHairlineAlpha), r, 0, 1.f);
    if (!(liquid() && n > 0)) {  // the GPU pass draws its own bevels
        specularEdge(dl, a, b, r, T.specularAlpha);
        if (n > 0) bounceEdge(dl, a, b, r, T.bounceAlpha);
    }
    dl->PopClipRect();
}

// ---------------------------------------------------------------- widgets

static void textColored(ImFont* f, uint32_t col, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ImGui::PushFont(f);
    ImGui::PushStyleColor(ImGuiCol_Text, V(col));
    ImGui::TextV(fmt, ap);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    va_end(ap);
}
static void muted(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ImGui::PushFont(fSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, V(MUTED));
    ImGui::PushTextWrapPos(0.f);
    ImGui::TextWrappedV(fmt, ap);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
    va_end(ap);
}

// Cards are glass panels. The child window itself is transparent; endCard() draws the glass in the parent's
// draw list, which ImGui renders before the child's, so the panel lands underneath the card's content.
// The Settings page has its own card and row style (LiteDock's Settings): 16px-radius cards with 22px padding,
// rows straight on the card with hairlines between them, pill buttons and 42x24 switches.
static bool g_setUi = false;
static bool g_escUsed = false;  // something inside Settings used this frame's Esc (a confirm), so the page doesn't also go back
static int g_cardRows = 0;  // settings rows drawn so far in the current card (a hairline goes above every row but the first)
static float g_rowsTop = 0, g_rowsBot = 0;  // the current card's rows (screen y): they sit in one rounded inner card
static constexpr uint32_t kCardGhost = 0xFE000001, kCardDanger = 0xFE000002;  // Settings: "Good to know" and danger cards
// A Settings card. No backdrop blur on purpose: the cards scroll, and blur under scrolling cards costs every frame.
// Liquid Glass gives them its rims (a top specular line, a soft bottom rim) and a shadow over a smoked fill;
// OLED cards are #000 with a 1px hairline and nothing glowing behind them; Frosted and Solid keep calmer fills.
static void settingsCardPanel(ImDrawList* dl, ImVec2 a, ImVec2 b, uint32_t kind) {
    if (b.x - a.x < 1 || b.y - a.y < 1) return;
    float r = 16 * s, lw = std::max(1.f, s);
    bool oled = T.mode == theme::Oled;
    if (kind == kCardGhost) {  // "Good to know": a transparent card, hairline only
        dl->AddRect(a, b, C(T.hairline, T.hairlineAlpha), r, 0, lw);
        return;
    }
    if (!oled && T.shadowAlpha > 0)
        for (int i = 3; i >= 1; --i) {
            float g = i * 3.f * s, h = g * 0.5f;
            dl->AddRect(a - ImVec2(h, h - g * 0.35f), b + ImVec2(h, h + g * 0.35f), C(0x000000, T.shadowAlpha / (i * 2 + 1)), r + h, 0, g);
        }
    if (oled) dl->AddRectFilled(a, b, C(0x000000), r);
    else if (T.glass == theme::Liquid) dl->AddRectFilled(a, b, C(0x11141D, 184), r);  // rgba(17,20,29,.72)
    else dl->AddRectFilled(a, b, C(CARD, T.glass == theme::Solid ? 255 : T.glassAlpha), r);
    uint32_t edge = kind == kCardDanger ? RED : T.hairline;
    int edgeA = kind == kCardDanger ? 110 : T.hairlineAlpha;
    dl->AddRect(a, b, C(edge, edgeA), r, 0, lw);
    if (T.glass == theme::Liquid) {  // the glass rims, without the blur
        specularEdge(dl, a, b, r, (int)(T.lgSpecTop * 255 * (oled ? 0.6f : 0.8f)));
        bounceEdge(dl, a, b, r, (int)(T.lgSpecBottom * 255 * 0.7f));
    } else {
        specularEdge(dl, a, b, r, T.specularAlpha);
    }
}

static ImVector<uint32_t> g_cardBg;
static constexpr float kCardR = 12;  // card corner radius (unscaled); controls use 8, small marks 4
static bool beginCard(const char* id, ImVec2 size, uint32_t bg = CARD) {
    g_cardBg.push_back(bg);
    g_cardRows = 0;
    g_rowsTop = 1e9f, g_rowsBot = -1e9f;
    itemFxBegin(ImGui::GetID(id));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, g_setUi ? ImVec2(22 * s, 22 * s) : ImVec2(20 * s, 20 * s));
    ImGuiChildFlags cf = ImGuiChildFlags_AlwaysUseWindowPadding;
    if (size.y == 0) cf |= ImGuiChildFlags_AutoResizeY;
    bool r = ImGui::BeginChild(id, size, cf, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    g_itemFx.back().child = ImGui::GetCurrentWindow();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    return r;
}
static void endCard() {
    ImGui::EndChild();
    uint32_t bg = CARD;
    if (!g_cardBg.empty()) {
        bg = g_cardBg.back();
        g_cardBg.pop_back();
    }
    bool selected = bg == CARD_HI;  // selected rows: lifted glass with a quiet accent hairline
    if (g_setUi) {
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImDrawList* pdl = ImGui::GetWindowDrawList();
        settingsCardPanel(pdl, a, b, bg);
        if (g_rowsBot > g_rowsTop) {  // the rows' inner card (spec v3): a rounded panel inside the section card
            ImVec2 i0(a.x + 22 * s, g_rowsTop), i1(b.x - 22 * s, g_rowsBot);
            bool oled = T.mode == theme::Oled;
            pdl->AddRectFilled(i0, i1, oled ? C(0x000000) : C(0xFFFFFF, 9), 12 * s);
            pdl->AddRect(i0, i1, C(0xFFFFFF, oled ? 26 : 18), 12 * s, 0, std::max(1.f, s));
        }
    } else {
        glassPanel(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), kCardR * s, bg,
                   bg == CARD || selected ? T.glassAlpha : 255, true, selected ? ACCENT_BORDER : 0, selected ? 150 : 0);
    }
    itemFxEnd(localPos(ImGui::GetItemRectMin()));  // the card and its glass appear / move together
}

// A card's heading (16px semibold) with an optional one-line description under it.
static void cardTitle(const char* title, const char* sub = nullptr) {
    if (g_setUi) {  // Settings: a bold title with one grey line 4px under it; the rows follow straight away
        bool danger = !g_cardBg.empty() && g_cardBg.back() == kCardDanger;
        textColored(fBold, danger ? RED : TEXT, "%s", title);
        if (sub) {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + 3 * s);  // 4px under the title
            muted("%s", sub);
        }
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + 14 * s);
        ImGui::Dummy(ImVec2(0, 0));
        return;
    }
    ImGui::PushFont(fHead);
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    if (sub) {
        ImGui::Dummy(ImVec2(0, -4 * s));
        muted("%s", sub);
    }
    ImGui::Dummy(ImVec2(0, 6 * s));
}

// Buttons: hover and press colours ease in and out (fast), and a held button presses in slightly. The colours
// follow the previous frame's hover/press state, which ImGui knows before the button is drawn again.
static ImVec4 mix4(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}
static int g_btnStyled = 0;  // > 0 while coloredButton() draws: it brings its own fill, border and text colours
// A minus or plus drawn by button() itself, centred on the button by geometry (not a font glyph, which ImGui centres
// by the font's line box, so it can sit a pixel or more off). Set around one button() call.
enum BtnGlyph { BG_NONE, BG_MINUS, BG_PLUS };
static int g_btnGlyph = BG_NONE;
static void drawBtnGlyph(ImDrawList* dl, ImVec2 mn, ImVec2 mx, int kind, ImU32 col) {
    // the icon set's proportions: a 24-unit grid, the minus 12 units long, the plus 14, at the set's stroke weight
    float px = std::round(ImGui::GetFontSize() * 1.15f);
    int t = std::max(1, (int)std::lround(px * icons::kStroke / 24.f + 0.3f));
    // a stroke of t px is crisp when its middle is on a pixel edge (t even) or a pixel centre (t odd)
    auto snap = [&](float v) { return t % 2 == 0 ? std::round(v) : std::floor(v) + 0.5f; };
    float cx = snap((mn.x + mx.x) * 0.5f), cy = snap((mn.y + mx.y) * 0.5f);
    auto len = [&](float units) {  // whole pixels with the stroke's parity, so both ends land on pixel edges
        int l = std::max(t + 2, (int)std::lround(px * units / 24.f));
        if ((l - t) % 2) ++l;
        return (float)l;
    };
    float h = t * 0.5f, r = h;
    float L = len(kind == BG_PLUS ? 14.f : 12.f) * 0.5f;
    dl->AddRectFilled(ImVec2(cx - L, cy - h), ImVec2(cx + L, cy + h), col, r);
    if (kind == BG_PLUS) dl->AddRectFilled(ImVec2(cx - h, cy - L), ImVec2(cx + h, cy + L), col, r);
}
static bool button(const char* label, const ImVec2& size = ImVec2(0, 0)) {
    ImGuiContext& g = *GImGui;
    ImGuiID id = ImGui::GetID(label);
    bool hov = g.HoveredIdPreviousFrame == id, held = g.ActiveIdPreviousFrame == id;
    float hv = tw(subId(id, "hv"), hov ? 1.f : 0.f, fd(motion::kFast));
    float pv = tw(subId(id, "pv"), held && hov ? 1.f : 0.f, fd(motion::kFast));
    const ImGuiStyle& st = ImGui::GetStyle();
    ImVec4 c = mix4(mix4(st.Colors[ImGuiCol_Button], st.Colors[ImGuiCol_ButtonHovered], hv), st.Colors[ImGuiCol_ButtonActive], pv);
    ImGui::PushStyleColor(ImGuiCol_Button, c);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, c);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, c);
    int pushed = 3;
    if (!g_btnStyled) {
        // secondary: glass fill with a hairline. Ghost buttons (the caller made the fill transparent) stay borderless,
        // and a text colour the caller chose (a red delete, say) is kept.
        bool ghost = st.Colors[ImGuiCol_Button].w <= 0.f;
        ImGui::PushStyleColor(ImGuiCol_Border, ghost ? V(0, 0) : V(T.tint, T.ctlEdgeAlpha / 255.f));
        ++pushed;
        if (ImGui::ColorConvertFloat4ToU32(st.Colors[ImGuiCol_Text]) == ImGui::ColorConvertFloat4ToU32(V(TEXT))) {
            ImGui::PushStyleColor(ImGuiCol_Text, V(T.ctlText));
            ++pushed;
        }
    }
    float btnR = g_setUi ? 99.f * s : 8.f * s;  // every button shares the 8px control radius; Settings uses pills
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, btnR);
    int vtx = DL()->VtxBuffer.Size;
    // Liquid Glass: a secondary (glass) button is a clear glass pill under ImGui's light fill, and catches the pointer.
    // Its rectangle is worked out the way ImGui::Button lays it out.
    if (!g_btnStyled && liquid() && st.Colors[ImGuiCol_Button].w > 0.f && !ImGui::GetCurrentWindow()->SkipItems) {
        ImVec2 ls = ImGui::CalcTextSize(label, nullptr, true);
        ImVec2 bsz = ImGui::CalcItemSize(size, ls.x + st.FramePadding.x * 2, ls.y + st.FramePadding.y * 2);
        ImVec2 bp = ImGui::GetCursorScreenPos();
        lg::Shape sh = lgShape(LG::Pill, std::min(btnR, bsz.y * 0.5f));
        sh.tintA = 0.02f, sh.specTop *= 0.8f;
        lgPointer(sh, hv);
        liquidAt(DL(), bp, bp + bsz, sh);
    }
    bool r = ImGui::Button(label, size);
    if (g_btnGlyph && !ImGui::GetCurrentWindow()->SkipItems)
        drawBtnGlyph(DL(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), g_btnGlyph, ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(pushed);
    if (g_motion && pv > 0.f) {
        ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        xformVerts(DL(), vtx, 1.f, ImVec2(0, 0), (mn + mx) * 0.5f, 1.f - (1.f - motion::kPressScale) * pv);
    }
    return r;
}

// Checkbox: an 18px box centred in a normal row height, so it lines up with buttons and fields beside it. The box
// fills with the accent and the tick fades and scales in (fast); hover eases too.
static bool checkbox(const char* label, bool* v) {
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGuiID id = win->GetID(label);
    ImVec2 ls = ImGui::CalcTextSize(label, nullptr, true);
    float fh = ImGui::GetFrameHeight(), sq = std::round(std::min(fh, 18 * s));
    ImVec2 pos = win->DC.CursorPos;
    ImVec2 bpos(pos.x, std::round(pos.y + (fh - sq) / 2));
    ImRect box(bpos, bpos + ImVec2(sq, sq));
    ImRect bb(pos, pos + ImVec2(sq + (ls.x > 0 ? st.ItemInnerSpacing.x + 2 * s + ls.x : 0), fh));
    ImGui::ItemSize(bb, st.FramePadding.y);
    if (!ImGui::ItemAdd(bb, id)) return false;
    bool hov, held;
    bool pressed = ImGui::ButtonBehavior(bb, id, &hov, &held);
    if (pressed) {
        *v = !*v;
        ImGui::MarkItemEdited(id);
    }
    float t = tw(subId(id, "on"), *v ? 1.f : 0.f, fd(motion::kFast));
    float hv = tw(subId(id, "hv"), hov ? 1.f : 0.f, fd(motion::kFast));
    float r = 4 * s;  // checked it fills with the accent and gets a tick in the accent's ink
    uint32_t frame = lerpCol(FRAME, T.frameHover, hv), fill = lerpCol(ACCENT, ACCENT_HI, hv);
    ImDrawList* dl = DL();
    dl->AddRectFilled(box.Min, box.Max, C(lerpCol(frame, fill, t)), r);
    if (T.accentEdge || t < 1.f)
        dl->AddRect(box.Min, box.Max, t > 0.5f && T.accentEdge ? C(ACCENT_BORDER) : C(T.hairline, (int)(T.hairlineAlpha + 30 * (1 - t))), r, 0, std::max(1.f, s));
    if (t > 0.f) {
        ImVec2 c = box.GetCenter();
        float k = sq * 0.5f;
        int vtx = dl->VtxBuffer.Size;
        dl->PathLineTo(c + ImVec2(-0.42f, 0.02f) * k);
        dl->PathLineTo(c + ImVec2(-0.12f, 0.32f) * k);
        dl->PathLineTo(c + ImVec2(0.45f, -0.3f) * k);
        dl->PathStroke(C(ON_ACCENT, (int)(255 * t)), 0, std::max(1.6f, 2.2f * s));
        if (g_motion) xformVerts(dl, vtx, 1.f, ImVec2(0, 0), c, 0.6f + 0.4f * t);  // the tick scales in
    }
    ImGui::RenderNavCursor(bb, id);
    if (ls.x > 0) ImGui::RenderText(ImVec2(box.Max.x + st.ItemInnerSpacing.x + 2 * s, pos.y + st.FramePadding.y), label);
    return pressed;
}

static bool coloredButton(const char* label, uint32_t base, uint32_t hover, ImVec2 size = ImVec2(0, 0), uint32_t text = 0xFFFFFF,
                          int edgeAlpha = -1, uint32_t edge = 0) {
    // solid fills: no hairline unless the caller asks for one
    if (edgeAlpha < 0) edge = base, edgeAlpha = 0;
    ImGui::PushStyleColor(ImGuiCol_Border, V(edge, edgeAlpha / 255.f));
    ImGui::PushStyleColor(ImGuiCol_Button, V(base));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V(hover));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, V(base));
    ImGui::PushStyleColor(ImGuiCol_Text, V(text));
    ImGui::PushFont(fSemi);
    ++g_btnStyled;
    bool r = button(label, size);
    --g_btnStyled;
    ImGui::PopFont();
    ImGui::PopStyleColor(5);
    return r;
}
static bool accentButton(const char* label, ImVec2 size = ImVec2(0, 0)) {
    // an accent close to the card colour (e.g. a very dark accent on Dark / OLED) gets an outline so the button stays visible
    if (T.accentEdge) return coloredButton(label, ACCENT, ACCENT_HI, size, ON_ACCENT, 255, ACCENT_BORDER);
    return coloredButton(label, ACCENT, ACCENT_HI, size, ON_ACCENT);
}
static bool dangerButton(const char* label, ImVec2 size = ImVec2(0, 0)) {
    return coloredButton(label, DANGER_BG, DANGER_HI, size, DANGER_TEXT, T.statusEdgeAlpha / 2, RED);  // quiet red fill, faint red edge
}

// A small "are you sure?" dialog for things that can't be undone. Open it with ImGui::OpenPopup(id) in the
// same ID scope; returns true once, on the frame the user confirms. Escape or Cancel closes it.
static bool confirmPopup(const char* id, const char* title, const char* body, const char* confirm) {
    bool yes = false;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(400 * s, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * s, 20 * s));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12 * s);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, V(POPUP, liquid() ? 0.f : 1.f));  // Liquid Glass draws its own
    if (ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::PushFont(fHead);
        ImGui::TextWrapped("%s", title);
        ImGui::PopFont();
        ImGui::PushTextWrapPos(0);
        muted("%s", body);
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 12 * s));
        float bw = 120 * s;
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - bw * 2 - 8 * s);
        if (button("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::SameLine(0, 8 * s);
        if (dangerButton(confirm, ImVec2(bw, 0))) {
            yes = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    return yes;
}

static bool toggle(const char* id, bool* v) {
    float h = (g_setUi ? 24 : 20) * s, w = (g_setUi ? 42 : 36) * s;  // Settings uses LiteDock's 42x24 switch
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool changed = false;
    if (ImGui::InvisibleButton(id, ImVec2(w, h))) {  // mouse click, or Space/Enter with keyboard focus
        *v = !*v;
        changed = true;
    }
    bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImGuiID id0 = ImGui::GetItemID();
    float t = tw(id0, *v ? 1.f : 0.f, mv(motion::kStandard), Ease::Weighted);  // the knob slides
    float c = g_motion ? t : (*v ? 1.f : 0.f);
    float hv = tw(subId(id0, "hv"), hov ? 1.f : 0.f, fd(motion::kFast));
    float pv = tw(subId(id0, "pv"), held ? 1.f : 0.f, fd(motion::kFast));
    uint32_t off = lerpCol(TOGGLE_OFF, TOGGLE_OFF_HI, hv), on = lerpCol(ACCENT, ACCENT_HI, hv);
    DL()->AddRectFilled(p, p + ImVec2(w, h), C(lerpCol(off, on, c)), h / 2);
    float r = h / 2 - 3.f * s;
    if (T.accentEdge && c > 0.f) DL()->AddRect(p, p + ImVec2(w, h), C(ACCENT_BORDER), h / 2, 0, 1.f * s);
    else if (c < 1.f) DL()->AddRect(p, p + ImVec2(w, h), C(T.hairline, (int)(T.hairlineAlpha * (1.f - c))), h / 2, 0, 1.f * s);
    ImVec2 kc(p.x + h / 2 + t * (w - h), p.y + h / 2);
    int vtx = DL()->VtxBuffer.Size;
    // Liquid Glass: while pressed the knob turns into a clear droplet that bends the track under it, then settles
    // back into the solid knob on release (same fast timing as before)
    float drop = liquid() ? pv : 0.f;
    if (drop > 0.f) {
        float dr = r + 2.f * s;
        lg::Shape sh = lgShape(LG::Droplet, dr);
        lgPointer(sh, hv);
        liquidAt(DL(), kc - ImVec2(dr, dr), kc + ImVec2(dr, dr), sh, drop);
    }
    DL()->AddCircleFilled(kc + ImVec2(0, 0.75f * s), r + 0.5f * s, C(0x000000, (int)(36 * (1.f - drop))), 24);  // knob shadow
    DL()->AddCircleFilled(kc, r, C(0xEEF0F4, (int)(255 * (1.f - 0.85f * drop))), 24);  // the same light knob as the slider, on or off
    if (g_motion && pv > 0.f) xformVerts(DL(), vtx, 1.f, ImVec2(0, 0), kc, 1.f - 0.12f * pv);  // knob squeezes while pressed
    return changed;
}

// label + description on the left, switch on the right
static bool toggleRow(const char* label, const char* desc, bool* v) {
    ImGui::PushID(label);
    float avail = ImGui::GetContentRegionAvail().x;
    ImVec2 start = ImGui::GetCursorScreenPos();
    float startX = ImGui::GetCursorPosX();
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(startX + avail - 60 * s);
    ImGui::PushFont(fSemi);
    ImGui::TextWrapped("%s", label);
    ImGui::PopFont();
    if (desc) {
        ImGui::PushFont(fSmall);
        ImGui::PushStyleColor(ImGuiCol_Text, V(MUTED));
        ImGui::TextWrapped("%s", desc);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImVec2 end = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(start.x + avail - 36 * s, start.y + 2 * s));
    bool ch = toggle("##t", v);
    ImGui::SetCursorScreenPos(end);
    ImGui::Dummy(ImVec2(0, 8 * s));
    ImGui::PopID();
    return ch;
}

// One slider for the whole app: a slim recessed track, the accent fill up to the value, a round neutral knob and,
// when `fmt` is given, a readout on the right whose width is fixed from the widest value (so nothing shifts while
// dragging). Linear or logarithmic (ImGuiSliderFlags_Logarithmic); arrow keys step it while it has keyboard focus.
static bool sliderCore(const char* id, float* v, float lo, float hi, bool logScale, float step, const char* text,
                       float readoutW) {
    ImGui::PushID(id);
    float w = ImGui::CalcItemWidth(), h = ImGui::GetFrameHeight();
    float gap = readoutW > 0 ? 12 * s : 0, trackW = std::max(40 * s, w - readoutW - gap);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##sl", ImVec2(trackW, h));
    ImGuiID iid = ImGui::GetItemID();
    bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive(), changed = false;
    float kr = 7 * s, x0 = p.x + kr, x1 = p.x + trackW - kr;
    bool lg = logScale && lo > 0 && hi > lo;
    auto toT = [&](float x) {
        x = std::clamp(x, lo, hi);
        if (hi <= lo) return 0.f;
        return lg ? std::log(x / lo) / std::log(hi / lo) : (x - lo) / (hi - lo);
    };
    auto fromT = [&](float t) { return lg ? lo * std::pow(hi / lo, t) : lo + t * (hi - lo); };
    if (act) {
        float t = std::clamp((ImGui::GetIO().MousePos.x - x0) / std::max(1.f, x1 - x0), 0.f, 1.f);
        float nv = fromT(t);
        if (nv != *v) *v = nv, changed = true;
    }
    if (ImGui::IsItemFocused() && !act) {
        // Left/Right step the value; the slider owns them while focused so keyboard navigation doesn't also jump away.
        // Up/Down stay with navigation, so you can still move to the next control.
        ImGui::SetKeyOwner(ImGuiKey_LeftArrow, iid);
        ImGui::SetKeyOwner(ImGuiKey_RightArrow, iid);
        float d = ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, iid)    ? -step
                  : ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, iid) ? step : 0.f;
        if (d != 0) {
            float nv = std::clamp(*v + d, lo, hi);
            if (nv != *v) *v = nv, changed = true;
        }
    }
    float t = toT(*v), cy = std::round(p.y + h / 2);
    float hv = tw(subId(iid, "hv"), hov || act ? 1.f : 0.f, fd(motion::kFast));
    float th = 4 * s;
    DL()->AddRectFilled(ImVec2(x0 - kr + 1 * s, cy - th / 2), ImVec2(x1 + kr - 1 * s, cy + th / 2), C(T.tint, T.ctlHoverAlpha), th / 2);
    float kx = x0 + t * (x1 - x0);
    if (kx > x0 - kr + th) DL()->AddRectFilled(ImVec2(x0 - kr + 1 * s, cy - th / 2), ImVec2(kx, cy + th / 2), C(lerpCol(ACCENT, ACCENT_HI, hv)), th / 2);
    // Liquid Glass: while dragged the knob becomes a larger clear droplet that magnifies the track and fill under it,
    // and settles back into the solid knob on release
    float drop = liquid() ? tw(subId(iid, "drop"), act ? 1.f : 0.f, fd(motion::kFast)) : 0.f;
    if (act && !liquid()) DL()->AddCircleFilled(ImVec2(kx, cy), kr + 5 * s, C(ACCENT, 46), 32);  // pressed: a soft accent halo
    if (drop > 0.f) {
        float dr = kr + 5 * s;
        lg::Shape sh = lgShape(LG::Droplet, dr);
        lgPointer(sh, drop);
        liquidAt(DL(), ImVec2(kx - dr, cy - dr), ImVec2(kx + dr, cy + dr), sh, drop);
    }
    DL()->AddCircleFilled(ImVec2(kx, cy + 0.75f * s), kr + 0.5f * s, C(0x000000, (int)(60 * (1.f - drop))), 28);  // knob shadow
    DL()->AddCircleFilled(ImVec2(kx, cy), kr + hv * 1.f * s, C(0xEEF0F4, (int)(255 * (1.f - 0.85f * drop))), 28);
    if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) DL()->AddCircle(ImVec2(kx, cy), kr + 3 * s, C(T.focus), 28, 1.5f * s);
    if (readoutW > 0 && text) {
        ImVec4 ib = inkBounds(text);  // right-aligned by its ink, its figures level with the track
        textCentred(DL(), ImVec2(p.x + trackW + gap + readoutW - ib.z, cy), C(TEXT_SOFT), text, true);
        ImGui::SameLine(0, 0);
        ImGui::Dummy(ImVec2(gap + readoutW, h));
    }
    ImGui::PopID();
    return changed;
}
// sizeFmt: when fmt changes with the value (like "Off" at 0), the format the readout is sized for, so the track
// doesn't change length under the cursor.
static bool slider(const char* id, int* v, int lo, int hi, const char* fmt = "%d", ImGuiSliderFlags flags = 0,
                   const char* sizeFmt = nullptr) {
    char a[64] = "", b[64] = "", cur[64] = "";
    float rw = 0;
    if (fmt && *fmt) {  // the readout is as wide as the widest value it can show
        snprintf(a, sizeof a, fmt, lo), snprintf(b, sizeof b, fmt, hi), snprintf(cur, sizeof cur, fmt, *v);
        rw = std::max({ImGui::CalcTextSize(a).x, ImGui::CalcTextSize(b).x, ImGui::CalcTextSize(cur).x});
        if (sizeFmt) {
            snprintf(a, sizeof a, sizeFmt, lo), snprintf(b, sizeof b, sizeFmt, hi);
            rw = std::max({rw, ImGui::CalcTextSize(a).x, ImGui::CalcTextSize(b).x});
        }
    }
    float f = (float)*v;
    bool ch = sliderCore(id, &f, (float)lo, (float)hi, flags & ImGuiSliderFlags_Logarithmic, 1.f, cur, rw);
    int nv = std::clamp((int)std::lround(f), lo, hi);
    if (ch && nv != *v) {
        *v = nv;
        return true;
    }
    return false;
}
static bool sliderF(const char* id, float* v, float lo, float hi, const char* fmt = "%.1f", ImGuiSliderFlags flags = 0) {
    char a[64] = "", b[64] = "", cur[64] = "";
    float rw = 0;
    if (fmt && *fmt) {
        snprintf(a, sizeof a, fmt, lo), snprintf(b, sizeof b, fmt, hi), snprintf(cur, sizeof cur, fmt, *v);
        rw = std::max({ImGui::CalcTextSize(a).x, ImGui::CalcTextSize(b).x, ImGui::CalcTextSize(cur).x});
    }
    float f = *v;
    bool ch = sliderCore(id, &f, lo, hi, flags & ImGuiSliderFlags_Logarithmic, (hi - lo) / 100.f, cur, rw);
    if (ch) *v = std::round(f * 10.f) / 10.f;
    return ch;
}

// Combo boxes: ImGui's filled triangle is swapped for the icon set's chevron, and a preview too long for the box
// ends in "…" instead of running under the chevron.
static std::string fitText(const std::string& t, float maxW) {
    if (ImGui::CalcTextSize(t.c_str(), nullptr, true).x <= maxW) return t;
    std::string r = t;
    while (!r.empty()) {
        while (!r.empty() && ((unsigned char)r.back() & 0xC0) == 0x80) r.pop_back();  // continuation bytes of the last character
        if (!r.empty()) r.pop_back();                                                    // and its first byte: one whole character
        if (ImGui::CalcTextSize((r + "…").c_str()).x <= maxW) break;
    }
    return r + "…";
}
static bool beginCombo(const char* id, const char* preview, ImGuiComboFlags flags = 0) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::CalcItemWidth(), h = ImGui::GetFrameHeight(), pad = ImGui::GetStyle().FramePadding.x;
    if (flags & ImGuiComboFlags_NoPreview) {  // a bare chevron button: hide ImGui's triangle, centre the chevron
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
        bool open = ImGui::BeginCombo(id, preview, flags);
        ImGui::PopStyleColor();
        ImVec2 ts = ImGui::CalcTextSize(I_DOWN);
        float bx = p.x;  // without a preview ImGui makes the box exactly one frame height wide
        dl->AddText(ImVec2(std::round(bx + (h - ts.x) / 2), std::round(p.y + (h - ts.y) / 2)), C(open ? TEXT : TEXT_SOFT), open ? I_UP : I_DOWN);
        return open;
    }
    float chev = ImGui::GetFontSize();
    std::string pv = fitText(preview ? preview : "", w - pad * 2 - chev - 4 * s);
    bool open = ImGui::BeginCombo(id, pv.c_str(), flags | ImGuiComboFlags_NoArrowButton);
    ImVec2 ts = ImGui::CalcTextSize(I_DOWN);
    dl->AddText(ImVec2(std::round(p.x + w - pad - ts.x + 2 * s), std::round(p.y + (h - ts.y) / 2)), C(open ? TEXT_SOFT : MUTED),
                open ? I_UP : I_DOWN);
    return open;
}

// Segmented control: a recessed 8px track; the selected item is a raised glass tile (hairline and specular edge)
// that slides to a new choice with the weighted ease. `*sel` may be -1 for "none of these" (no tile). `h` 0 = 32px.
static bool segmented(const char* id, const std::vector<std::string>& items, int* sel, float width = 0, float h = 0) {
    ImGui::PushID(id);
    if (h <= 0) h = 32 * s;
    float w = width > 0 ? width : ImGui::GetContentRegionAvail().x;
    ImVec2 p = ImGui::GetCursorScreenPos();
    float tr = 8 * s;
    DL()->AddRectFilled(p, p + ImVec2(w, h), C(T.tint, T.fieldAlpha), tr);
    DL()->AddRect(p, p + ImVec2(w, h), C(T.hairline, T.hairlineAlpha), tr, 0, std::max(1.f, s));
    if (items.empty()) {
        ImGui::Dummy(ImVec2(w, h));
        ImGui::PopID();
        return false;
    }
    float iw = w / items.size(), in = 3 * s, pr = tr - in;
    bool changed = false;
    bool has = *sel >= 0 && *sel < (int)items.size();
    // the tile slides to its new place (snaps with reduced motion) and fades in / out with a selection
    int cur = has ? *sel : 0;
    float px = tw(ImGui::GetID("##pill"), (float)cur, g_layoutSnap ? 0.f : mv(motion::kStandard), Ease::Weighted);
    float pa = tw(ImGui::GetID("##pilla"), has ? 1.f : 0.f, fd(motion::kFast));
    if (pa > 0.f) {
        ImVec2 a = p + ImVec2(iw * px, 0) + ImVec2(in, in), b = p + ImVec2(iw * (px + 1), h) - ImVec2(in, in);
        if (liquid()) {  // a clear Liquid Glass pill sliding over the track, with a sheen that follows the pointer
            float hvc = tw(ImGui::GetID("##ctlhv"), ImGui::IsMouseHoveringRect(p, p + ImVec2(w, h)) ? 1.f : 0.f, fd(motion::kFast));
            lg::Shape sh = lgShape(LG::Pill, pr);
            sh.tintA += T.ctlActiveAlpha / 255.f;  // the pill stays as visible as the raised tile was
            lgPointer(sh, hvc);
            liquidAt(DL(), a, b, sh, pa);
        } else {
            DL()->AddRectFilled(a, b, C(T.tint, (int)(T.ctlActiveAlpha * 1.4f * pa)), pr);
        }
        DL()->AddRect(a, b, C(T.hairline, (int)(T.popupHairlineAlpha * pa)), pr, 0, std::max(1.f, s));
        if (!liquid()) specularEdge(DL(), a, b, pr, (int)(T.specularAlpha * pa));
    }
    for (size_t i = 0; i < items.size(); ++i) {
        ImVec2 a = p + ImVec2(iw * i, 0);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID((int)i);
        bool pressed = ImGui::InvisibleButton("##seg", ImVec2(iw, h));
        bool hov = ImGui::IsItemHovered();
        float hv = tw(ImGui::GetID("##hv"), hov && *sel != (int)i ? 1.f : 0.f, fd(motion::kFast));
        ImGui::PopID();
        if (pressed && *sel != (int)i) {
            *sel = (int)i;
            changed = true;
        }
        float on = std::clamp(1.f - fabsf(px - (float)i), 0.f, 1.f) * pa;  // how much of the tile sits under this label
        ImGui::PushFont(*sel == (int)i ? fSemi : fBody);
        const char* label = items[i].c_str();
        ImVec2 ts = ImGui::CalcTextSize(label);
        uint32_t idle = lerpCol(MUTED, TEXT_SOFT, hv);
        // labels wider than their slot are clipped instead of spilling into the next one
        ImVec2 ta = a + ImVec2(std::max(6 * s, (iw - ts.x) / 2), (h - ts.y) / 2);
        DL()->PushClipRect(a + ImVec2(4 * s, 0), a + ImVec2(iw - 4 * s, h), true);
        textCentred(DL(), ImVec2(std::floor(ta.x), a.y + h * 0.5f), C(lerpCol(idle, TEXT, on)), label, true);  // level with the pill's middle
        DL()->PopClipRect();
        ImGui::PopFont();
        if (hov && ts.x > iw - 12 * s) ImGui::SetTooltip("%s", label);
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h));
    ImGui::PopID();
    return changed;
}

// A plain status dot (real status only: green connected, amber asleep / needs attention, red error, dim off).
static void statusDot(ImVec2 c, uint32_t col, float r) { DL()->AddCircleFilled(c, r, C(col), 12); }

// Status label: a small dot and the word in secondary text. No tinted pill, no border: the dot carries the colour.
static void chip(const char* text, uint32_t col) {
    ImGui::PushFont(fSmall);
    ImVec2 ts = ImGui::CalcTextSize(text);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 sz(ts.x + 12 * s, ts.y);
    statusDot(p + ImVec2(3 * s, ts.y * 0.5f + 0.5f * s), col, 3.f * s);
    DL()->AddText(p + ImVec2(12 * s, 0), C(TEXT_SOFT), text);
    ImGui::Dummy(sz);
    ImGui::PopFont();
}

// Choice chip (narrow Settings navigation): a quiet glass button; the chosen one is raised and in full text.
static bool choiceChip(const char* label, bool on) {
    ImGui::PushID(label);
    ImGui::PushFont(fSemi);  // sized for the semibold label, so choosing a chip never shifts the row
    float wMax = ImGui::CalcTextSize(label, nullptr, true).x;
    ImGui::PopFont();
    ImGui::PushFont(on ? fSemi : fBody);
    ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
    ImVec2 sz(std::round(wMax + 24 * s), ImGui::GetFrameHeight());
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton("##chip", sz);
    bool hov = ImGui::IsItemHovered();
    float hv = tw(ImGui::GetID("##hv"), hov ? 1.f : 0.f, fd(motion::kFast));
    float t = tw(ImGui::GetID("##on"), on ? 1.f : 0.f, fd(motion::kFast));
    float r = g_setUi ? sz.y * 0.5f : 8 * s;  // Settings: pills
    int fill = (int)(T.ctlAlpha + (T.ctlHoverAlpha - T.ctlAlpha) * hv + (T.ctlActiveAlpha * 1.4f - T.ctlAlpha) * t);
    if (liquid()) {  // the chosen chip is a clear glass pill; every chip catches the pointer
        lg::Shape sh = lgShape(LG::Pill, r);
        sh.tintA += fill / 255.f;
        sh.specTop *= 0.5f + 0.5f * t, sh.rim *= 0.5f + 0.5f * t;
        lgPointer(sh, hv);
        liquidAt(DL(), p, p + sz, sh);
    } else {
        DL()->AddRectFilled(p, p + sz, C(T.tint, fill), r);
    }
    DL()->AddRect(p, p + sz, C(T.hairline, (int)(T.hairlineAlpha + (T.popupHairlineAlpha - T.hairlineAlpha) * t)), r, 0, std::max(1.f, s));
    if (t > 0.f && !liquid()) specularEdge(DL(), p, p + sz, r, (int)(T.specularAlpha * t));
    DL()->AddText(ImVec2(std::round(p.x + (sz.x - ts.x) / 2), std::round(p.y + (sz.y - ts.y) / 2)), C(lerpCol(lerpCol(MUTED, TEXT_SOFT, hv), TEXT, t)),
                  label, ImGui::FindRenderedTextEnd(label));
    ImGui::PopFont();
    ImGui::PopID();
    return pressed;
}

// settings-style rows and button widths (defined with the Settings page)
static void rowBegin(const char* label, const char* help, float controlW, uint32_t helpCol = 0);
static void rowEnd();
static float buttonW(const char* label, bool filled = false);

// A 1px accent focus ring on the text field just drawn, while it is being typed in.
static void fieldFocus() {
    if (!ImGui::IsItemActive()) return;
    DL()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), C(T.focus), ImGui::GetStyle().FrameRounding, 0, std::max(1.f, s));
}
static bool inputText(const char* label, std::string* str, ImGuiInputTextFlags flags = 0) {
    bool r = ImGui::InputText(label, str, flags);
    fieldFocus();
    return r;
}
static bool inputTextHint(const char* label, const char* hint, std::string* str, ImGuiInputTextFlags flags = 0) {
    bool r = ImGui::InputTextWithHint(label, hint, str, flags);
    fieldFocus();
    return r;
}
static bool inputInt(const char* label, int* v, int step = 1, int stepFast = 100, ImGuiInputTextFlags flags = 0) {
    bool r = ImGui::InputInt(label, v, step, stepFast, flags);
    fieldFocus();
    return r;
}

static const std::vector<int>& specialKeys() {
    static std::vector<int> v = {VK_MEDIA_PLAY_PAUSE, VK_MEDIA_NEXT_TRACK, VK_MEDIA_PREV_TRACK, VK_MEDIA_STOP,
                                 VK_VOLUME_UP, VK_VOLUME_DOWN, VK_VOLUME_MUTE, VK_BROWSER_BACK, VK_BROWSER_FORWARD,
                                 VK_SNAPSHOT, VK_ESCAPE, VK_LWIN, VK_APPS, VK_PAUSE, VK_SCROLL, VK_F13, VK_F14, VK_F15,
                                 VK_F16, VK_F17, VK_F18, VK_F19, VK_F20, VK_F21, VK_F22, VK_F23, VK_F24};
    return v;
}

// Button that captures the next key press. Returns true when the value changed.
static bool keyField(const char* id, uint8_t* vk, CaptureTarget me, float width) {
    bool changed = false;
    ImGui::PushID(id);
    bool capturing = g_capture == me;
    if (capturing && g_capturedVk >= 0) {
        *vk = (uint8_t)g_capturedVk;
        g_capturedVk = -1;
        g_capture = {};
        capturing = false;
        changed = true;
    }
    std::string label = capturing ? "Press a key…" : vkName(*vk);
    if (capturing) {
        coloredButton((label + "##kf").c_str(), ACCENT, ACCENT, ImVec2(width, 0), ON_ACCENT);
        if (ImGui::IsItemClicked()) g_capture = {};
    } else {
        ImGui::PushFont(fSemi);
        if (button((label + "##kf").c_str(), ImVec2(width, 0))) {
            g_capture = me;
            g_capturedVk = -1;
        }
        ImGui::PopFont();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click, then press the key you want");
    }
    ImGui::SameLine(0, 6 * s);
    ImGui::SetNextItemWidth(34 * s);
    if (beginCombo("##more", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_HeightLarge)) {
        ImGui::TextDisabled("Media & special keys");
        for (int k : specialKeys())
            if (ImGui::Selectable(vkName(k).c_str(), *vk == k)) {
                *vk = (uint8_t)k;
                changed = true;
                g_capture = {};
            }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Media and special keys");
    ImGui::PopID();
    return changed;
}

static bool mouseCombo(const char* id, int* b, float width) {
    bool ch = false;
    ImGui::SetNextItemWidth(width);
    if (beginCombo(id, mouseBtnName(*b))) {
        for (int i = 0; i < MBT_COUNT; ++i)
            if (ImGui::Selectable(mouseBtnName(i), *b == i)) {
                *b = i;
                ch = true;
            }
        ImGui::EndCombo();
    }
    return ch;
}

static int newId() { return app::cfg.nextId++; }

static Macro* macroById(int id) {
    for (auto& m : app::cfg.macros)
        if (m.id == id) return &m;
    return nullptr;
}

static Macro& createMacro() {
    Macro m = makeTemplate(MacroKind::Combo, newId());
    app::cfg.macros.push_back(m);
    g_selMacro = m.id;
    g_dirty = true;
    return app::cfg.macros.back();
}

// ---------------------------------------------------------------- sidebar
// Navigation lists (the sidebar, the Settings categories) share one selection pill per list, which slides to
// the selected item. It is drawn under the first item of the list each frame, at the place the selected item had
// on the previous frame (a list's layout doesn't move between two frames), so it never sits on top of text.
struct NavPill {
    uint64_t frame = 0;
    float y = 0, h = 0;  // selected item last frame, relative to the list's scrolled content
    bool sel = false;
    float ny = 0, nh = 0;  // this frame
    bool nsel = false;
};
static std::unordered_map<ImGuiID, NavPill> g_navPill;
static void navPill(ImGuiWindow* win, ImVec2 p, float w) {
    NavPill& np = g_navPill[win->ID];
    if (np.frame == g_frameNo) return;
    bool wasSel = np.sel;
    if (np.frame + 1 == g_frameNo) np.y = np.ny, np.h = np.nh, np.sel = np.nsel;
    else np.sel = false;
    np.frame = g_frameNo;
    np.nsel = false;
    ImGuiID k = subId(win->ID, "navpill");
    ImGuiID ka = subId(k, "a"), ky = subId(k, "y");
    if (np.sel && !wasSel) g_tw.start(ky, np.y, np.y, 0, Ease::Weighted, ImGui::GetTime(), g_frameNo);  // appears in place
    float a = tw(ka, np.sel ? 1.f : 0.f, fd(motion::kFast), Ease::Out);
    float y = tw(ky, np.y, g_layoutSnap ? 0.f : mv(motion::kStandard), Ease::Weighted, &np.y);
    if (a <= 0.f) return;
    // its own alpha only: a disabled first item must not dim the pill
    float keep = ImGui::GetStyle().Alpha;
    ImGui::GetStyle().Alpha = 1.f;
    // a quiet raised row (8px radius) with a short accent bar on its left edge; both slide to the new page together
    ImVec2 a0(p.x, win->Pos.y - win->Scroll.y + y), a1(p.x + w, a0.y + np.h);
    float pr = g_navFilled ? (a1.y - a0.y) * 0.5f : 8 * s;  // Settings: a filled capsule
    if (g_navFilled) {  // Settings' side list (LiteDock): a white 8% pill that slides between pages
        DL()->AddRectFilled(a0, a1, C(0xFFFFFF, (int)((T.mode == theme::Oled ? 24 : 20) * a)), pr);
        if (T.glass == theme::Liquid) specularEdge(DL(), a0, a1, pr, (int)(T.lgSpecTop * 255 * 0.5f * a));
        ImGui::GetStyle().Alpha = keep;
        return;
    }
    if (liquid()) {  // a clear Liquid Glass capsule gliding over the glass navigation
        lg::Shape sh = lgShape(LG::Pill, pr);
        sh.tintA += T.navAlpha / 255.f;
        liquidAt(DL(), a0, a1, sh, a);
    } else {
        DL()->AddRectFilled(a0, a1, C(T.tint, (int)(T.navAlpha * a)), pr);
    }
    float bh = 16 * s, by = std::round(a0.y + (np.h - bh) * 0.5f);
    DL()->AddRectFilled(ImVec2(a0.x, by), ImVec2(a0.x + 3 * s, by + bh), C(ACCENT_TEXT, (int)(255 * a)), 1.5f * s);
    ImGui::GetStyle().Alpha = keep;
}
// `count` >= 0 adds a muted count on the right (tabular figures, no badge)
static bool navItem(const char* icon, const char* label, bool selected, int count = -1) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x, h = 36 * s;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    navPill(win, p, w);
    if (selected) {
        NavPill& np = g_navPill[win->ID];
        np.nsel = true, np.ny = p.y - win->Pos.y + win->Scroll.y, np.nh = h;
    }
    ImGui::PushID(label);
    bool clicked = ImGui::InvisibleButton("##nav", ImVec2(w, h));  // click, or Enter/Space with keyboard focus
    bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    float hv = tw(ImGui::GetID("##hv"), hov && !selected ? 1.f : 0.f, fd(motion::kFast));
    float sv = tw(ImGui::GetID("##sv"), selected ? 1.f : 0.f, fd(motion::kStandard));
    float pv = tw(ImGui::GetID("##pv"), held ? 1.f : 0.f, fd(motion::kFast));
    ImGui::PopID();
    if (hv > 0.f) DL()->AddRectFilled(p, p + ImVec2(w, h), C(T.tint, (int)(T.navAlpha * 0.6f * hv + 6 * pv)), 8 * s);
    int vtx = DL()->VtxBuffer.Size;
    ImGui::PushFont(g_navFilled ? (selected ? fBold : fSemi) : selected ? fSemi : fBody);  // Settings: weight 600, bold when chosen
    float ty = std::round(p.y + (h - ImGui::GetFontSize()) / 2);
    uint32_t iconCol = lerpCol(lerpCol(MUTED, TEXT_SOFT, hv), TEXT, sv);
    uint32_t textCol = lerpCol(lerpCol(TEXT_NAV, TEXT, hv), TEXT, sv);
    DL()->AddText(ImVec2(std::round(p.x + 14 * s), ty), C(iconCol), icon);
    float right = p.x + w - 12 * s;
    if (count >= 0) {
        char n[12];
        snprintf(n, sizeof n, "%d", count);
        ImGui::PushFont(fSmall);
        ImVec4 ib = inkBounds(n);  // right-aligned by its ink, figures centred on the row
        textCentred(DL(), ImVec2(right - ib.z, p.y + h / 2), C(lerpCol(DIM, MUTED, sv)), n, true);
        ImGui::PopFont();
        right -= ib.z + 8 * s;
    }
    DL()->PushClipRect(ImVec2(p.x, p.y), ImVec2(right, p.y + h), true);
    DL()->AddText(ImVec2(std::round(p.x + 42 * s), ty), C(textCol), label);
    DL()->PopClipRect();
    ImGui::PopFont();
    if (pv > 0.f && g_motion) xformVerts(DL(), vtx, 1.f, ImVec2(0, 0), p + ImVec2(w, h) * 0.5f, 1.f - (1.f - motion::kPressScale) * pv);
    return clicked;
}

static void batteryIcon(ImVec2 p, float w, float h, int pct, bool charging) {
    // the fill is the only colour: green when charging or healthy, amber when low, red when nearly empty
    uint32_t col = charging ? GREEN : (pct < 0 ? DIM : (pct <= 15 ? RED : (pct <= 35 ? AMBER : TEXT_SOFT)));
    float lw = std::max(1.f, s);
    DL()->AddRect(p, p + ImVec2(w, h), C(ICON_LINE, 200), 3 * s, 0, lw);
    DL()->AddRectFilled(p + ImVec2(w + 1 * s, h * 0.32f), p + ImVec2(w + 2.5f * s, h * 0.68f), C(ICON_LINE, 200), 1 * s);
    if (pct > 0) {
        float fw = (w - 4 * s) * std::min(100, pct) / 100.f;
        DL()->AddRectFilled(p + ImVec2(2, 2) * s, p + ImVec2(2 * s + fw, h - 2 * s), C(col), 1.5f * s);
    }
}

static void setTheme(int mode, uint32_t accent);  // with the appearance settings, below
// Bottom of the sidebar: a muted "Theme" caption over a Dark | OLED switch.
static constexpr float kThemeSwH = 32, kThemeSwBlock = 12 + 32 + 24;  // switch height; whole block incl. caption and margin
static void themeSwitch(float sbW, float height) {
    float x = 12 * s, w = sbW - 24 * s;
    ImGui::SetCursorPos(ImVec2(x + 4 * s, height - 12 * s - kThemeSwH * s - 22 * s));
    textColored(fSmall, DIM, "Theme");
    ImGui::SetCursorPos(ImVec2(x, height - 12 * s - kThemeSwH * s));
    int sel = T.mode == theme::Oled ? 1 : 0;
    if (segmented("##sbtheme", {"Dark", "OLED"}, &sel, w, kThemeSwH * s)) setTheme(sel == 1 ? theme::Oled : theme::Dark, app::cfg.s.accent);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("OLED keeps the background pure black");
}

static void sidebar(const DeviceStatus& d, float sbW, float height) {
    // the wordmark: Plume's feather (the app icon's art), then the name
    ImGui::SetCursorPos(ImVec2(22 * s, 22 * s));
    ImGui::PushFont(fTitle);
    float lh = ImGui::GetTextLineHeight();
    int mpx = (int)std::lround(40 * s);
    ImVec2 mp = ImGui::GetCursorScreenPos() + ImVec2(0, std::round((lh - mpx) * 0.5f));
    if (ID3D11ShaderResourceView* mark = markTexture(mpx)) {
        ImGui::Dummy(ImVec2((float)mpx, lh));
        DL()->AddImage((ImTextureID)mark, ImFloor(mp), ImFloor(mp) + ImVec2((float)mpx, (float)mpx));
    } else {
        textColored(fTitle, TEXT, I_MARK);  // (WIC unavailable: the stroke feather)
    }
    ImGui::SameLine(0, 8 * s);
    ImGui::TextUnformatted("Plume");
    ImGui::PopFont();

    ImGui::SetCursorPos(ImVec2(12 * s, 72 * s));
    updater::Status us = updater::status();  // read once per frame (it copies strings under a lock)
    bool badge = us.state == updater::State::Available || us.state == updater::State::Downloading || us.state == updater::State::Installing;
    // device card (as tall as what it shows), then the theme switch below it
    bool kbPage = g_devPicked && g_devKind == DevKind::Keyboard && g_page >= P_KKEYS && g_page <= P_KSET;
    bool whPage = g_devPicked && g_devKind == DevKind::Wheel && g_page >= P_WHEEL && g_page <= P_WTEST;
    const float cardH = (kbPage || whPage || d.state == DeviceStatus::Connected ? 150 : 120) * s, bottom = kThemeSwBlock * s;
    // the menu scrolls (slim pill scrollbar, only when needed) when a short window can't fit every item
    ImGui::BeginChild("##nav", ImVec2(sbW - 24 * s, std::max(60 * s, height - 72 * s - cardH - bottom - 20 * s - (badge ? 46 * s : 0))), 0,
                      ImGuiWindowFlags_NoBackground);
    auto go = [&](int page) {
        g_page = page;
        g_capture = {};
    };
    if (navItem(I_HOME, "Devices", g_page == P_HOME)) go(P_HOME);
    if (g_devPicked) {
        // the device opened from the home screen
        std::string name = g_devKind == DevKind::Mouse ? (g_editMouse.empty() ? "Mouse" : g_editMouse)
                         : g_devKind == DevKind::Keyboard ? g_editKbd : g_editWheel;
        ImGui::Dummy(ImVec2(0, 4 * s));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 14 * s);
        ImGui::PushFont(fSmall);
        ImGui::PushStyleColor(ImGuiCol_Text, V(DIM));
        ImGui::PushClipRect(ImGui::GetCursorScreenPos(), ImGui::GetCursorScreenPos() + ImVec2(sbW - 60 * s, 40 * s), true);
        ImGui::TextUnformatted(name.c_str());
        ImGui::PopClipRect();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        if (g_devKind == DevKind::Mouse) {
            if (navItem(I_BOLT, "DPI & Speed", g_page == P_DPI)) go(P_DPI);
            if (navItem(I_MOUSE, "Buttons", g_page == P_BUTTONS)) go(P_BUTTONS);
            const MouseModel* mm = app::cfg.model(g_editMouse);
            if (mm && mm->light.any() && navItem(I_COLOR, "Lighting", g_page == P_MLIGHT)) go(P_MLIGHT);
        } else if (g_devKind == DevKind::Keyboard) {
            const KeyboardModel* km = app::cfg.keyboard(g_editKbd);
            if (km && km->lightOnly()) {  // headset, speakers, POWERPLAY ...: lighting only
                if (navItem(I_COLOR, "Lighting", g_page == P_KLIGHT)) go(P_KLIGHT);
            } else {
                if (navItem(I_KEYBOARD, "Keys", g_page == P_KKEYS)) go(P_KKEYS);
                if ((!km || km->light.any()) && navItem(I_COLOR, "Lighting", g_page == P_KLIGHT)) go(P_KLIGHT);
                if (navItem(I_GEAR, "Keyboard settings", g_page == P_KSET)) go(P_KSET);
            }
        } else {
            if (navItem(I_CAR, "Wheel", g_page == P_WHEEL)) go(P_WHEEL);
            if (navItem(I_GAME, "Buttons", g_page == P_WBUTTONS)) go(P_WBUTTONS);
            if (navItem(I_TEST, "Test", g_page == P_WTEST)) go(P_WTEST);
        }
    }
    ImGui::Dummy(ImVec2(0, 6 * s));
    ImVec2 lp = ImGui::GetCursorScreenPos();
    DL()->AddLine(lp + ImVec2(14 * s, 0), lp + ImVec2(sbW - 38 * s, 0), C(T.hairline, T.hairlineAlpha), 1 * s);
    ImGui::Dummy(ImVec2(0, 6 * s));
    if (navItem(I_RECORD, "Macros", g_page == P_MACROS, (int)app::cfg.macros.size())) go(P_MACROS);
    if (navItem(I_GAME, "Game profiles", g_page == P_PROFILES, (int)app::cfg.profiles.size())) go(P_PROFILES);
    if (navItem(I_GEAR, "Settings", g_page == P_SETTINGS)) go(P_SETTINGS);
    ImGui::EndChild();

    // "update available" badge
    {
        if (badge) {
            float bh = 36 * s, bw = sbW - 24 * s;
            ImGui::SetCursorPos(ImVec2(12 * s, height - bottom - cardH - 14 * s - bh - 10 * s));
            ImVec2 bp = ImGui::GetCursorScreenPos();
            bool go = ImGui::InvisibleButton("##updbadge", ImVec2(bw, bh));
            bool hov = ImGui::IsItemHovered();
            if (go) g_setSub = 0, g_setSearch.clear(), jumpToSetting("version");
            float hv = tw(ImGui::GetID("##updhv"), hov ? 1.f : 0.f, fd(motion::kFast));
            // a glass row like the device card; the accent dot is the only colour
            if (liquid()) {
                lg::Shape sh = lgShape(LG::Pill, 8 * s);
                sh.tintA += (T.ctlAlpha + (T.ctlHoverAlpha - T.ctlAlpha) * hv) / 255.f;
                lgPointer(sh, hv);
                liquidAt(DL(), bp, bp + ImVec2(bw, bh), sh);
            } else {
                DL()->AddRectFilled(bp, bp + ImVec2(bw, bh), C(T.tint, (int)(T.ctlAlpha + (T.ctlHoverAlpha - T.ctlAlpha) * hv)), 8 * s);
            }
            DL()->AddRect(bp, bp + ImVec2(bw, bh), C(T.hairline, T.hairlineAlpha), 8 * s, 0, std::max(1.f, s));
            std::string t = us.state == updater::State::Available ? ("Update to " + us.latest)
                          : us.state == updater::State::Downloading ? ("Downloading " + std::to_string(us.progress) + "%")
                                                                     : std::string("Installing\u2026");
            statusDot(bp + ImVec2(16 * s, bh / 2), ACCENT_TEXT, 3.5f * s);
            ImGui::PushFont(fSemi);
            DL()->AddText(ImFloor(bp + ImVec2(28 * s, (bh - ImGui::GetFontSize()) / 2)), C(TEXT), t.c_str());
            ImGui::PopFont();
        }
    }

    themeSwitch(sbW, height);

    // device card
    float ch = cardH;
    ImGui::SetCursorPos(ImVec2(12 * s, height - bottom - ch - 10 * s));
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = sbW - 24 * s;
    glassPanel(DL(), p, p + ImVec2(w, ch), kCardR * s, CARD, T.glassAlpha, false, 0, 0, 0.6f);  // glass on glass: clearer
    ImVec2 q = p + ImVec2(16 * s, 16 * s);
    if (kbPage || whPage) {
        bool con = false;
        std::string via, name = kbPage ? g_editKbd : g_editWheel;
        int batt = -1;
        bool chg = false, hasB = false;
        if (kbPage) {
            for (auto& k : g_kbStatus)
                if (k.key == g_editKbd) con = k.connected, via = k.via, batt = k.battery, chg = k.charging, hasB = k.hasBattery;
        } else {
            for (auto& x : g_wheelStatus)
                if (x.key == g_editWheel) con = x.connected, via = x.compat ? "compatibility mode" : "USB";
        }
        statusDot(q + ImVec2(3 * s, 10 * s), con ? GREEN : DIM, 3 * s);
        ImGui::PushFont(fSmall);
        DL()->AddText(q + ImVec2(16 * s, 1 * s), C(MUTED), con ? "Connected" : "Not connected");
        ImGui::PopFont();
        ImGui::PushFont(fSemi);
        DL()->PushClipRect(q, q + ImVec2(w - 32 * s, 200 * s), true);
        DL()->AddText(q + ImVec2(0, 25 * s), C(con ? TEXT : MUTED), name.c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        ImGui::PushFont(fSmall);
        if (con) {
            DL()->AddText(q + ImVec2(0, 49 * s), C(DIM), via.c_str());
            if (hasB && batt >= 0) {
                batteryIcon(q + ImVec2(0, 80 * s), 26 * s, 13 * s, batt, chg);
                char b[64];
                snprintf(b, sizeof b, "%d%%%s", batt, chg ? "  charging" : "");
                textCentred(DL(), q + ImVec2(36 * s, 86.5f * s), C(TEXT), b, true);  // level with the battery's middle
            }
        } else {
            DL()->AddText(q + ImVec2(0, 49 * s), C(DIM), kbPage ? "Switch it on or plug it in." : "Plug it in.");
        }
        ImGui::PopFont();
        return;
    }
    uint32_t dot = d.state == DeviceStatus::Connected ? GREEN : (d.state == DeviceStatus::Waiting ? AMBER : DIM);
    statusDot(q + ImVec2(3 * s, 10 * s), dot, 3 * s);
    const char* status = d.state == DeviceStatus::Connected ? "Connected" : (d.state == DeviceStatus::Waiting ? "Asleep" : "Not found");
    ImGui::PushFont(fSmall);
    DL()->AddText(q + ImVec2(16 * s, 1 * s), C(MUTED), status);
    ImGui::PopFont();
    ImGui::PushFont(fSemi);
    std::string nm = d.state == DeviceStatus::Connected ? d.name : (app::mouseKey.empty() ? "Logitech mouse" : app::mouseKey);
    DL()->PushClipRect(q, q + ImVec2(w - 32 * s, 200 * s), true);
    DL()->AddText(q + ImVec2(0, 25 * s), C(d.state == DeviceStatus::Connected ? TEXT : MUTED), nm.c_str());
    DL()->PopClipRect();
    ImGui::PopFont();
    ImGui::PushFont(fSmall);
    if (d.state == DeviceStatus::Connected) {
        DL()->AddText(q + ImVec2(0, 49 * s), C(DIM), d.via.c_str());
        if (d.hasBattery) {
            batteryIcon(q + ImVec2(0, 80 * s), 26 * s, 13 * s, d.battery, d.charging);
            char b[64];
            if (d.battery >= 0) snprintf(b, sizeof b, "%d%%%s", d.battery, d.charging ? "  charging" : "");
            else snprintf(b, sizeof b, "Battery \xE2\x80\x94");
            textCentred(DL(), q + ImVec2(36 * s, 86.5f * s), C(TEXT), b, true);  // level with the battery's middle
        } else {
            DL()->AddText(q + ImVec2(0, 77 * s), C(MUTED), "Wired");
        }
        char l[64];
        snprintf(l, sizeof l, "%d DPI  \xC2\xB7  %d Hz", d.currentDpi, d.currentHz ? d.currentHz : 1000);
        DL()->AddText(q + ImVec2(0, 106 * s), C(MUTED), l);
    } else if (d.state == DeviceStatus::Waiting) {
        DL()->AddText(q + ImVec2(0, 49 * s), C(DIM), "Receiver found");
        DL()->AddText(q + ImVec2(0, 68 * s), C(MUTED), "Move it to wake it.");
    } else {
        DL()->AddText(q + ImVec2(0, 49 * s), C(DIM), "Plug in its receiver");
        DL()->AddText(q + ImVec2(0, 68 * s), C(DIM), "or cable.");
    }
    ImGui::PopFont();
}

// ---------------------------------------------------------------- header with profile picker
static void profileHeader(const char* title, const char* sub, bool showMouse = true) {
    float avail = ImGui::GetContentRegionAvail().x;
    ImVec2 start = ImGui::GetCursorPos();
    ImGui::PushFont(fTitle);
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    if (sub) muted("%s", sub);

    Profile* ep = app::profileById(g_editId);
    if (!ep) {
        g_editId = app::cfg.profiles[0].id;
        ep = &app::cfg.profiles[0];
    }
    bool isActive = ep->id == app::activeProfileId;
    float comboW = 200 * s, mouseW = showMouse ? 230 * s : 0, btnW = isActive ? 0 : 110 * s;
    float right = start.x + avail;
    float x = right - comboW - (isActive ? 116 * s : btnW + 10 * s) - mouseW - 10 * s;
    // in a narrow window the pickers give up width before they ever run into the title (their text ends in "…")
    ImGui::PushFont(fTitle);
    float minX = start.x + ImGui::CalcTextSize(title).x + 24 * s;
    ImGui::PopFont();
    if (x < minX) {
        float need = minX - x, give = (comboW - 140 * s) + (showMouse ? mouseW - 150 * s : 0.f);
        float k = give > 0 ? std::min(1.f, need / give) : 0.f;
        comboW -= (comboW - 140 * s) * k;
        if (showMouse) mouseW -= (mouseW - 150 * s) * k;
        x += give * k;
    }
    ImGui::SetCursorPos(ImVec2(x, start.y + 4 * s));

    // which mouse these settings are for
    if (showMouse) {
    ImGui::SetNextItemWidth(mouseW);
    ImGui::PushFont(fSemi);
    std::string mlabel = std::string(I_MOUSE "  ") + (g_editMouse.empty() ? "Any mouse" : g_editMouse);
    if (beginCombo("##editmouse", mlabel.c_str())) {
        bool mouseOn;
        {
            std::lock_guard<std::mutex> lk(app::devMx);  // the device thread writes it
            mouseOn = app::dev.state == DeviceStatus::Connected;
        }
        ImGui::PushFont(fBody);
        ImGui::TextDisabled("Each mouse keeps its own settings");
        for (auto& m : app::cfg.models) {
            bool connected = mouseOn && m.key == app::mouseKey;
            std::string l = m.key + (connected ? "  \xC2\xB7  connected" : "") + "##" + m.key;
            if (ImGui::Selectable(l.c_str(), m.key == g_editMouse)) {
                g_editMouse = m.key;
                g_selStage = std::clamp(editSettings(*ep).defaultStage, 0, (int)editSettings(*ep).stages.size() - 1);
            }
        }
        if (app::cfg.models.empty()) ImGui::TextDisabled("Connect your mouse once and it shows up here.");
        ImGui::PopFont();
        ImGui::EndCombo();
    }
    ImGui::PopFont();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Mouse whose settings you are editing");
    ImGui::SameLine(0, 10 * s);
    }

    ImGui::SetNextItemWidth(comboW);
    ImGui::PushFont(fSemi);
    if (beginCombo("##editprofile", (std::string(I_GAME "  ") + ep->name).c_str())) {
        ImGui::PushFont(fBody);
        for (auto& p : app::cfg.profiles) {
            std::string l = p.name + (p.id == app::activeProfileId ? "  \xC2\xB7  active" : "") + "##" + std::to_string(p.id);
            if (ImGui::Selectable(l.c_str(), p.id == g_editId)) {
                g_editId = p.id;
                auto& ms = editSettings(p);
                g_selStage = std::clamp(ms.defaultStage, 0, (int)ms.stages.size() - 1);
            }
        }
        ImGui::Separator();
        if (ImGui::Selectable(I_ADD "  New game profile…")) g_page = P_PROFILES;
        ImGui::PopFont();
        ImGui::EndCombo();
    }
    ImGui::PopFont();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Profile you are editing (follows the game you're playing)");
    ImGui::SameLine(0, 10 * s);
    if (isActive) {
        ImGui::SetCursorPosY(start.y + 10 * s);
        chip("Active now", GREEN);
    } else {
        if (button(I_PLAY "  Use now", ImVec2(btnW, 0))) {
            app::manualOverride = true;
            app::setActiveProfile(ep->id, true);
        }
    }
    ImGui::SetCursorPos(ImVec2(start.x, std::max(ImGui::GetCursorPosY(), start.y + 64 * s)));
}

// A quiet glass strip for device state: the dot carries the colour, the text stays neutral and wraps.
// Returns true when its optional button was pressed.
static bool noticeStrip(const char* msg, uint32_t dot, const char* btn = nullptr) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    float bw = btn ? buttonW(btn) : 0.f;
    float textW = std::max(80 * s, w - 30 * s - (btn ? bw + 24 * s : 14 * s));
    ImGui::PushFont(fBody);
    ImVec2 ts = ImGui::CalcTextSize(msg, nullptr, false, textW);
    float h = std::max(40 * s, ts.y + 20 * s);
    if (btn) h = std::max(h, ImGui::GetFrameHeight() + 12 * s);
    DL()->AddRectFilled(p, p + ImVec2(w, h), C(T.tint, T.fieldAlpha), 8 * s);
    DL()->AddRect(p + ImVec2(0.5f, 0.5f), p + ImVec2(w - 0.5f, h - 0.5f), C(T.hairline, T.hairlineAlpha), 8 * s, 0, 1.f);
    float lineH = ImGui::GetFontSize();
    statusDot(p + ImVec2(17 * s, std::round((h - ts.y) / 2 + lineH / 2)), dot, 3.f * s);
    DL()->AddText(nullptr, 0.f, ImVec2(std::round(p.x + 30 * s), std::round(p.y + (h - ts.y) / 2)), C(TEXT_SOFT), msg, nullptr, textW);
    ImGui::PopFont();
    bool hit = false;
    if (btn) {
        ImGui::SetCursorScreenPos(ImVec2(p.x + w - bw - 8 * s, p.y + (h - ImGui::GetFrameHeight()) / 2));
        hit = button(btn, ImVec2(bw, 0));
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h + 8 * s));
    return hit;
}

static void deviceBanner(const DeviceStatus& d) {
    if (d.state == DeviceStatus::Connected) return;
    bool asleep = d.state == DeviceStatus::Waiting;
    noticeStrip(asleep ? "Your mouse is asleep. Move it to wake it, and your settings apply."
                       : "Mouse not found. Changes are saved and apply when it connects.",
                asleep ? AMBER : DIM);
}

// ---------------------------------------------------------------- page: DPI
static void pageDpi(const DeviceStatus& d) {
    profileHeader("DPI & Speed", "Cursor speed. Changes apply instantly.");
    deviceBanner(d);
    Profile& p = *app::profileById(g_editId);
    MouseSettings& ms = editSettings(p);
    MouseModel mm = editModel();
    bool live = editingLive(p);
    int n = (int)ms.stages.size();
    g_selStage = std::clamp(g_selStage, 0, n - 1);
    int lo = mm.dpiMin(), hi = mm.dpiMax();
    bool stageChanged = false;

    float avail = ImGui::GetContentRegionAvail().x;
    beginCard("##stages", ImVec2(avail, 0));
    cardTitle("DPI stages", mm.button(BTN_DPI)
                                        ? "The DPI button on your mouse cycles through these. The profile starts on the one marked Start."
                                        : "Set a button to \"DPI cycle\" to switch between these. The profile starts on the one marked Start.");

    float chipW = 118 * s, chipH = 76 * s, gap = 10 * s;
    for (int i = 0; i < n; ++i) {
        ImGui::PushID(i);
        ImVec2 cp = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##stage", ImVec2(chipW, chipH));
        bool hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) {
            g_selStage = i;
            if (live) devmgr::post(devmgr::Cmd::StageSet, i);
        }
        bool sel = g_selStage == i;
        bool isLive = live && app::currentStage == i && !app::shiftHeld;
        // neutral glass tiles; the chosen one is raised and edged in the accent
        float hv = tw(ImGui::GetID("##hv"), hov && !sel ? 1.f : 0.f, fd(motion::kFast));
        float sv = tw(ImGui::GetID("##sv"), sel ? 1.f : 0.f, fd(motion::kStandard), Ease::Weighted);
        int fa = (int)(T.fieldAlpha + (T.fieldHoverAlpha - T.fieldAlpha) * hv + (T.ctlActiveAlpha - T.fieldAlpha) * sv);
        if (liquid()) {  // stage tiles are clear glass; the chosen one gets the full bevel
            lg::Shape sh = lgShape(LG::Pill, 8 * s);
            sh.tintA += fa / 255.f;
            sh.specTop *= 0.4f + 0.6f * sv, sh.rim *= 0.4f + 0.6f * sv, sh.accentRim *= sv * 2.f;
            lgPointer(sh, std::max(hv, hov ? 1.f : 0.f));
            liquidAt(DL(), cp, cp + ImVec2(chipW, chipH), sh);
        } else {
            DL()->AddRectFilled(cp, cp + ImVec2(chipW, chipH), C(T.tint, fa), 8 * s);
        }
        DL()->AddRect(cp + ImVec2(0.5f, 0.5f), cp + ImVec2(chipW - 0.5f, chipH - 0.5f),
                      sv > 0.5f ? C(ACCENT_TEXT, (int)(220 * sv)) : C(T.hairline, T.hairlineAlpha), 8 * s, 0, 1.f * s);
        if (sv > 0.f && !liquid()) specularEdge(DL(), cp, cp + ImVec2(chipW, chipH), 8 * s, (int)(T.specularAlpha * sv));
        char lbl[32];
        snprintf(lbl, sizeof lbl, "Stage %d", i + 1);
        ImGui::PushFont(fSmall);
        DL()->AddText(cp + ImVec2(14 * s, 12 * s), C(sel ? TEXT_SOFT : MUTED), lbl);
        if (i == ms.defaultStage) {
            ImVec2 ts = ImGui::CalcTextSize("Start");
            DL()->AddText(cp + ImVec2(chipW - 14 * s - ts.x, 12 * s), C(DIM), "Start");
        }
        ImGui::PopFont();
        ImGui::PushFont(fTitle);
        char v[16];
        snprintf(v, sizeof v, "%d", ms.stages[i]);
        DL()->AddText(cp + ImVec2(14 * s, 34 * s), C(sel ? TEXT : TEXT_SOFT), v);
        ImGui::PopFont();
        if (isLive) statusDot(cp + ImVec2(chipW - 16 * s, chipH - 16 * s), GREEN, 3.5f * s);
        ImGui::PopID();
        ImGui::SameLine(0, gap);
    }
    if (n < 5) {
        ImVec2 cp = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##addstage", ImVec2(chipH, chipH));
        bool hov = ImGui::IsItemHovered();
        float hv = tw(ImGui::GetID("##addhv"), hov ? 1.f : 0.f, fd(motion::kFast));
        if (hv > 0.f) DL()->AddRectFilled(cp, cp + ImVec2(chipH, chipH), C(T.tint, (int)(T.fieldAlpha * hv)), 8 * s);
        DL()->AddRect(cp + ImVec2(0.5f, 0.5f), cp + ImVec2(chipH - 0.5f, chipH - 0.5f), C(T.hairline, (int)(T.hairlineAlpha + 16 * hv)), 8 * s, 0, 1.f * s);
        ImGui::PushFont(fHead);
        ImVec2 ts = ImGui::CalcTextSize(I_ADD);
        DL()->AddText(ImFloor(cp + (ImVec2(chipH, chipH) - ts) / 2), C(lerpCol(MUTED, TEXT, hv)), I_ADD);
        ImGui::PopFont();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add a stage");
        if (ImGui::IsItemClicked()) {
            ms.stages.push_back(mm.snapDpi(std::min(hi, std::max(lo, ms.stages.back() * 2))));
            g_selStage = n;
            g_dirty = stageChanged = true;
        }
    } else {
        ImGui::NewLine();
    }
    n = (int)ms.stages.size();
    ImGui::Dummy(ImVec2(0, 4 * s));

    int& val = ms.stages[g_selStage];
    ImGui::PushFont(fBig);
    ImGui::Text("%d", val);
    ImGui::PopFont();
    ImGui::SameLine(0, 10 * s);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 24 * s);
    textColored(fSemi, MUTED, "DPI   ·   stage %d", g_selStage + 1);

    // big slider (snaps to values this mouse supports)
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10 * s, 9 * s));
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 22 * s);
    ImGui::SetNextItemWidth(-1);
    int tmp = val;
    if (slider("##dpi", &tmp, lo, hi, "", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp)) {
        tmp = mm.snapDpi(tmp);
        if (tmp != val) {
            val = tmp;
            g_dirty = stageChanged = true;
        }
    }
    ImGui::PopStyleVar(2);
    ImGui::PushFont(fSmall);
    ImGui::TextDisabled("%d", lo);
    {
        char hs[16];
        snprintf(hs, sizeof hs, "%d", hi);
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hs).x);
        ImGui::TextDisabled("%s", hs);
    }
    ImGui::PopFont();

    // fine controls
    ImGui::Dummy(ImVec2(0, 2 * s));
    g_btnGlyph = BG_MINUS;  // drawn centred, like the zoom buttons
    bool down = button("##minus", ImVec2(36 * s, 0));
    g_btnGlyph = BG_NONE;
    if (down) {
        val = mm.stepDpi(val, -1);
        g_dirty = stageChanged = true;
    }
    ImGui::SameLine(0, 6 * s);
    ImGui::SetNextItemWidth(96 * s);
    int typed = val;
    // applied when you press Enter or click away, not on every keystroke (typing 1600 must not send 1, 16 and 160
    // to the mouse first; ImGui's number field doesn't support "Enter returns true")
    inputInt("##exact", &typed, 0, 0);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        val = mm.snapDpi(typed);
        g_dirty = stageChanged = true;
    }
    ImGui::SameLine(0, 6 * s);
    g_btnGlyph = BG_PLUS;  // drawn centred, like the zoom buttons
    bool up = button("##plus", ImVec2(36 * s, 0));
    g_btnGlyph = BG_NONE;
    if (up) {
        val = mm.stepDpi(val, +1);
        g_dirty = stageChanged = true;
    }
    ImGui::SameLine(0, 24 * s);
    for (int pv : {400, 800, 1200, 1600, 3200, 6400}) {
        if (pv < lo || pv > hi) continue;
        int sv = mm.snapDpi(pv);
        char b[16];
        snprintf(b, sizeof b, "%d", sv);
        ImGui::PushID(pv);
        if (choiceChip(b, val == sv)) {
            val = sv;
            g_dirty = stageChanged = true;
        }
        ImGui::PopID();
        ImGui::SameLine(0, 6 * s);
    }
    {
        const char* startLbl = "Make it the start";
        float rw = (g_selStage != ms.defaultStage ? buttonW(startLbl) + 6 * s : 0) + (n > 1 ? 44 * s : 0);
        float rx = ImGui::GetWindowContentRegionMax().x - rw;
        if (rw > 0 && ImGui::GetCursorPosX() < rx) {
            ImGui::SetCursorPosX(rx);
            if (g_selStage != ms.defaultStage) {
                if (button(startLbl)) {
                    ms.defaultStage = g_selStage;
                    g_dirty = true;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Use this stage when the profile turns on");
                ImGui::SameLine(0, 6 * s);
            }
            if (n > 1) {
                if (dangerButton(I_DELETE "##rm", ImVec2(38 * s, 0))) {
                    ms.stages.erase(ms.stages.begin() + g_selStage);
                    if (ms.defaultStage >= (int)ms.stages.size() || ms.defaultStage > g_selStage)
                        ms.defaultStage = std::max(0, ms.defaultStage - 1);
                    g_selStage = std::min(g_selStage, (int)ms.stages.size() - 1);
                    g_dirty = stageChanged = true;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove this stage");
            }
        } else {
            ImGui::NewLine();
        }
    }
    endCard();

    if (stageChanged && live) devmgr::post(devmgr::Cmd::StageSet, g_selStage);

    ImGui::Dummy(ImVec2(0, 6 * s));
    float half = (avail - 14 * s) / 2;
    float cardH = 188 * s;
    beginCard("##sniper", ImVec2(half, cardH));
    cardTitle("DPI shift (sniper)", "Hold a button set to \"DPI shift\" for precise aim. Set one on the Buttons page.");
    ImGui::PushFont(fTitle);
    ImGui::Text("%d", ms.shiftDpi);
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 8 * s);
    ImGui::TextDisabled("DPI");
    ImGui::SetNextItemWidth(-1);
    int sv = ms.shiftDpi;
    if (slider("##shift", &sv, lo, std::max(lo + 1, std::min(hi, 6400)), "", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp)) {
        ms.shiftDpi = mm.snapDpi(sv);
        g_dirty = true;
    }
    endCard();
    ImGui::SameLine(0, 14 * s);
    beginCard("##rate", ImVec2(half, cardH));
    char rateSub[160];
    snprintf(rateSub, sizeof rateSub, "How often the mouse reports to the PC, up to %d Hz on this one. Higher uses more battery.",
             mm.rates.empty() ? 1000 : mm.rates.back());
    cardTitle("Polling rate", rateSub);
    std::vector<int> rates = mm.rates.empty() ? std::vector<int>{125, 250, 500, 1000} : mm.rates;
    std::sort(rates.begin(), rates.end());
    std::vector<std::string> labels;
    int sel = (int)rates.size() - 1;
    for (size_t i = 0; i < rates.size(); ++i) {
        labels.push_back(rates[i] >= 1000 ? (std::to_string(rates[i] / 1000) + (rates[i] % 1000 ? "." + std::to_string(rates[i] % 1000 / 100) : "") + "K")
                                          : std::to_string(rates[i]));
        if (rates[i] == ms.pollHz) sel = (int)i;
    }
    ImGui::Dummy(ImVec2(0, 2 * s));
    if (segmented("##rates", labels, &sel)) {
        ms.pollHz = rates[sel];
        g_dirty = true;
        if (live) devmgr::post(devmgr::Cmd::SetRate, ms.pollHz);
    }
    muted("%d Hz selected", ms.pollHz);
    endCard();
}

// ---------------------------------------------------------------- page: buttons
static std::string defaultLabel(int btn, const MouseModel& mm) {
    if (btn < BTN_HOOK_COUNT) return "Default (normal click)";
    const ExtraButton* eb = mm.button(btn);
    if (!eb || eb->stock.act == Act::Default) return btn >= BTN_CID_BASE ? "Default (normal function)" : "Default (does nothing)";
    return "Default (" + bindingSummary(eb->stock, app::cfg) + ")";
}

static void bindingEditor(Profile& p, MouseSettings& ms, const MouseModel& mm, int btn) {
    Binding& b = ms.bind[btn];
    float w = ImGui::GetContentRegionAvail().x;
    ImGui::TextDisabled("Action");
    ImGui::SetNextItemWidth(std::min(w, 320 * s));
    std::string cur = b.act == Act::Default ? defaultLabel(btn, mm) : actName(b.act);
    if (beginCombo("##act", cur.c_str(), ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < (int)Act::COUNT; ++i) {
            Act a = (Act)i;
            std::string l = a == Act::Default ? defaultLabel(btn, mm) : actName(a);
            if (ImGui::Selectable(l.c_str(), b.act == a)) {
                b.act = a;
                if (a == Act::Macro && b.macro < 0 && !app::cfg.macros.empty()) b.macro = app::cfg.macros[0].id;
                if (a == Act::Key && !b.vk) b.vk = 'E';
                g_dirty = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::Dummy(ImVec2(0, 2 * s));
    switch (b.act) {
        case Act::Key: {
            ImGui::TextDisabled("Key (held as long as you hold the button)");
            if (keyField("key", &b.vk, {1, p.id, btn}, 190 * s)) g_dirty = true;
            const char* mn[4] = {"Ctrl", "Shift", "Alt", "Win"};
            for (int i = 0; i < 4; ++i) {
                bool on = b.mods & (1 << i);
                if (checkbox(mn[i], &on)) {
                    b.mods = on ? (b.mods | (1 << i)) : (b.mods & ~(1 << i));
                    g_dirty = true;
                }
                if (i < 3) ImGui::SameLine(0, 14 * s);
            }
            break;
        }
        case Act::Mouse: {
            int mb = b.mouse;
            if (mouseCombo("##mb", &mb, 220 * s)) {
                b.mouse = (uint8_t)mb;
                g_dirty = true;
            }
            break;
        }
        case Act::Macro: {
            if (app::cfg.macros.empty()) {
                muted("You don't have any macros yet.");
                if (button(I_ADD "  Create a macro")) {
                    Macro& m = createMacro();
                    b.macro = m.id;
                    g_page = P_MACROS;
                }
                break;
            }
            Macro* m = macroById(b.macro);
            ImGui::SetNextItemWidth(std::min(w, 320 * s));
            if (beginCombo("##macro", m ? m->name.c_str() : "Choose a macro")) {
                for (auto& x : app::cfg.macros)
                    if (ImGui::Selectable(x.name.c_str(), x.id == b.macro)) {
                        b.macro = x.id;
                        g_dirty = true;
                    }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (button(I_EDIT "  Edit")) {
                if (m) g_selMacro = m->id;
                g_page = P_MACROS;
            }
            if (m) {
                const char* mode = m->mode == MacroMode::Once ? "Runs once per press." :
                                   m->mode == MacroMode::WhileHeld ? "Repeats while you hold the button." :
                                                                     "Press to start repeating, press again to stop.";
                muted("%s", mode);
            }
            break;
        }
        case Act::DpiShift:
            muted("While held, DPI drops to %d. Release to go back.", ms.shiftDpi);
            ImGui::SetNextItemWidth(std::min(w, 320 * s));
            if (slider("##sh", &ms.shiftDpi, mm.dpiMin(), std::max(mm.dpiMin() + 1, std::min(mm.dpiMax(), 6400)), "%d DPI", ImGuiSliderFlags_Logarithmic)) {
                ms.shiftDpi = mm.snapDpi(ms.shiftDpi);
                g_dirty = true;
            }
            break;
        case Act::DpiUp:
        case Act::DpiDown:
        case Act::DpiCycle: muted("Uses the DPI stages from the DPI & Speed page."); break;
        case Act::Disabled: muted("This button won't do anything."); break;
        case Act::Default:
            if (btn < BTN_HOOK_COUNT) muted("Works like a normal mouse button.");
            else muted("%s", defaultLabel(btn, mm).c_str());
            break;
        default: break;
    }
}

#include "ui_devices.inc"

static void pageButtons(const DeviceStatus& d) {
    profileHeader("Buttons", "Pick a button on the mouse or in the list to change it.");
    deviceBanner(d);
    Profile& p = *app::profileById(g_editId);
    MouseSettings& ms = editSettings(p);
    MouseModel mm = editModel();
    float avail = ImGui::GetContentRegionAvail().x;
    float leftW = std::min(430 * s, avail * 0.46f);
    float h = std::max(470 * s, ImGui::GetContentRegionAvail().y - 4 * s);
    std::vector<int> order = {BTN_MIDDLE, BTN_BACK, BTN_FORWARD};
    for (auto& eb : mm.buttons) order.push_back(eb.id);
    beginCard("##diag", ImVec2(leftW, h));
    cardTitle(mm.key.empty() ? "Your mouse" : mm.key.c_str());
    mouseArt(ImVec2(leftW - 40 * s, h - 80 * s), mm, order);
    endCard();
    ImGui::SameLine(0, 14 * s);

    ImGui::BeginChild("##btnlist", ImVec2(0, h), 0, ImGuiWindowFlags_NoBackground);
    if (std::find(order.begin(), order.end(), g_selBtn) == order.end()) g_selBtn = BTN_BACK;
    for (int k = 0; k < (int)order.size(); ++k) {
        int btn = order[k];
        bool sel = g_selBtn == btn;
        ImGui::PushID(btn);
        beginCard("##row", ImVec2(ImGui::GetContentRegionAvail().x, 0), sel ? CARD_HI : CARD);
        ImVec2 rp = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##hdr", ImVec2(ImGui::GetContentRegionAvail().x, 46 * s));
        if (ImGui::IsItemClicked()) g_selBtn = btn;
        // the number matches the picture; plain figures, no badge
        char num[4];
        snprintf(num, sizeof num, "%d", k + 1);
        ImGui::PushFont(fSemi);
        ImVec4 nb = inkBounds(num);  // centred on its slot by its ink ("1" sits right of its advance)
        DL()->AddText(ImFloor(rp + ImVec2(12 * s - (nb.x + nb.z) / 2, 1 * s)), C(sel ? TEXT : DIM), num);
        DL()->AddText(rp + ImVec2(32 * s, 1 * s), C(TEXT), buttonName(btn, &mm).c_str());
        ImGui::PopFont();
        ImGui::PushFont(fSmall);
        Binding cb = ms.get(btn);
        std::string sum = cb.act == Act::Default ? defaultLabel(btn, mm) : bindingSummary(cb, app::cfg);
        DL()->AddText(rp + ImVec2(32 * s, 24 * s), C(cb.act == Act::Default ? MUTED : TEXT_SOFT), sum.c_str());
        ImGui::PopFont();
        if (sel) {
            ImGui::Dummy(ImVec2(0, 4 * s));
            bindingEditor(p, ms, mm, btn);
        }
        endCard();
        ImGui::PopID();
        ImGui::Dummy(ImVec2(0, 2 * s));
    }
    if (mm.buttons.empty())
        muted("No extra buttons found on this mouse beyond the standard five.");
    muted("Left and right click always stay as they are, so you can't lock yourself out.");
    ImGui::EndChild();
}

// ---------------------------------------------------------------- page: macros
static void stepIcon(StepKind k, ImVec2 p) {
    const char* ic = k == StepKind::Delay ? I_TIMER : (k == StepKind::KeyDown || k == StepKind::KeyUp) ? I_KEYBOARD : I_MOUSE;
    // neutral: presses in full text, releases and waits muted (the step's own words say which it is)
    uint32_t col = k == StepKind::Delay ? DIM : (k == StepKind::KeyDown || k == StepKind::MouseDown) ? TEXT_SOFT : MUTED;
    DL()->AddText(p, C(col), ic);
}

static const char* kindTitle(MacroKind k) {
    switch (k) {
        case MacroKind::Clicker: return "Auto-clicker";
        case MacroKind::KeySpam: return "Repeat a key";
        case MacroKind::Combo: return "Key combo";
        default: return "Recorded keys";
    }
}

static std::string macroSummary(const Macro& m) {
    std::string s = m.hotkeyVk ? hotkeyName(m.hotkeyVk, m.hotkeyMods) : "no key";
    s += "  ·  ";
    switch (m.kind) {
        case MacroKind::Clicker: s += std::to_string(m.perSecond) + " clicks/s"; break;
        case MacroKind::KeySpam: s += vkName(m.keyVk) + " × " + std::to_string(m.perSecond) + "/s"; break;
        case MacroKind::Combo: s += hotkeyName(m.keyVk, m.keyMods); break;
        default: s += std::to_string(m.steps.size()) + " steps"; break;
    }
    return s;
}

// section heading inside an editor card: small semibold text over a hairline, no numbered badge
static void sectionHeader(const char* title, bool rule = true) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    if (rule) {
        DL()->AddLine(p, p + ImVec2(w, 0), C(T.hairline, T.hairlineAlpha), std::max(1.f, s));
        ImGui::Dummy(ImVec2(0, 12 * s));
    }
    textColored(fSemi, TEXT, "%s", title);
    ImGui::Dummy(ImVec2(0, 2 * s));
}

static bool modCheckboxes(int* mods) {
    bool ch = false;
    const char* mn[3] = {"Ctrl", "Shift", "Alt"};
    for (int i = 0; i < 3; ++i) {
        bool on = *mods & (1 << i);
        if (checkbox(mn[i], &on)) {
            *mods = on ? (*mods | (1 << i)) : (*mods & ~(1 << i));
            ch = true;
        }
        if (i < 2) ImGui::SameLine(0, 12 * s);
    }
    return ch;
}

// The old step-by-step editor, for recorded / custom macros
static void customStepsEditor(Macro* m) {
    bool rec = hooks::isRecording();
    if (rec) {
        if (dangerButton(I_STOP "  Stop recording")) {
            hooks::stopRecording();
            auto steps = hooks::takeRecording();
            m->steps.insert(m->steps.end(), steps.begin(), steps.end());
            g_dirty = true;
        }
    } else if (button(I_RECORD "  Record keys")) {
        g_capture = {};
        ImGui::ClearActiveID();
        hooks::startRecording();
    }
    ImGui::SameLine();
    if (button(I_ADD "  Key press")) {
        m->steps.push_back({StepKind::KeyDown, 'E'});
        m->steps.push_back({StepKind::Delay, 30});
        m->steps.push_back({StepKind::KeyUp, 'E'});
        g_dirty = true;
    }
    ImGui::SameLine();
    if (button(I_ADD "  Click")) {
        m->steps.push_back({StepKind::MouseDown, MBT_LEFT});
        m->steps.push_back({StepKind::Delay, 30});
        m->steps.push_back({StepKind::MouseUp, MBT_LEFT});
        g_dirty = true;
    }
    ImGui::SameLine();
    if (button(I_ADD "  Wait")) {
        m->steps.push_back({StepKind::Delay, 50});
        g_dirty = true;
    }
    ImGui::SameLine();
    if (button(I_CANCEL "  Clear")) {
        m->steps.clear();
        g_dirty = true;
    }
    if (rec) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        float pulse = 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 5);
        statusDot(p + ImVec2(8 * s, 10 * s), RED, (3 + pulse) * s);
        ImGui::SetCursorScreenPos(p + ImVec2(22 * s, 0));
        textColored(fBody, DANGER_TEXT, "Recording — type your keys anywhere, then press Stop.  (%d so far)", (int)hooks::takeRecording().size());
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V(WELL));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10 * s, 8 * s));
    ImGui::BeginChild("##steps", ImVec2(0, 190 * s), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    if (m->steps.empty()) muted("No steps yet. Press \"Record keys\" and type, or use the + buttons.");
    int remove = -1, moveUp = -1, moveDown = -1;
    for (int i = 0; i < (int)m->steps.size(); ++i) {
        Step& st = m->steps[i];
        ImGui::PushID(i);
        ImVec2 rp = ImGui::GetCursorScreenPos();
        float rw = ImGui::GetContentRegionAvail().x;
        itemFxBegin(ImGui::GetID("##fx"));
        stepIcon(st.kind, rp + ImVec2(4 * s, 7 * s));
        ImGui::SetCursorScreenPos(rp + ImVec2(32 * s, 2 * s));
        ImGui::SetNextItemWidth(140 * s);
        if (beginCombo("##kind", stepKindName(st.kind))) {
            for (int k = 0; k < (int)StepKind::COUNT; ++k)
                if (ImGui::Selectable(stepKindName((StepKind)k), (int)st.kind == k)) {
                    StepKind nk = (StepKind)k;
                    bool isKey = nk == StepKind::KeyDown || nk == StepKind::KeyUp;
                    bool isMouse = nk == StepKind::MouseDown || nk == StepKind::MouseUp;
                    if (isKey && !(st.kind == StepKind::KeyDown || st.kind == StepKind::KeyUp)) st.value = 'E';
                    if (isMouse && !(st.kind == StepKind::MouseDown || st.kind == StepKind::MouseUp)) st.value = MBT_LEFT;
                    if (nk == StepKind::Delay && st.kind != StepKind::Delay) st.value = 30;
                    st.kind = nk;
                    g_dirty = true;
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, 8 * s);
        if (st.kind == StepKind::KeyDown || st.kind == StepKind::KeyUp) {
            uint8_t vk = (uint8_t)st.value;
            if (keyField("k", &vk, {2, m->id, i}, 150 * s)) st.value = vk, g_dirty = true;
        } else if (st.kind == StepKind::MouseDown || st.kind == StepKind::MouseUp) {
            if (mouseCombo("##mb", &st.value, 150 * s)) g_dirty = true;
        } else {
            ImGui::SetNextItemWidth(150 * s);
            if (ImGui::DragInt("##ms", &st.value, 1.f, 0, 60000, "%d ms", ImGuiSliderFlags_AlwaysClamp)) g_dirty = true;
        }
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(std::max(rp.x + rw - 3 * 34 * s, ImGui::GetCursorScreenPos().x), rp.y + 2 * s));
        ImGui::PushStyleColor(ImGuiCol_Button, V(0, 0));
        if (button(I_UP, ImVec2(30 * s, 0))) moveUp = i;
        ImGui::SameLine(0, 4 * s);
        if (button(I_DOWN, ImVec2(30 * s, 0))) moveDown = i;
        ImGui::SameLine(0, 4 * s);
        ImGui::PushStyleColor(ImGuiCol_Text, V(DANGER_TEXT));
        if (button(I_CANCEL, ImVec2(30 * s, 0))) remove = i;
        ImGui::PopStyleColor(2);
        ImGui::SetCursorScreenPos(rp + ImVec2(0, 42 * s));
        ImGui::Dummy(ImVec2(0, 0));
        itemFxEnd(localPos(rp));
        ImGui::PopID();
    }
    // steps are kept by position, so tell the rows that moved where they came from (they slide into place)
    auto stepFx = [&](int i) {
        ImGui::PushID(i);
        ImGuiID id = ImGui::GetID("##fx");
        ImGui::PopID();
        return id;
    };
    float rowH = 40 * s;
    if (remove >= 0) {
        m->steps.erase(m->steps.begin() + remove), g_capture = {}, g_dirty = true;
        for (int j = remove; j < (int)m->steps.size(); ++j) itemFxKick(stepFx(j), rowH);
    }
    if (moveUp > 0) {
        std::swap(m->steps[moveUp], m->steps[moveUp - 1]), g_dirty = true;
        itemFxKick(stepFx(moveUp - 1), rowH), itemFxKick(stepFx(moveUp), -rowH);
    }
    if (moveDown >= 0 && moveDown + 1 < (int)m->steps.size()) {
        std::swap(m->steps[moveDown], m->steps[moveDown + 1]), g_dirty = true;
        itemFxKick(stepFx(moveDown + 1), -rowH), itemFxKick(stepFx(moveDown), rowH);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

static void templatePicker() {
    ImGui::SetNextWindowSize(ImVec2(380 * s, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8 * s, 8 * s));
    if (ImGui::BeginPopup("##newmacro")) {
        ImGui::Indent(8 * s);
        ImGui::Dummy(ImVec2(0, 2 * s));
        textColored(fSmall, MUTED, "New macro");
        ImGui::Unindent(8 * s);
        struct T {
            MacroKind kind;
            const char* icon;
            const char* title;
            const char* desc;
        } ts[] = {
            {MacroKind::Clicker, I_MOUSE, "Auto-clicker", "Clicks for you, like skipping game dialogue"},
            {MacroKind::KeySpam, I_KEYBOARD, "Repeat a key", "Presses one key over and over"},
            {MacroKind::Combo, I_KEYBOARD, "Key combo", "A shortcut like Ctrl + C on one key"},
            {MacroKind::Custom, I_RECORD, "Record your own", "Record keys, then edit the steps"},
        };
        for (auto& t : ts) {
            ImGui::PushID(t.title);
            ImVec2 p = ImGui::GetCursorScreenPos();
            float w = ImGui::GetContentRegionAvail().x, h = kListRowH * s;
            if (ImGui::InvisibleButton("##t", ImVec2(w, h))) {
                Macro m = makeTemplate(t.kind, newId());
                app::cfg.macros.push_back(m);
                g_selMacro = m.id;
                g_dirty = true;
                ImGui::CloseCurrentPopup();
            }
            bool hov = ImGui::IsItemHovered();
            float hv = tw(ImGui::GetID("##hv"), hov ? 1.f : 0.f, fd(motion::kFast));
            if (hv > 0.f) DL()->AddRectFilled(p, p + ImVec2(w, h), C(HOVER_OVL, (int)((HOVER_A + 2) * hv)), 8 * s);
            ImGui::PushFont(fHead);
            ImVec2 is = ImGui::CalcTextSize(t.icon);
            DL()->AddText(ImVec2(std::round(p.x + 12 * s), std::round(p.y + (h - is.y) / 2)), C(hov ? TEXT : TEXT_SOFT), t.icon);
            ImGui::PopFont();
            ImGui::PushFont(fSemi);
            DL()->AddText(p + ImVec2(44 * s, 8 * s), C(TEXT), t.title);
            ImGui::PopFont();
            ImGui::PushFont(fSmall);
            DL()->AddText(p + ImVec2(44 * s, 31 * s), C(MUTED), t.desc);
            ImGui::PopFont();
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

static void restartAsAdmin() {
    app::saveNow();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = app::exePath.c_str();
    sei.lpParameters = L"--restart";
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) app::requestQuit();
}

// the built-in gacha dialogue skipper: what it's for and the administrator note for HoYoverse games (flat text,
// no box: it sits inside the macro's card)
static void gachaInfoCard(const Macro& m) {
    std::string key = m.hotkeyVk ? hotkeyName(m.hotkeyVk, m.hotkeyMods) : "your key";
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(ImGui::GetContentRegionAvail().x, 620 * s));
    ImGui::PushFont(fSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, V(TEXT_SOFT));
    ImGui::TextWrapped("Clicks through long story dialogue in games that have no Skip button. Press %s to start it, and %s again "
                       "when you need to pick an answer.",
                       key.c_str(), m.hotkeyVk ? key.c_str() : "it");
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, 6 * s));
    Settings& st = app::cfg.s;
    if (app::isAdmin) {
        chip("Running as administrator, so HoYoverse games accept its clicks", GREEN);
        return;
    }
    chip("HoYoverse games need administrator", AMBER);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(ImGui::GetContentRegionAvail().x, 620 * s));
    ImGui::PushFont(fSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, V(MUTED));
    ImGui::TextWrapped("Genshin Impact, Honkai: Star Rail and Zenless Zone Zero run as administrator, so Windows blocks clicks from "
                       "Plume unless Plume does too.");
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, 2 * s));
    float x0 = ImGui::GetCursorScreenPos().x, right = x0 + ImGui::GetContentRegionAvail().x;
    if (button(I_SHIELD "  Restart as administrator")) restartAsAdmin();
    if (!st.runAsAdmin) {
        const char* always = "Always start as administrator";
        if (ImGui::GetItemRectMax().x + 8 * s + buttonW(always) < right) ImGui::SameLine(0, 8 * s);
        if (button(always)) {
            st.runAsAdmin = true;
            g_dirty = true;
            app::applyAutostart();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Same as Settings > Start with administrator rights. Windows asks for permission once.");
    } else {
        ImGui::SameLine(0, 12 * s);
        ImGui::AlignTextToFramePadding();
        muted("Starts as administrator next time.");
    }
}

static void pageMacros() {
    ImGui::PushFont(fTitle);
    ImGui::TextUnformatted("Macros");
    ImGui::PopFont();
    muted("Clicks, key presses or whole sequences, started by a key or a mouse button.");
    ImGui::Dummy(ImVec2(0, 6 * s));

    float h = ImGui::GetContentRegionAvail().y - 4 * s;
    float listW = 250 * s;
    beginCard("##mlist", ImVec2(listW, h));
    if (accentButton(I_ADD "  New macro", ImVec2(-1, 0))) ImGui::OpenPopup("##newmacro");
    templatePicker();
    ImGui::Dummy(ImVec2(0, 6 * s));
    for (auto& m : app::cfg.macros) {
        ImGui::PushID(m.id);
        ImVec2 rp = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        itemFxBegin(ImGui::GetID("##fx"));  // rows fade in when added and slide up when one above is deleted
        ImGui::InvisibleButton("##m", ImVec2(w, kListRowH * s));
        bool sel = g_selMacro == m.id, hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) {
            g_selMacro = m.id;
            g_capture = {};
        }
        float hv = tw(ImGui::GetID("##hv"), hov && !sel ? 1.f : 0.f, fd(motion::kFast));
        float sv = tw(ImGui::GetID("##sv"), sel ? 1.f : 0.f, fd(motion::kStandard));
        if (hv > 0.f) DL()->AddRectFilled(rp, rp + ImVec2(w, kListRowH * s), C(HOVER_OVL, (int)(HOVER_A * hv)), 8 * s);
        if (sv > 0.f) {
            DL()->AddRectFilled(rp, rp + ImVec2(w, kListRowH * s), C(0xFFFFFF, (int)(13 * sv)), 8 * s);
            DL()->AddRectFilled(rp + ImVec2(0, 18 * s), rp + ImVec2(2 * s, 38 * s), C(ACCENT, (int)(255 * sv)), 1 * s);
        }
        bool running = actions::macroRunning(m.id);
        ImGui::PushFont(fSemi);
        DL()->PushClipRect(rp, rp + ImVec2(w - 24 * s, kListRowH * s), true);
        DL()->AddText(rp + ImVec2(12 * s, 8 * s), C(m.enabled ? TEXT : DIM), m.name.c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        ImGui::PushFont(fSmall);
        DL()->PushClipRect(rp, rp + ImVec2(w - 6 * s, kListRowH * s), true);
        DL()->AddText(rp + ImVec2(12 * s, 31 * s), C(m.enabled ? MUTED : DIM),
                      ((m.enabled ? "" : "Off  ·  ") + macroSummary(m)).c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        if (running) statusDot(rp + ImVec2(w - 14 * s, 19 * s), GREEN, 3.5f * s);
        itemFxEnd(localPos(rp));
        ImGui::PopID();
    }
    endCard();
    ImGui::SameLine(0, 14 * s);

    Macro* m = macroById(g_selMacro);
    if (!m && !app::cfg.macros.empty()) {
        g_selMacro = app::cfg.macros[0].id;
        m = &app::cfg.macros[0];
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##meditscroll", ImVec2(0, h), 0, ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    beginCard("##medit", ImVec2(ImGui::GetContentRegionAvail().x, 0));
    if (!m) {
        cardTitle("No macros yet", "Click \"New macro\" and pick what it should do.");
        endCard();
        ImGui::EndChild();
        return;
    }
    ImGui::PushID(m->id);
    bool running = actions::macroRunning(m->id);

    // name, on/off switch, delete (the built-in macro can't be deleted)
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x - (m->builtIn ? 190 : 330) * s, 300 * s));
    ImGui::PushFont(fSemi);
    if (inputText("##name", &m->name)) g_dirty = true;
    ImGui::PopFont();
    ImGui::SameLine();
    if (m->builtIn) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3 * s);
        chip("Built-in", DIM);
        ImGui::SameLine();
    }
    if (running) chip("Running", GREEN);
    {
        float delW = m->builtIn ? 0 : 120 * s, gap = m->builtIn ? 0 : 14 * s;
        float right = ImGui::GetWindowContentRegionMax().x;
        ImGui::SameLine(right - delW - gap - 36 * s);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (ImGui::GetFrameHeight() - 20 * s) / 2);
        if (toggle("##enabled", &m->enabled)) {
            if (!m->enabled) actions::stopMacro(m->id);
            g_dirty = true;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(m->enabled ? "Turn this macro off (its key and mouse buttons stop doing anything)" : "Turn this macro on");
    }
    if (!m->builtIn) {
        float delW = 120 * s;
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - delW);
        if (dangerButton(I_DELETE "  Delete", ImVec2(delW, 0))) {
            int id = m->id;
            actions::stopMacro(id);  // a running auto-clicker would otherwise keep going with no way to stop it
            auto unbind = [id](std::map<int, Binding>& bind) {
                for (auto& b : bind)
                    if (b.second.act == Act::Macro && b.second.macro == id) b.second = Binding{};
            };
            for (auto& p : app::cfg.profiles) {  // mouse, keyboard and wheel buttons that started it go back to Default
                for (auto& mk : p.mice) unbind(mk.second.bind);
                for (auto& kk : p.keyboards) unbind(kk.second.bind);
                for (auto& wk : p.wheels) unbind(wk.second.bind);
            }
            app::cfg.macros.erase(std::remove_if(app::cfg.macros.begin(), app::cfg.macros.end(), [id](const Macro& x) { return x.id == id; }),
                                  app::cfg.macros.end());
            g_selMacro = -1;
            g_capture = {};
            g_dirty = true;
            ImGui::PopID();
            endCard();
            ImGui::EndChild();
            return;
        }
    }
    ImGui::Dummy(ImVec2(0, 8 * s));
    if (!m->enabled) {
        ImGui::PushFont(fSmall);
        ImGui::PushStyleColor(ImGuiCol_Text, V(AMBER));
        ImGui::TextWrapped("This macro is off: %s and any mouse button set to it do nothing until you switch it on.",
                           m->hotkeyVk ? hotkeyName(m->hotkeyVk, m->hotkeyMods).c_str() : "its key");
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
    if (m->builtIn) {
        gachaInfoCard(*m);
        ImGui::Dummy(ImVec2(0, 12 * s));
    }

    // (1) what it does
    sectionHeader(kindTitle(m->kind), false);
    bool rebuild = false;
    switch (m->kind) {
        case MacroKind::Clicker: {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Click the");
            ImGui::SameLine();
            int b = m->clickButton;
            if (mouseCombo("##clickbtn", &b, 150 * s)) m->clickButton = b, rebuild = true;
            ImGui::SameLine();
            ImGui::TextUnformatted("button");
            break;
        }
        case MacroKind::KeySpam: {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Press the key");
            ImGui::SameLine();
            uint8_t vk = (uint8_t)m->keyVk;
            if (keyField("spamkey", &vk, {3, m->id, 0}, 150 * s)) m->keyVk = vk, rebuild = true;
            ImGui::SameLine();
            ImGui::TextUnformatted("over and over");
            break;
        }
        case MacroKind::Combo: {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Press");
            ImGui::SameLine();
            if (modCheckboxes(&m->keyMods)) rebuild = true;
            ImGui::SameLine(0, 14 * s);
            ImGui::TextUnformatted("+");
            ImGui::SameLine();
            uint8_t vk = (uint8_t)m->keyVk;
            if (keyField("combokey", &vk, {3, m->id, 0}, 150 * s)) m->keyVk = vk, rebuild = true;
            muted("Sends %s in one go.", hotkeyName(m->keyVk, m->keyMods).c_str());
            break;
        }
        default: customStepsEditor(m); break;
    }
    if (m->kind == MacroKind::Clicker || m->kind == MacroKind::KeySpam) {
        ImGui::Dummy(ImVec2(0, 2 * s));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Speed");
        ImGui::SameLine(80 * s);
        ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, 340 * s));
        if (slider("##speed", &m->perSecond, 1, 30, m->kind == MacroKind::Clicker ? "%d clicks per second" : "%d presses per second"))
            rebuild = true;
        muted("10 per second suits game dialogue.");
    }
    if (rebuild) {
        buildSteps(*m);
        g_dirty = true;
    }
    ImGui::Dummy(ImVec2(0, 10 * s));

    // (2) how it runs
    sectionHeader("How it runs");
    int mode = (int)m->mode;
    if (segmented("##mode", {"Once per press", "While held", "On / Off"}, &mode, std::min(ImGui::GetContentRegionAvail().x, 470 * s))) {
        m->mode = (MacroMode)mode;
        g_dirty = true;
    }
    muted(m->mode == MacroMode::Once ? "Each press runs it one time."
          : m->mode == MacroMode::WhileHeld ? "Keeps going while you hold the key or button, stops when you let go."
                                            : "Press once to start, press again to stop. It also stops by itself if you switch to another window.");
    if (m->kind == MacroKind::Custom && m->mode != MacroMode::Once) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Pause between repeats");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(96 * s);
        int gap = m->repeatGapMs;
        if (inputInt("##gap", &gap, 0, 0) && gap != m->repeatGapMs) m->repeatGapMs = std::clamp(gap, 0, 10000), g_dirty = true;
        ImGui::SameLine();
        ImGui::TextDisabled("ms");
    }
    ImGui::Dummy(ImVec2(0, 10 * s));

    // (3) start / stop key
    sectionHeader("Start and stop");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Keyboard key");
    ImGui::SameLine(130 * s);
    {
        uint8_t hk = (uint8_t)m->hotkeyVk;
        if (keyField("hotkey", &hk, {4, m->id, 0}, 150 * s)) {
            m->hotkeyVk = hk;
            g_dirty = true;
        }
        if (m->hotkeyVk) {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, V(0, 0));
            if (button(I_CANCEL "##clearhk")) m->hotkeyVk = 0, m->hotkeyMods = 0, g_dirty = true;
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("No keyboard key");
        }
    }
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 130 * s);
    if (modCheckboxes(&m->hotkeyMods)) g_dirty = true;
    if (m->hotkeyVk && hooks::hotkeyTaken(m->id))
        textColored(fSmall, DANGER_TEXT, "Another app already uses %s. Pick a different key.", hotkeyName(m->hotkeyVk, m->hotkeyMods).c_str());
    else if (m->hotkeyVk)
        muted("Works in any app or game. F-keys like F8 suit games, which rarely use them.");
    else
        muted("Click the box and press the key you want, e.g. F8.");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Mouse button");
    ImGui::SameLine(130 * s);
    if (button(I_MOUSE "  Choose on the Buttons page")) g_page = P_BUTTONS, g_devPicked = true, g_devKind = DevKind::Mouse;

    // tips for repeating macros in games
    if ((m->kind == MacroKind::Clicker || m->kind == MacroKind::KeySpam) && m->mode != MacroMode::Once) {
        ImGui::Dummy(ImVec2(0, 10 * s));
        sectionHeader("In a game");
        std::string key = m->hotkeyVk ? hotkeyName(m->hotkeyVk, m->hotkeyMods) : "your key";
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(ImGui::GetContentRegionAvail().x, 620 * s));
        ImGui::PushFont(fSmall);
        ImGui::PushStyleColor(ImGuiCol_Text, V(TEXT_SOFT));
        ImGui::TextWrapped("1.  Get to the conversation.");
        ImGui::TextWrapped("2.  Point the mouse at an empty part of the dialogue box, not on a choice.");
        ImGui::TextWrapped("3.  Press %s to start, and %s again to pick an answer.", key.c_str(), m->hotkeyVk ? key.c_str() : "it");
        ImGui::PopStyleColor();
        if (!app::isAdmin && !m->builtIn) {
            ImGui::PushStyleColor(ImGuiCol_Text, V(AMBER));
            ImGui::TextWrapped("Games that run as administrator, like Genshin Impact, ignore Plume's clicks unless Plume runs as "
                               "administrator too (Settings, Advanced).");
            ImGui::PopStyleColor();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, V(MUTED));
        ImGui::TextWrapped("Some games don't allow auto-clickers. Use it where it's allowed.");
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::PopTextWrapPos();
    }
    ImGui::PopID();
    endCard();
    ImGui::EndChild();
}

// ---------------------------------------------------------------- page: profiles
struct RunningApp {
    std::string exe, title;
};
static std::vector<RunningApp> g_apps;
static BOOL CALLBACK enumWin(HWND h, LPARAM) {
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    wchar_t t[256];
    int n = GetWindowTextW(h, t, 256);
    if (n <= 0) return TRUE;
    std::string exe = hooks::exeOfWindow(h);
    static const std::set<std::string> skip = {"plume.exe", "applicationframehost.exe", "textinputhost.exe",
                                               "shellexperiencehost.exe", "searchhost.exe", "startmenuexperiencehost.exe",
                                               "systemsettings.exe", "lockapp.exe"};
    if (exe.empty() || skip.count(exe)) return TRUE;
    for (auto& r : g_apps)
        if (r.exe == exe) return TRUE;
    g_apps.push_back({exe, toUtf8(std::wstring(t, n))});
    return TRUE;
}

static void addExe(Profile& p, std::string exe) {
    for (auto& c : exe) c = (char)tolower((unsigned char)c);
    size_t sl = exe.find_last_of("\\/");
    if (sl != std::string::npos) exe = exe.substr(sl + 1);
    while (!exe.empty() && exe.back() == ' ') exe.pop_back();
    if (exe.empty()) return;
    if (exe.size() < 4 || exe.substr(exe.size() - 4) != ".exe") exe += ".exe";
    // a program can belong to only one profile
    for (auto& q : app::cfg.profiles) q.exes.erase(std::remove(q.exes.begin(), q.exes.end(), exe), q.exes.end());
    p.exes.push_back(exe);
    g_dirty = true;
}

static void pageProfiles() {
    ImGui::PushFont(fTitle);
    ImGui::TextUnformatted("Game profiles");
    ImGui::PopFont();
    {
        std::string fg = app::foregroundExe();
        bool on = app::cfg.s.autoSwitch;
        if (on)
            muted("A game's profile turns on when you open it. Last app in focus: %s", fg.empty() ? "none yet" : fg.c_str());
        else
            muted("Switching by game is off. Turn it on in Settings or the tray menu.");
    }
    ImGui::Dummy(ImVec2(0, 6 * s));
    float h = ImGui::GetContentRegionAvail().y - 4 * s;
    float listW = 250 * s;

    beginCard("##plist", ImVec2(listW, h));
    if (accentButton(I_ADD "  New profile", ImVec2(-1, 0))) {
        Profile np = app::cfg.profiles[0];
        np.id = newId();
        np.name = "New game";
        np.exes.clear();
        app::cfg.profiles.push_back(np);
        g_selProfile = np.id;
        g_dirty = true;
    }
    ImGui::Dummy(ImVec2(0, 6 * s));
    for (size_t i = 0; i < app::cfg.profiles.size(); ++i) {
        auto& p = app::cfg.profiles[i];
        ImGui::PushID(p.id);
        ImVec2 rp = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        itemFxBegin(ImGui::GetID("##fx"));  // rows fade in when added and slide up when one above is deleted
        ImGui::InvisibleButton("##p", ImVec2(w, kListRowH * s));
        bool sel = g_selProfile == p.id, hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) g_selProfile = p.id;
        float hv = tw(ImGui::GetID("##hv"), hov && !sel ? 1.f : 0.f, fd(motion::kFast));
        float sv = tw(ImGui::GetID("##sv"), sel ? 1.f : 0.f, fd(motion::kStandard));
        if (hv > 0.f) DL()->AddRectFilled(rp, rp + ImVec2(w, kListRowH * s), C(HOVER_OVL, (int)(HOVER_A * hv)), 8 * s);
        if (sv > 0.f) {
            DL()->AddRectFilled(rp, rp + ImVec2(w, kListRowH * s), C(0xFFFFFF, (int)(13 * sv)), 8 * s);
            DL()->AddRectFilled(rp + ImVec2(0, 18 * s), rp + ImVec2(2 * s, 38 * s), C(ACCENT, (int)(255 * sv)), 1 * s);
        }
        ImGui::PushFont(fSemi);
        DL()->PushClipRect(rp, rp + ImVec2(w - 26 * s, kListRowH * s), true);
        DL()->AddText(rp + ImVec2(12 * s, 8 * s), C(TEXT), p.name.c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        ImGui::PushFont(fSmall);
        std::string sub = i == 0 ? "Desktop and other apps" : (p.exes.empty() ? "No programs linked" : p.exes[0] + (p.exes.size() > 1 ? "  +" + std::to_string(p.exes.size() - 1) : ""));
        DL()->PushClipRect(rp, rp + ImVec2(w - 8 * s, kListRowH * s), true);
        DL()->AddText(rp + ImVec2(12 * s, 31 * s), C(MUTED), sub.c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        if (p.id == app::activeProfileId) statusDot(rp + ImVec2(w - 14 * s, 19 * s), GREEN, 3.f * s);
        itemFxEnd(localPos(rp));
        ImGui::PopID();
    }
    endCard();
    ImGui::SameLine(0, 14 * s);

    Profile* p = app::profileById(g_selProfile);
    if (!p) {
        p = &app::cfg.profiles[0];
        g_selProfile = p->id;
    }
    bool isDefault = p == &app::cfg.profiles[0];
    beginCard("##pedit", ImVec2(0, h));
    ImGui::PushID(p->id);
    ImGui::TextDisabled("Profile name");
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, 360 * s));
    ImGui::PushFont(fSemi);
    if (inputText("##pname", &p->name)) g_dirty = true;
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, 8 * s));

    if (isDefault) {
        cardTitle("Default profile", "Used everywhere a game has no profile of its own.");
    } else {
        cardTitle("Programs", "This profile is on while one of these is in focus.");
        if (p->exes.empty()) muted("No programs yet. Add the game below.");
        int rm = -1;
        for (size_t i = 0; i < p->exes.size(); ++i) {
            ImGui::PushID((int)i);
            ImVec2 cp = ImGui::GetCursorScreenPos();
            std::string t = p->exes[i];
            ImVec2 ts = ImGui::CalcTextSize(t.c_str());
            float cw = ts.x + 46 * s, chh = 30 * s;
            if (ImGui::GetCursorPosX() + cw > ImGui::GetWindowContentRegionMax().x && i > 0) {
                ImGui::NewLine();
                cp = ImGui::GetCursorScreenPos();
            }
            DL()->AddRectFilled(cp, cp + ImVec2(cw, chh), C(FRAME), 8 * s);
            DL()->AddRect(cp, cp + ImVec2(cw, chh), C(T.hairline, T.hairlineAlpha), 8 * s);
            textCentred(DL(), cp + ImVec2(std::round(12 * s), chh * 0.5f), C(TEXT), t.c_str(), true);
            ImGui::SetCursorScreenPos(cp + ImVec2(cw - 28 * s, 3 * s));
            ImGui::PushStyleColor(ImGuiCol_Button, V(0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4 * s, 2 * s));
            if (button(I_CANCEL "##rm", ImVec2(24 * s, 24 * s))) rm = (int)i;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove");
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::SetCursorScreenPos(cp + ImVec2(cw + 8 * s, 0));
            ImGui::Dummy(ImVec2(0, chh));
            ImGui::SameLine(0, 0);
            ImGui::PopID();
        }
        ImGui::NewLine();
        if (rm >= 0) {
            p->exes.erase(p->exes.begin() + rm);
            g_dirty = true;
        }
        ImGui::Dummy(ImVec2(0, 4 * s));
        if (button(I_ADD "  Add a running program")) {
            g_apps.clear();
            EnumWindows(enumWin, 0);
            std::sort(g_apps.begin(), g_apps.end(), [](auto& a, auto& b) { return a.exe < b.exe; });
            ImGui::OpenPopup("##running");
        }
        ImGui::SameLine();
        if (button(I_FOLDER "  Browse")) {
            wchar_t file[MAX_PATH] = L"";
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = g_hwnd;
            ofn.lpstrFilter = L"Programs (*.exe)\0*.exe\0";
            ofn.lpstrFile = file;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameW(&ofn)) addExe(*p, toUtf8(file));
        }
        static std::string typed;
        ImGui::SetNextItemWidth(240 * s);
        bool enter = inputTextHint("##typed", "or type game.exe", &typed, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((button("Add") || enter) && !typed.empty()) {
            addExe(*p, typed);
            typed.clear();
        }

        ImGui::SetNextWindowSize(ImVec2(440 * s, 380 * s), ImGuiCond_Appearing);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * s, 12 * s));
        if (ImGui::BeginPopup("##running")) {
            static std::string filter;
            ImGui::PushFont(fSemi);
            ImGui::TextUnformatted("Pick the game");
            ImGui::PopFont();
            ImGui::PushFont(fSmall);
            ImGui::PushStyleColor(ImGuiCol_Text, V(MUTED));
            ImGui::TextUnformatted("Start it first if it isn't listed.");
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::SetNextItemWidth(-1);
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            inputTextHint("##flt", "Search", &filter);
            ImGui::BeginChild("##rl", ImVec2(0, 0));
            std::string fl = filter;
            for (auto& c : fl) c = (char)tolower((unsigned char)c);
            for (auto& r : g_apps) {
                std::string tl = r.title;
                for (auto& c : tl) c = (char)tolower((unsigned char)c);
                if (!fl.empty() && r.exe.find(fl) == std::string::npos && tl.find(fl) == std::string::npos) continue;
                std::string label = r.exe + "##" + r.exe;
                if (ImGui::Selectable(label.c_str(), false, 0, ImVec2(0, 34 * s))) {
                    addExe(*p, r.exe);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine(160 * s);
                ImGui::PushStyleColor(ImGuiCol_Text, V(MUTED));
                ImGui::TextUnformatted(r.title.substr(0, 60).c_str());
                ImGui::PopStyleColor();
            }
            ImGui::EndChild();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }

    ImGui::Dummy(ImVec2(0, 14 * s));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 8 * s));
    {
        char sum[200];
        MouseSettings& ps = editSettings(*p);
        int ds = std::clamp(ps.defaultStage, 0, (int)ps.stages.size() - 1);
        snprintf(sum, sizeof sum, "%s: starts at %d DPI  ·  %d stages  ·  %d Hz",
                 g_editMouse.empty() ? "Any mouse" : g_editMouse.c_str(), ps.stages[ds], (int)ps.stages.size(), ps.pollHz);
        textColored(fBody, MUTED, "%s", sum);
    }
    if (button(I_BOLT "  Edit DPI")) {
        g_editId = p->id;
        g_selStage = editSettings(*p).defaultStage;
        g_page = P_DPI, g_devPicked = true, g_devKind = DevKind::Mouse;
    }
    ImGui::SameLine();
    if (button(I_MOUSE "  Edit buttons")) {
        g_editId = p->id;
        g_page = P_BUTTONS, g_devPicked = true, g_devKind = DevKind::Mouse;
    }
    ImGui::SameLine();
    if (p->id != app::activeProfileId) {
        if (button(I_PLAY "  Use now")) {
            app::manualOverride = true;
            app::setActiveProfile(p->id, true);
        }
        ImGui::SameLine();
    }
    if (button(I_COPY "  Duplicate")) {
        Profile np = *p;
        np.id = newId();
        np.name = p->name + " copy";
        np.exes.clear();
        app::cfg.profiles.push_back(np);
        g_selProfile = np.id;
        g_dirty = true;
    }
    if (!isDefault) {
        ImGui::SameLine();
        if (dangerButton(I_DELETE "  Delete")) ImGui::OpenPopup("##delprofile");
        if (confirmPopup("##delprofile", ("Delete \"" + p->name + "\"?").c_str(),
                         "Its settings, button bindings and game list are removed. This can't be undone.", "Delete profile")) {
            int id = p->id;
            app::cfg.profiles.erase(std::remove_if(app::cfg.profiles.begin(), app::cfg.profiles.end(), [id](const Profile& x) { return x.id == id; }),
                                    app::cfg.profiles.end());
            if (app::activeProfileId == id) app::setActiveProfile(app::cfg.profiles[0].id, false);
            if (g_editId == id) g_editId = app::cfg.profiles[0].id;
            g_selProfile = app::cfg.profiles[0].id;
            g_dirty = true;
        }
    }
    ImGui::PopID();
    endCard();
}

// ---------------------------------------------------------------- page: settings
// ---------------------------------------------------------------- appearance
static void setTheme(int mode, uint32_t accent) {
    Settings& st = app::cfg.s;
    if (st.theme == mode && st.accent == accent) return;
    st.theme = mode;
    st.accent = accent & 0xFFFFFF;
    theme::set(st.theme, st.accent);  // the next frame draws with it (syncTheme)
    app::markDirty();                 // saved a moment later; nothing is sent to the devices
}

static void setGlass(int glass) {
    Settings& st = app::cfg.s;
    if (st.glass == glass) return;
    st.glass = glass;
    theme::set(st.theme, st.accent, glass);  // cross-fades to the new surfaces (syncTheme)
    app::markDirty();
}

static void appearanceCard(float width, bool showTheme = true, bool showAccent = true, bool showGlass = true, bool showGlow = true,
                           bool showStrength = true, bool showZoom = true) {
    Settings& st = app::cfg.s;
    beginCard("##appearance", ImVec2(width, 0));
    cardTitle("Look and colour", "How Plume's windows look. Changes show straight away.");

    if (showTheme) {
        float segW = 200 * s;
        g_rowId = "theme";
        rowBegin("Theme", st.theme == theme::Oled ? "True black, so OLED pixels switch off." : "Dark glass on a charcoal background.", segW);
        int mode = st.theme == theme::Oled ? 1 : 0;
        if (segmented("##thememode", {"Dark", "OLED"}, &mode, segW)) setTheme(mode == 1 ? theme::Oled : theme::Dark, st.accent);
        rowEnd();
    }
    if (showZoom) {  // minus, the zoom, plus, and Reset (the same as Ctrl + minus / plus / 0)
        int z = g_zoomWant ? g_zoomWant : g_zoom;
        const char* rs = "Reset";
        float vw = 64 * s, bw = ImGui::GetFrameHeight() + 8 * s;
        float cw = bw * 2 + vw + buttonW(rs) + ImGui::GetStyle().ItemSpacing.x * 3;
        g_rowId = "zoom";
        rowBegin("Zoom", "Makes everything in this window bigger or smaller. Ctrl + plus or minus, or Ctrl + mouse wheel.", cw);
        ImGui::BeginDisabled(z <= kZoomMin);
        g_btnGlyph = BG_MINUS;
        bool out = button("##zoomout", ImVec2(bw, 0));
        g_btnGlyph = BG_NONE;
        if (out) zoomBy(-kZoomStep);
        ImGui::EndDisabled();
        ImGui::SameLine();
        {
            char v[8];
            snprintf(v, sizeof v, "%d%%", z);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(vw, ImGui::GetFrameHeight()));
            ImGui::PushFont(fSemi);
            textCentred(DL(), p + ImVec2(vw, ImGui::GetFrameHeight()) * 0.5f, C(TEXT), v);
            ImGui::PopFont();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(z >= kZoomMax);
        g_btnGlyph = BG_PLUS;
        bool in = button("##zoomin", ImVec2(bw, 0));
        g_btnGlyph = BG_NONE;
        if (in) zoomBy(+kZoomStep);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(z == 100);
        if (button(rs)) zoomTo(100);
        ImGui::EndDisabled();
        rowEnd();
    }
    if (showGlass) {
        float segW = 300 * s;
        bool transp = !(T.glass == theme::Solid && st.glass != theme::Solid);  // Solid without being chosen: Windows asked for it
        const char* help = !transp ? "Windows' transparency effects are off, so Plume uses solid surfaces."
                         : st.glass == theme::Liquid && !lg::ready() ? "Your graphics driver can't run Liquid Glass, so Plume shows Frosted."
                         : st.glass == theme::Liquid ? "Glass that bends and blurs what's behind it, with light on its edges."
                         : st.glass == theme::Frosted ? "Lighter translucent glass, without the refraction."
                                                      : "Opaque surfaces with crisp edges.";
        g_rowId = "glass";
        rowBegin("Glass", help, segW);
        int g = st.glass;
        if (segmented("##glassstyle", {"Liquid Glass", "Frosted", "Solid"}, &g, segW)) setGlass(g);
        rowEnd();
    }
    // Glass strength and Glow: Liquid Glass only, so the rows show only while it is the style in use. Each theme
    // keeps its own value; dragging applies live (the palette is rebuilt on change, nothing redraws on its own).
    auto pctRow = [&](const char* id, const char* label, const char* help, int* v, int mx, int def, bool glowRow) {
        ImGui::PushID(id);
        float sw = 300 * s;
        g_rowId = id;
        rowBegin(label, help, sw);
        ImGui::SetNextItemWidth(sw - buttonW("Reset") - 8 * s);
        bool ch = slider("##pct", v, 0, mx, "%d%%");
        ImGui::SameLine(0, 8 * s);
        ImGui::BeginDisabled(*v == def);
        if (button("Reset")) *v = def, ch = true;
        ImGui::EndDisabled();
        rowEnd();
        ImGui::PopID();
        if (ch) {
            if (glowRow) theme::setGlow(st.glowDark, st.glowOled);
            else theme::setStrength(st.strengthDark, st.strengthOled);
            app::markDirty();
        }
    };
    if (T.glass == theme::Liquid) {
        bool oled = st.theme == theme::Oled;
        if (showStrength) {
            int* v = oled ? &st.strengthOled : &st.strengthDark;
            pctRow("strength", oled ? "Glass strength (OLED)" : "Glass strength (Dark)",
                   *v == 0 ? "Off: plain smoked panels, no bending or shine." : "How much the glass blurs, bends and shines. Each theme keeps its own.",
                   v, theme::strengthMax(st.theme), theme::strengthDefault(st.theme), false);
        }
        if (showGlow) {
            int* v = oled ? &st.glowOled : &st.glowDark;
            pctRow("glow", oled ? "Glow (OLED)" : "Glow (Dark)",
                   *v == 0 ? (oled ? "Off: no light at all, only black around the glass." : "Off: a plain background behind the glass.")
                   : oled ? "A thin light at the glass edges. The background stays pure black."
                          : "The coloured light behind the glass. Each theme keeps its own.",
                   v, theme::glowMax(st.theme), oled ? theme::kDefaultGlowOled : theme::kDefaultGlowDark, true);
        }
    }
    if (!showAccent) {
        endCard();
        return;
    }

    // a short, quiet set of accents that sit well on the neutral glass; any other colour is one click away
    struct Preset { const char* name; uint32_t rgb; };
    static const Preset presets[] = {
        {"Steel blue (default)", theme::kDefaultAccent}, {"Graphite", 0x9AA1AD}, {"Sage", 0x7FA28C},
        {"Sand", 0xB6A07C},  {"Clay", 0xB4806F}, {"Plume violet", theme::kLegacyAccent},
    };
    const int n = IM_ARRAYSIZE(presets);
    float r = 11 * s, gap = 10 * s, rowW = n * r * 2 + (n - 1) * gap;
    g_rowId = "accent";
    rowBegin("Accent colour", "Used for the selected item, switches and the main button.", rowW);
    for (int i = 0; i < n; ++i) {
        const Preset& pr = presets[i];
        if (i > 0) ImGui::SameLine(0, gap);
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##preset", ImVec2(r * 2, r * 2));
        bool hov = ImGui::IsItemHovered(), sel = st.accent == pr.rgb;
        if (ImGui::IsItemClicked()) setTheme(st.theme, pr.rgb);
        float hv = tw(ImGui::GetID("##hv"), hov ? 1.f : 0.f, fd(motion::kFast));
        ImVec2 c = p + ImVec2(r, r);
        DL()->AddCircleFilled(c, r - (sel ? 4 * s : 0), C(pr.rgb), 28);
        if (sel) DL()->AddCircle(c, r - 0.75f * s, C(TEXT), 28, 1.5f * s);
        else if (hv > 0.01f) DL()->AddCircle(c, r + 2 * s, C(TEXT, (int)(90 * hv)), 28, 1.f * s);
        if (hov) ImGui::SetTooltip("%s  %s", pr.name, theme::toHex(pr.rgb).c_str());
        ImGui::PopID();
    }
    rowEnd();

    // any colour: picker + hex field + reset, on one right-aligned line
    float hexW = 96 * s, resetW = buttonW("Reset"), ctlW = ImGui::GetFrameHeight() + 8 * s + hexW + 8 * s + resetW;
    g_rowId = "accent";
    rowBegin("Custom colour", "Pick one, or type a hex value.", ctlW);
    // the colour wheel opens inside this card, under the row (never a pop-up)
    static bool wheelOpen = false;
    {
        float fh = ImGui::GetFrameHeight();
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##accentpick", ImVec2(fh, fh))) wheelOpen = !wheelOpen;
        bool hov = ImGui::IsItemHovered();
        if (hov) ImGui::SetTooltip(wheelOpen ? "Hide the colour wheel" : "Pick on a colour wheel");
        float hv = tw(ImGui::GetID("##pickhv"), hov || wheelOpen ? 1.f : 0.f, fd(motion::kFast));
        DL()->AddRectFilled(p, p + ImVec2(fh, fh), C(st.accent), 7 * s);
        DL()->AddRect(p, p + ImVec2(fh, fh), C(TEXT, (int)(40 + 120 * hv)), 7 * s, 0, std::max(1.f, s));
    }
    ImGui::SameLine(0, 8 * s);
    static std::string hex;
    static uint32_t hexOf = 0xFFFFFFFF;
    ImGuiID hexId = ImGui::GetID("##accenthex");
    if (ImGui::GetActiveID() != hexId && hexOf != st.accent) hex = theme::toHex(st.accent), hexOf = st.accent;
    ImGui::SetNextItemWidth(hexW);
    bool typed = inputText("##accenthex", &hex, ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_AutoSelectAll);
    uint32_t v = 0;
    bool valid = theme::parseHex(hex, &v);
    size_t digits = hex.size() - (!hex.empty() && hex[0] == '#');
    if (typed && valid && digits == 6) setTheme(st.theme, v), hexOf = v;  // live while typing a full #RRGGBB
    if (ImGui::IsItemDeactivated()) {
        if (valid) setTheme(st.theme, v);  // #RGB too, once you leave the field
        hexOf = 0xFFFFFFFF;                // show the colour in use again
    }
    ImGui::SameLine(0, 8 * s);
    ImGui::BeginDisabled(st.accent == theme::kDefaultAccent);
    if (button("Reset")) setTheme(st.theme, theme::kDefaultAccent);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && st.accent != theme::kDefaultAccent) ImGui::SetTooltip("Back to steel blue");
    ImGui::EndDisabled();
    rowEnd();
    if (!valid && !hex.empty()) textColored(fSmall, RED, "Use a hex colour like #7389A9.");
    if (wheelOpen) {
        float col[3] = {((st.accent >> 16) & 255) / 255.f, ((st.accent >> 8) & 255) / 255.f, (st.accent & 255) / 255.f};
        float pw = std::min(240 * s, ImGui::GetContentRegionAvail().x);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - pw);
        ImGui::SetNextItemWidth(pw);
        if (ImGui::ColorPicker3("##accentwheel", col,
                                ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_PickerHueWheel |
                                    ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoSidePreview |
                                    ImGuiColorEditFlags_NoOptions | ImGuiColorEditFlags_NoTooltip))
            setTheme(st.theme, (uint32_t)std::lround(col[0] * 255) << 16 | (uint32_t)std::lround(col[1] * 255) << 8 |
                                   (uint32_t)std::lround(col[2] * 255));
        ImGui::Dummy(ImVec2(0, 4 * s));
    }
    endCard();
}

// The Settings page: categories on the left (with search), the chosen category's cards on the right.
// Every setting keeps its storage key and default; changing one saves it straight away (g_dirty).
struct SetEntry { int cat; const char* id; const char* label; const char* keys; };
// what the search box looks through (label, the category name and these extra words)
static const SetEntry kSetEntries[] = {
    {SC_LOOK, "theme", "Theme", "dark oled black mode night appearance switch"},
    {SC_LOOK, "glass", "Glass", "liquid glass frosted solid blur transparency transparent refraction material"},
    {SC_LOOK, "strength", "Glass strength", "glass strength intensity blur refraction bend shine rim effect slider"},
    {SC_LOOK, "glow", "Glow", "glow light ambient colour color background brightness slider aurora"},
    {SC_LOOK, "zoom", "Zoom", "zoom size scale bigger smaller larger text font interface magnify ctrl plus minus wheel"},
    {SC_LOOK, "accent", "Accent colour", "color colour accent hex highlight purple violet custom reset"},
    {SC_STARTUP, "startWithWindows", "Start with Windows", "autostart boot login sign in launch"},
    {SC_STARTUP, "startMinimized", "Start minimized", "tray hidden background launch"},
    {SC_STARTUP, "closeToTray", "Keep running in the tray", "close window background exit minimize"},
    {SC_STARTUP, "trayBattery", "Battery level in the tray icon", "battery percent level notification icon clock"},
    {SC_DEVICES, "mouse", "Mouse connection", "mouse reconnect receiver connected device rescan g hub"},
    {SC_DEVICES, "restoreOnboard", "Hand control back to the mouse on exit", "onboard memory exit restore mouse"},
    {SC_DEVICES, "autoSwitch", "Automatic game profiles", "game profile switch focus automatic"},
    {SC_DEVICES, "osd", "On-screen popup", "osd overlay popup dpi notification"},
    {SC_UPDATES, "version", "Check for updates", "update download install github release new"},
    {SC_UPDATES, "autoUpdate", "Update automatically", "auto update automatic install"},
    {SC_UPDATES, "whatsNew", "What's new", "changelog changes release notes new"},
    {SC_ABOUT, "about", "About Plume", "about version number hid++ g hub logitech github"},
    {SC_ADVANCED, "runAsAdmin", "Start with administrator rights", "admin administrator elevated uac games restart"},
    {SC_DATA, "folder", "Open settings folder", "config json file folder appdata backup restore data"},
    {SC_ADVANCED, "exit", "Exit Plume", "quit close exit stop danger"},
};

static std::string lowerAscii(std::string t) {
    for (char& c : t) c = (char)tolower((unsigned char)c);
    return t;
}
// every word of the search has to appear in the setting's label, its category or its extra words
static bool setMatches(const SetEntry& e, const std::string& q) {
    // Glass strength and Glow only exist with Liquid Glass: in the other styles they match nothing, so a page's count
    // never promises a row that isn't there
    if ((!strcmp(e.id, "glow") || !strcmp(e.id, "strength")) && T.glass != theme::Liquid) return false;
    std::string hay = lowerAscii(std::string(e.label) + " " + kSetCats[e.cat].name + " " + e.keys);
    size_t i = 0;
    while (i < q.size()) {
        while (i < q.size() && q[i] == ' ') ++i;
        size_t j = q.find(' ', i);
        if (j == std::string::npos) j = q.size();
        if (j > i && hay.find(q.substr(i, j - i)) == std::string::npos) return false;
        i = j;
    }
    return true;
}
static const std::string* g_setQuery = nullptr;  // lower-case search while drawing, or null for "show all"
static bool showSet(const char* id) {
    bool on = !g_setQuery;
    if (!on)
        for (const SetEntry& e : kSetEntries)
            if (!strcmp(e.id, id)) on = setMatches(e, *g_setQuery);
    if (on) g_rowId = id;
    return on;
}

// Search results: the best match is lit, and Enter (or a jump from elsewhere, like the update badge) opens its page,
// scrolls the setting into view and lights it for a moment
static const char* g_setBest = nullptr;  // the lit search result
static const char* g_flashId = nullptr;  // the setting being lit after a jump
static double g_flashAt = -1;
static bool g_flashScroll = false;
static ImGuiWindow* g_setDetailWin = nullptr;
static std::unordered_map<ImGuiID, float> g_rowHeight;  // each row's height last frame (the light is drawn under it)
static constexpr double kFlashSecs = 1.8;
static void forgetTimedEffects() {
    g_zoomToastAt = -1;
    g_flashId = nullptr, g_flashAt = -1, g_flashScroll = false;
}
static void jumpToSetting(const char* id) {
    for (const SetEntry& e : kSetEntries)
        if (!strcmp(e.id, id)) {
            g_page = P_SETTINGS;
            g_setCat = e.cat;
            g_setSub = 0;           // out of What's new,
            g_setSearch.clear();    // and out of a search, or the setting wouldn't be on screen to light
            g_flashId = e.id, g_flashAt = ImGui::GetTime(), g_flashScroll = true;
            g_animating = true;
            return;
        }
}
// how strongly a row is lit (0..1): the best search result stays lit; a jumped-to row fades out
static float rowLight(const char* id) {
    if (!id) return 0.f;
    if (g_setQuery) return g_setBest && !strcmp(id, g_setBest) ? 1.f : 0.55f;  // every result is lit, the best one most
    if (!g_setQuery && g_flashId && !strcmp(id, g_flashId)) {
        double t = ImGui::GetTime() - g_flashAt;
        if (t >= kFlashSecs) return 0.f;
        g_animating = true;
        if (!g_motion) return 1.f;  // reduced motion: lit, then simply off
        double hold = 0.9;
        return t < hold ? 1.f : (float)(1.0 - motion::ease(Ease::Out, (float)((t - hold) / (kFlashSecs - hold))));
    }
    return 0.f;
}
// draw the light under a settings row that starts at `p` and is `w` wide (height from last frame), and scroll a
// jumped-to row into view once
// A row's surroundings, drawn under it (sizes from the row's height last frame): in Settings a hairline above
// every row but a card's first, a soft hover fill, and the light for search results and a setting jumped to
// (a 3px accent bar on the left and a faint accent tint). Also scrolls a jumped-to row into view once.
static void rowLightDraw(const char* id, ImGuiID key, ImVec2 p, float w) {
    float a = rowLight(id);
    auto it = g_rowHeight.find(key);
    float h = it == g_rowHeight.end() ? 0.f : it->second;
    if (g_setUi) {  // the row spans its inner card; its text is inset 16px
        ImVec2 a0 = p, a1 = p + ImVec2(w, h);
        g_rowsTop = std::min(g_rowsTop, p.y);
        if (h > 0.f) g_rowsBot = std::max(g_rowsBot, p.y + h);
        if (g_cardRows++ > 0) DL()->AddLine(ImVec2(a0.x + 2 * s, p.y), ImVec2(a1.x - 2 * s, p.y), C(T.hairline, T.hairlineAlpha), std::max(1.f, s));
        bool hov = h > 0.f && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(a0, a1, false);
        float hv = tw(subId(key, "rowhv"), hov ? 1.f : 0.f, fd(motion::kFast));
        if (hv > 0.f && h > 0.f) DL()->AddRectFilled(a0 + ImVec2(1, 1) * s, a1 - ImVec2(1, 0) * s, C(0xFFFFFF, (int)(14 * hv)), 11 * s);  // white 5.5%
        if (a > 0.f && h > 0.f) {
            DL()->AddRectFilled(a0 + ImVec2(1, 1) * s, a1 - ImVec2(1, 0) * s, C(ACCENT, (int)(26 * a)), 11 * s);
            DL()->AddRectFilled(ImVec2(a0.x, a0.y + 8 * s), ImVec2(a0.x + 3 * s, a1.y - 8 * s), C(ACCENT, (int)(255 * a)), 1.5f * s);
        }
    } else if (a > 0.f && h > 0.f) {
        ImVec2 a0 = p - ImVec2(10 * s, 6 * s), a1 = p + ImVec2(w + 10 * s, h);
        DL()->AddRectFilled(a0, a1, C(ACCENT, (int)(T.mode == theme::Oled ? 30 * a : 38 * a)), 10 * s);
        DL()->AddRect(a0, a1, C(ACCENT, (int)(130 * a)), 10 * s, 0, std::max(1.f, s));
    }
    if (g_flashScroll && id && g_flashId && !strcmp(id, g_flashId) && !g_setQuery && g_setDetailWin) {
        ImGui::ScrollToRectEx(g_setDetailWin, ImRect(p - ImVec2(0, 20 * s), p + ImVec2(w, std::max(h, 40 * s) + 20 * s)),
                              ImGuiScrollFlags_KeepVisibleCenterY);
        if (h > 0.f) g_flashScroll = false;  // the row has been measured, so it is in place
    }
}
static bool showAny(std::initializer_list<const char*> ids) {
    for (const char* id : ids)
        if (showSet(id)) return true;
    return false;
}

// A settings row: label and helper text on the left, the control (controlW wide) on the right.
// Draw the control right after rowBegin, then call rowEnd.
static ImVec2 g_rowStart, g_rowTextEnd;
static ImGuiID g_rowKey = 0;
static void rowBegin(const char* label, const char* help, float controlW, uint32_t helpCol) {
    float avail = ImGui::GetContentRegionAvail().x;
    g_rowStart = ImGui::GetCursorScreenPos();
    float startX = ImGui::GetCursorPosX();
    g_rowKey = ImGui::GetID(label);
    itemFxBegin(g_rowKey);  // rows fade in, and slide when a search filters the rows around them
    rowLightDraw(g_rowId, g_rowKey, g_rowStart, avail);  // a search's best match, or a setting jumped to
    g_rowId = nullptr;
    float padY = g_setUi ? 13 * s : 0.f, padX = g_setUi ? 16 * s : 0.f;  // Settings rows: 13px / 16px padding
    if (g_setUi) ImGui::SetCursorScreenPos(g_rowStart + ImVec2(padX, padY)), startX += padX, avail -= padX * 2;
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(startX + std::max(80 * s, avail - controlW - 24 * s));
    ImGui::PushFont(fSemi);
    ImGui::TextWrapped("%s", label);
    ImGui::PopFont();
    if (help && *help) {
        ImGui::PushFont(fSmall);
        ImGui::PushStyleColor(ImGuiCol_Text, V(helpCol ? helpCol : MUTED));
        ImGui::TextWrapped("%s", help);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    g_rowTextEnd = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(g_rowStart.x + padX + avail - controlW, g_rowStart.y + padY));
}
static void rowEnd() {
    if (g_setUi) {  // the row ends 13px under its text or its control, whichever is lower
        float y = std::max(g_rowTextEnd.y - ImGui::GetStyle().ItemSpacing.y, ImGui::GetItemRectMax().y) + 13 * s;
        g_rowHeight[g_rowKey] = y - g_rowStart.y;
        ImGui::SetCursorScreenPos(ImVec2(g_rowStart.x, y));
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::SetCursorScreenPos(ImVec2(g_rowStart.x, y));
        itemFxEnd(localPos(g_rowStart));
        return;
    }
    float y = std::max(g_rowTextEnd.y, ImGui::GetItemRectMax().y + ImGui::GetStyle().ItemSpacing.y);
    g_rowHeight[g_rowKey] = y - g_rowStart.y;
    ImGui::SetCursorScreenPos(ImVec2(g_rowStart.x, y));
    ImGui::Dummy(ImVec2(0, 6 * s));
    itemFxEnd(localPos(g_rowStart));
}
// width of a button with this label; filled (accent / danger) buttons use the semibold font
static float buttonW(const char* label, bool filled) {
    if (filled) ImGui::PushFont(fSemi);
    float w = ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
    if (filled) ImGui::PopFont();
    return w;
}
// a toggle setting in row form; returns true when it was switched
static bool toggleSetting(const char* id, const char* label, const char* help, bool* v) {
    if (!showSet(id)) return false;
    if (g_setUi) {  // Settings: the same row as every other setting, with a 42x24 switch on the right
        ImGui::PushID(id);
        rowBegin(label, help, 42 * s);
        bool r = toggle("##t", v);
        rowEnd();
        ImGui::PopID();
        return r;
    }
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGuiID key = ImGui::GetID(id);
    itemFxBegin(key);
    rowLightDraw(id, key, p, ImGui::GetContentRegionAvail().x);
    g_rowId = nullptr;
    bool r = toggleRow(label, help, v);
    g_rowHeight[key] = ImGui::GetCursorScreenPos().y - p.y;
    itemFxEnd(localPos(p));
    return r;
}

static void setCatHeader(int cat) {
    ImGui::PushFont(fHead);
    ImGui::TextUnformatted(kSetCats[cat].name);
    ImGui::PopFont();
    muted("%s", kSetCats[cat].sub);
    ImGui::Dummy(ImVec2(0, 8 * s));
}

static void settingsStartup() {
    Settings& st = app::cfg.s;
    if (showAny({"startWithWindows", "startMinimized"})) {
        beginCard("##startup", ImVec2(-1, 0));
        cardTitle("When Windows starts", "How Plume comes up when you sign in.");
        if (toggleSetting("startWithWindows", "Start with Windows", "Plume starts quietly in the tray when you sign in.",
                          &st.startWithWindows)) {
            g_dirty = true;
            app::applyAutostart();
        }
        if (toggleSetting("startMinimized", "Start minimized",
                          "Plume opens to the tray. Click its icon to show the window.", &st.startMinimized))
            g_dirty = true;
        endCard();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
    if (showAny({"closeToTray", "trayBattery"})) {
        beginCard("##tray", ImVec2(-1, 0));
        cardTitle("Tray icon", "The Plume icon by the clock, and closing this window.");
        if (toggleSetting("closeToTray", "Keep running in the tray",
                          "Closing this window keeps your settings working in the background.", &st.closeToTray))
            g_dirty = true;
        if (toggleSetting("trayBattery", "Battery level in the tray icon",
                          "The icon by the clock shows your mouse's battery instead of the Plume mark.",
                          &st.trayBattery)) {
            g_dirty = true;
            app::refreshTray();
        }
        endCard();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
}

static void settingsDevices(const DeviceStatus& d) {
    Settings& st = app::cfg.s;
    if (showAny({"mouse", "restoreOnboard"})) {
        beginCard("##device", ImVec2(-1, 0));
        cardTitle("Mouse", "The mouse Plume is talking to right now.");
        if (showSet("mouse")) {
            std::string label, help;
            if (d.state == DeviceStatus::Connected) {
                MouseModel cm = app::currentModel();
                label = d.name;
                char buf[256];
                snprintf(buf, sizeof buf, "Connected via %s. DPI %d – %d, polling up to %d Hz, %d extra button%s.", d.via.c_str(),
                         cm.dpiMin(), cm.dpiMax(), cm.rates.empty() ? 1000 : cm.rates.back(), (int)cm.buttons.size(),
                         cm.buttons.size() == 1 ? "" : "s");
                help = buf;
            } else {
                label = "No mouse connected";
                help = d.state == DeviceStatus::Waiting ? "Receiver found, but the mouse is asleep or turned off."
                                                        : "No Logitech mouse found yet. Plug in the receiver or USB cable.";
            }
            const char* rc = I_REFRESH "  Reconnect";
            rowBegin(label.c_str(), help.c_str(), buttonW(rc));
            if (button(rc)) devmgr::post(devmgr::Cmd::Rescan, 1);
            rowEnd();
            if (d.state == DeviceStatus::Connected) {
                muted("Software mode: %s   ·   HID++ features: %s", d.hostMode ? "on" : "n/a", d.features.c_str());
                if (app::cfg.models.size() > 1)
                    muted("Plume remembers settings for %d mice. Each one gets its own DPI, polling rate and buttons.",
                          (int)app::cfg.models.size());
                ImGui::Dummy(ImVec2(0, 4 * s));
            }
        }
        if (toggleSetting("restoreOnboard", "Hand control back to the mouse on exit",
                          "When Plume closes, the mouse uses the profile saved on it.", &st.restoreOnboard))
            g_dirty = true;
        endCard();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
    if (showAny({"autoSwitch", "osd"})) {
        beginCard("##behave", ImVec2(-1, 0));
        cardTitle("Game profiles", "What happens when you switch to a game.");
        if (toggleSetting("autoSwitch", "Automatic game profiles", "Switch profiles when a linked game is in focus.", &st.autoSwitch)) {
            g_dirty = true;
            if (st.autoSwitch) {
                std::string fg = app::foregroundExe();
                app::cfg.s.autoSwitch = true;
                app::onForegroundExe(fg);
            }
        }
        if (toggleSetting("osd", "On-screen popup", "Shows the new DPI or profile for a moment when it changes.", &st.osd)) g_dirty = true;
        endCard();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
}

static void settingsUpdates() {
    Settings& st = app::cfg.s;
    if (showAny({"version", "autoUpdate", "whatsNew"})) {
        beginCard("##updates", ImVec2(-1, 0));
        cardTitle("Updates", "Plume checks GitHub for new versions.");
        if (showSet("version")) {
            updater::Status us = updater::status();
            bool busy = us.state == updater::State::Checking || us.state == updater::State::Downloading ||
                        us.state == updater::State::Installing;
            std::string help;
            uint32_t helpCol = 0;
            switch (us.state) {
                case updater::State::Idle: help = "Not checked yet."; break;
                case updater::State::Checking: help = "Checking GitHub…"; break;
                case updater::State::UpToDate: help = "You're up to date.", helpCol = GREEN; break;
                case updater::State::Available: help = "Plume " + us.latest + " is available.", helpCol = TEXT; break;
                case updater::State::Downloading: help = "Downloading Plume " + us.latest + "… " + std::to_string(us.progress) + "%"; break;
                case updater::State::Installing: help = "Installing. Plume restarts in a moment."; break;
                case updater::State::Error: break;
            }
            if (!us.error.empty() && (us.state == updater::State::Error || us.state == updater::State::Available)) {
                if (!help.empty()) help += " ";
                help += us.error;
                helpCol = DANGER_TEXT;
            }
            bool canInstall = !us.latest.empty() && updater::isNewer(us.latest, PLUME_VERSION) && !busy;
            std::string upd = I_REFRESH "  Update to " + us.latest;
            const char* page = "Release page##gh";
            const char* chk = I_REFRESH "  Check for updates";
            bool showPage = canInstall && !us.pageUrl.empty();
            float cw = canInstall ? buttonW(upd.c_str(), true) + (showPage ? buttonW(page) + ImGui::GetStyle().ItemSpacing.x : 0) : buttonW(chk);
            rowBegin("Check for updates", help.c_str(), cw, helpCol);
            if (canInstall) {
                if (accentButton(upd.c_str())) updater::installNow();
                if (showPage) {
                    ImGui::SameLine();
                    if (button(page)) ShellExecuteW(nullptr, L"open", toWide(us.pageUrl).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
            } else {
                ImGui::BeginDisabled(busy);
                if (button(chk)) updater::checkNow();
                ImGui::EndDisabled();
            }
            rowEnd();
            if (us.state == updater::State::Downloading) {
                // slim pill bar: 8% white track, accent fill, the percentage right-aligned beside it
                char pct[8];
                snprintf(pct, sizeof pct, "%d%%", std::clamp(us.progress, 0, 100));
                ImGui::PushFont(fSmall);
                ImVec2 ts = ImGui::CalcTextSize("100%");
                ImVec2 p = ImGui::GetCursorScreenPos();
                float w = ImGui::GetContentRegionAvail().x, h = 5 * s, bw = std::max(w - ts.x - 10 * s, 20 * s);
                float y = p.y + (ts.y - h) / 2;
                DL()->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + bw, y + h), C(T.tint, 20), h / 2);
                float fw = bw * std::clamp(us.progress, 0, 100) / 100.f;
                if (fw > 0) DL()->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + std::max(fw, h), y + h), C(ACCENT), h / 2);
                ImVec2 pts = ImGui::CalcTextSize(pct);
                DL()->AddText(ImVec2(p.x + w - pts.x, p.y), C(MUTED), pct);
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(w, ts.y + 8 * s));
            }
        }
        if (toggleSetting("autoUpdate", "Update automatically",
                          "Installs new versions when you're not in a game, then restarts quietly in the tray.",
                          &st.autoUpdate))
            g_dirty = true;
        if (showSet("whatsNew")) {
            const char* wn = "Show changes";
            rowBegin("What's new", "Changes in each version.", buttonW(wn));
            if (button(wn)) g_setSub = 1;
            rowEnd();
        }
        endCard();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
}

static void settingsAbout() {
    if (showSet("about")) {
        beginCard("##about", ImVec2(-1, 0));
        cardTitle("What it is", "A small stand-in for G HUB.");
        textColored(fSemi, TEXT, "Version " PLUME_VERSION);  // the one place the version is shown
        muted("It talks to Logitech devices directly over HID++ through the standard Windows driver, so no other Logitech "
              "software is needed.");
        muted("New versions come from github.com/" PLUME_REPO ".");
        endCard();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
}

static void settingsAdvanced() {
    Settings& st = app::cfg.s;
    if (showSet("runAsAdmin")) {
        beginCard("##advanced", ImVec2(-1, 0));
        cardTitle("Administrator rights", "Only needed for games that run as administrator.");
        if (toggleSetting("runAsAdmin", "Start with administrator rights",
                          "For remaps and macros in games that run as administrator. Windows asks once.",
                          &st.runAsAdmin)) {
            g_dirty = true;
            app::applyAutostart();
        }
        if (showSet("runAsAdmin")) {
            if (app::isAdmin) {
                chip("Running as administrator", GREEN);
                ImGui::Dummy(ImVec2(0, 6 * s));
            } else {
                const char* ra = I_SHIELD "  Restart as administrator";
                rowBegin("Administrator rights for this session", "Restarts Plume now with administrator rights.", buttonW(ra));
                if (button(ra)) restartAsAdmin();
                rowEnd();
            }
        }
        endCard();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
    if (showSet("exit")) {
        beginCard("##danger", ImVec2(-1, 0), kCardDanger);
        cardTitle("Exit", "Close Plume completely, tray icon included.");
        // the confirm is a bar inside this card (never a pop-up): Exit Plume, then Exit or Cancel
        static bool asking = false;
        const char* ex = I_POWER "  Exit Plume";
        const char* cancel = "Cancel";
        const char* yes = I_POWER "  Exit now";
        if (!asking) {
            rowBegin("Exit Plume", "Closes Plume and its tray icon.", buttonW(ex, true));
            if (dangerButton(ex)) asking = true;
            rowEnd();
        } else {
            float cw = buttonW(cancel) + ImGui::GetStyle().ItemSpacing.x + buttonW(yes, true);
            rowBegin("Exit Plume?", "Button remaps, macros and game profiles stop working until you open Plume again.", cw,
                     DANGER_TEXT);
            if (button(cancel) || (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::GetIO().WantTextInput)) {
                asking = false;
                g_escUsed = true;  // Esc closed the confirm, so it doesn't also leave Settings
            }
            ImGui::SameLine();
            if (dangerButton(yes)) {
                asking = false;
                app::requestQuit();
            }
            rowEnd();
        }
        if (g_page != P_SETTINGS) asking = false;
        endCard();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
}

static void settingsData() {
    if (showSet("folder")) {
        beginCard("##data", ImVec2(-1, 0));
        cardTitle("Your settings file", "Profiles, macros and settings all live in one file, config.json.");
        const char* of = I_FOLDER "  Open folder";
        rowBegin("Settings folder", "Holds config.json. Copy it to back up profiles, macros and settings.", buttonW(of));
        if (button(of)) {
            std::wstring dir = configDir();
            ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        rowEnd();
        endCard();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
}

// "Good to know": a short list under a page's cards (AniTrack's layout), facts about the page's settings
static void goodToKnow(int cat) {
    const char* tips[4] = {};
    switch (cat) {
        case SC_STARTUP:
            tips[0] = "With \"Keep running in the tray\" on, closing the window keeps remaps, macros and profiles working.";
            tips[1] = "Click the tray icon for the tray menu: profiles, DPI stages and battery.";
            break;
        case SC_LOOK:
            tips[0] = "OLED keeps the background pure black, so those pixels stay off.";
            tips[1] = T.glass == theme::Liquid ? "Glass strength and Glow are kept separately for Dark and OLED."
                                               : "Liquid Glass adds bending, light on the edges and two more sliders.";
            tips[2] = "With Windows' transparency effects off, Plume uses Solid glass.";
            break;
        case SC_DEVICES:
            tips[0] = "Quit G HUB first. With both running, settings jump around.";
            tips[1] = "Each mouse keeps its own DPI, polling rate and buttons.";
            break;
        case SC_UPDATES:
            tips[0] = "New versions come from github.com/" PLUME_REPO ".";
            tips[1] = "Automatic updates wait until you're not in a game.";
            break;
        case SC_DATA:
            tips[0] = "To restore a backup, close Plume completely, put config.json back, then open Plume.";
            break;
        case SC_ADVANCED:
            tips[0] = "Exiting stops remaps, macros and game profiles until you open Plume again.";
            break;
        case SC_ABOUT:
            tips[0] = "\"What's new\" on the Updates page lists the changes in each version.";
            break;
    }
    if (!tips[0]) return;
    // the last card of the page: transparent, a hairline, a bulleted grey list with accent bullets
    beginCard("##goodtoknow", ImVec2(-1, 0), kCardGhost);
    cardTitle("Good to know");
    ImGui::Dummy(ImVec2(0, 6 * s));
    ImGui::PushFont(fSmall);
    for (const char* tip : tips) {
        if (!tip) continue;
        ImVec2 p = ImGui::GetCursorScreenPos();
        float fh = ImGui::GetFontSize();
        statusDot(p + ImVec2(4 * s, std::round(fh * 0.5f + 1 * s)), ACCENT_TEXT, 2.5f * s);
        ImGui::SetCursorScreenPos(p + ImVec2(16 * s, 0));
        ImGui::PushTextWrapPos(0);
        ImGui::PushStyleColor(ImGuiCol_Text, V(MUTED));
        ImGui::TextWrapped("%s", tip);
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 2 * s));
    }
    ImGui::PopFont();
    endCard();
}

static void settingsCategory(int cat, const DeviceStatus& d) {
    switch (cat) {
        case SC_LOOK:
            // the Glow row only exists with Liquid Glass, so a search for it alone shows nothing in the other styles
            if (showAny({"theme", "glass", "accent", "zoom"}) || (showAny({"glow", "strength"}) && T.glass == theme::Liquid)) {
                appearanceCard(-1, showSet("theme"), showSet("accent"), showSet("glass"), showSet("glow"), showSet("strength"),
                               showSet("zoom"));
                ImGui::Dummy(ImVec2(0, 6 * s));
            }
            break;
        case SC_STARTUP: settingsStartup(); break;
        case SC_DEVICES: settingsDevices(d); break;
        case SC_UPDATES: settingsUpdates(); break;
        case SC_DATA: settingsData(); break;
        case SC_ADVANCED: settingsAdvanced(); break;
        case SC_ABOUT: settingsAbout(); break;
    }
}

// the best search result: a label that starts with the search, then one that contains it, then any match (rows that
// only exist with Liquid Glass are skipped in the other styles)
static const char* bestSetting(const std::string& q) {
    if (q.empty()) return nullptr;
    const char* best = nullptr;
    int bestScore = -1;
    for (int c = 0; c < SC_COUNT; ++c)
        for (const SetEntry& e : kSetEntries) {
            if (e.cat != c || !setMatches(e, q)) continue;
            if ((!strcmp(e.id, "glow") || !strcmp(e.id, "strength")) && T.glass != theme::Liquid) continue;
            std::string l = lowerAscii(e.label);
            int sc = l.rfind(q, 0) == 0 ? 2 : l.find(q) != std::string::npos ? 1 : 0;
            if (sc > bestScore) best = e.id, bestScore = sc;
        }
    return best;
}
// the search box: a pill with the magnifier inside and a clear button once there is text. Typing filters every
// page; Enter opens the lit result on its page and lights it there; Ctrl+F or / puts the cursor in it; Esc clears it.
static bool g_focusSearch = false;
static void settingsSearchBox(float w) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 99 * s);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(32 * s, 7 * s));
    // The clear button sits inside the box's right end. It is submitted before the box, so it, not the box, takes
    // the pointer there (ImGui gives a spot to the first item that claims it).
    ImVec2 at = ImGui::GetCursorScreenPos();
    float bw = w > 0 ? w : ImGui::GetContentRegionAvail().x, bh = ImGui::GetFontSize() + 14 * s;
    float cs = bh - 8 * s;
    ImVec2 cp(at.x + bw - cs - 6 * s, at.y + 4 * s);
    bool clearHov = false;
    if (!g_setSearch.empty()) {
        ImGui::SetCursorScreenPos(cp);
        if (ImGui::InvisibleButton("##clearsearch", ImVec2(cs, cs))) {
            g_setSearch.clear();
            g_focusSearch = true;  // the cursor stays in the (now empty) box
        }
        clearHov = ImGui::IsItemHovered();
        ImGui::SetCursorScreenPos(at);
    }
    if (g_focusSearch) {
        ImGui::SetKeyboardFocusHere();
        g_focusSearch = false;
    }
    ImGui::SetNextItemWidth(w);
    inputTextHint("##setsearch", "Search settings", &g_setSearch, ImGuiInputTextFlags_EscapeClearsAll);
    bool enter = ImGui::IsItemDeactivated() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Search every page (Ctrl+F). Enter opens the lit setting. Esc clears it.");
    ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    ImGui::PopStyleVar(2);
    ImGui::PushFont(fSmall);
    ImVec2 is = ImGui::CalcTextSize(I_SEARCH);
    DL()->AddText(ImFloor(ImVec2(mn.x + 12 * s, (mn.y + mx.y - is.y) * 0.5f)), C(MUTED), I_SEARCH);
    ImGui::PopFont();
    if (!g_setSearch.empty()) {  // the clear button's look, drawn over the box
        if (clearHov) DL()->AddCircleFilled(cp + ImVec2(cs, cs) * 0.5f, cs * 0.5f, C(0xFFFFFF, 22), 20);
        ImGui::PushFont(fSmall);
        ImVec2 xs = ImGui::CalcTextSize(I_CLOSE);
        DL()->AddText(ImFloor(cp + (ImVec2(cs, cs) - xs) * 0.5f), C(clearHov ? TEXT : TEXT_SOFT), I_CLOSE);
        ImGui::PopFont();
    }
    if (enter && g_setBest) {
        const char* id = g_setBest;
        g_setSearch.clear();
        g_setSub = 0;
        jumpToSetting(id);
    }
}

static void whatsNewPage();
static void settingsBack() {  // Done and Esc: back to the page Settings was opened from
    g_page = g_beforeSettings;
    g_setSub = 0;
    g_capture = {};
}

// uppercase group heading (11.5px, letter-spaced): GENERAL, DEVICES, APP
static void groupHeading(const char* name, bool first) {
    ImGui::Dummy(ImVec2(0, (first ? 2 : 14) * s - ImGui::GetStyle().ItemSpacing.y));
    ImVec2 p = ImGui::GetCursorScreenPos() + ImVec2(12 * s, 0);
    ImGui::PushFont(fTiny);
    float x = p.x, sp = 11.5f * s * 0.07f;
    uint32_t col = T.mode == theme::Oled ? 0x7C8394 : 0x828A9C;
    for (const char* c = name; *c; ++c) {
        char ch[2] = {*c, 0};
        DL()->AddText(ImVec2(std::round(x), p.y), C(col), ch);
        x += ImGui::CalcTextSize(ch).x + sp;
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() + 4 * s - ImGui::GetStyle().ItemSpacing.y));
    ImGui::PopFont();
}

// how many settings on a page match the search (0 when there's no search)
static int pageHits(int c, const std::string& q) {
    int hits = 0;
    if (!q.empty())
        for (const SetEntry& e : kSetEntries) hits += e.cat == c && setMatches(e, q);
    return hits;
}

// every setting, one by one (a byte compare would also read the unused bytes between the fields)
static bool sameSettings(const Settings& a, const Settings& b) {
    return a.startWithWindows == b.startWithWindows && a.startMinimized == b.startMinimized && a.runAsAdmin == b.runAsAdmin &&
           a.autoSwitch == b.autoSwitch && a.restoreOnboard == b.restoreOnboard && a.osd == b.osd && a.closeToTray == b.closeToTray &&
           a.trayBattery == b.trayBattery && a.autoUpdate == b.autoUpdate && a.theme == b.theme && a.accent == b.accent &&
           a.glass == b.glass && a.glowDark == b.glowDark && a.glowOled == b.glowOled && a.strengthDark == b.strengthDark &&
           a.strengthOled == b.strengthOled && a.zoom == b.zoom;
}
static void pageSettings(const DeviceStatus& d) {
    g_setUi = true;
    g_escUsed = false;
    Settings before = app::cfg.s;  // every change saves at once; the "Saved" pill flashes when one happens
    static ULONGLONG savedAt = 0;
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F, ImGuiInputFlags_RouteGlobal)) g_focusSearch = true;
    if (!ImGui::GetIO().WantTextInput && !g_capture.type && ImGui::IsKeyPressed(ImGuiKey_Slash, false)) g_focusSearch = true;

    float availW = ImGui::GetContentRegionAvail().x, availY = ImGui::GetContentRegionAvail().y - 4 * s;
    // under 760px the side list becomes a bar on top: search and Done, then one scrolling row of page pills
    bool narrow = availW < 760 * s;

    std::string q = lowerAscii(g_setSearch);
    while (!q.empty() && q.back() == ' ') q.pop_back();
    while (!q.empty() && q.front() == ' ') q.erase(0, 1);
    g_setBest = bestSetting(q);
    static std::string lastQ;
    bool qChanged = q != lastQ;
    lastQ = q;
    bool updateReady = updater::status().state == updater::State::Available;
    auto pick = [&](int c) {
        g_setCat = c;
        g_setSub = 0;
        g_setSearch.clear();
        q.clear();
    };

    if (narrow) {
        const char* done = "Done";
        float dw = std::max(84 * s, buttonW(done, true));
        settingsSearchBox(availW - dw - 10 * s);
        ImGui::SameLine(0, 10 * s);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14 * s, 7 * s));
        if (accentButton(done, ImVec2(dw, 0))) settingsBack();
        ImGui::PopStyleVar();
        ImGui::Dummy(ImVec2(0, 2 * s));
        // one row of page pills that scrolls sideways (the mouse wheel scrolls it too); the chosen page stays in view
        float rowH = ImGui::GetFrameHeight() + 10 * s;
        ImGui::BeginChild("##setpills", ImVec2(availW, rowH), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
        static int lastCat = -1;
        for (int c = 0; c < SC_COUNT; ++c) {
            if (c > 0) ImGui::SameLine(0, 8 * s);
            bool none = !q.empty() && pageHits(c, q) == 0;
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (none ? 0.38f : 1.f));
            if (choiceChip(kSetCats[c].name, q.empty() && g_setCat == c)) pick(c);
            ImGui::PopStyleVar();
            if (c == g_setCat && lastCat != g_setCat) ImGui::SetScrollHereX(0.5f);
        }
        lastCat = g_setCat;
        if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0.f)
            ImGui::SetScrollX(ImGui::GetScrollX() - ImGui::GetIO().MouseWheel * 60 * s);
        ImGui::EndChild();
        availY = ImGui::GetContentRegionAvail().y - 4 * s;
    } else {
        // ---- the side list (LiteDock): a 236px card with the badge, "Settings" and the version, search, the pages
        // under uppercase group headings, and Done at the bottom
        float sw = 236 * s;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10 * s, 16 * s));
        ImGui::BeginChild("##setside", ImVec2(sw, availY), ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar();
        // just the title: the app's mark, name and version already show once elsewhere in the window (the
        // sidebar has the mark and name; the version is on the Updates page)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8 * s);
        textColored(fBold, TEXT, "Settings");
        ImGui::Dummy(ImVec2(0, 4 * s));
        settingsSearchBox(-1);
        const char* done = "Done";
        float doneH = 40 * s;
        float pagesH = ImGui::GetContentRegionAvail().y - doneH - 12 * s;
        ImGui::BeginChild("##setpages", ImVec2(0, pagesH), 0, ImGuiWindowFlags_NoBackground);
        g_navFilled = true;
        int group = 0;
        for (int c = 0; c < SC_COUNT; ++c) {
            if (group < IM_ARRAYSIZE(kSetGroups) && kSetGroups[group].first == c) {
                groupHeading(kSetGroups[group].name, group == 0);
                ++group;
            }
            int hits = pageHits(c, q);
            // pages with no match fade back and stop taking clicks while the search is on
            bool none = !q.empty() && hits == 0;
            float dim = tw(ImGui::GetID(kSetCats[c].name), none ? 1.f : 0.f, fd(motion::kFast));
            ImGui::PushItemFlag(ImGuiItemFlags_Disabled, none);
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (1.f - 0.62f * dim));
            bool go = navItem(kSetCats[c].icon, kSetCats[c].name, q.empty() && g_setCat == c);
            ImGui::PopStyleVar();
            ImGui::PopItemFlag();
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            if (hits > 0) {  // how many settings on this page match
                char n[8];
                snprintf(n, sizeof n, "%d", hits);
                ImGui::PushFont(fSmall);
                ImVec2 ts = ImGui::CalcTextSize(n);
                ImVec2 c0(mx.x - 14 * s - ts.x / 2, (mn.y + mx.y) / 2);
                DL()->AddCircleFilled(c0, std::max(ts.x, ts.y) * 0.5f + 4 * s, C(ACCENT, 60), 16);
                textCentred(DL(), c0, C(TEXT), n);
                ImGui::PopFont();
            } else if (c == SC_UPDATES && updateReady && q.empty()) {  // a status dot: an update is ready
                statusDot(ImVec2(mx.x - 14 * s, (mn.y + mx.y) / 2), ACCENT, 4 * s);
            }
            if (go) pick(c);
        }
        g_navFilled = false;
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0, 2 * s));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 99 * s);
        if (accentButton(done, ImVec2(-1, doneH))) settingsBack();
        ImGui::PopStyleVar();
        ImGui::EndChild();
        // the side list's own surface: Liquid Glass (it keeps its backdrop blur), or #000 with a hairline in OLED
        {
            ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            float r = 16 * s;
            if (T.mode == theme::Oled) {
                pdl->AddRectFilled(a, b, C(0x000000), r);
                pdl->AddRect(a, b, C(T.hairline, T.hairlineAlpha), r, 0, std::max(1.f, s));
                if (T.glass == theme::Liquid) specularEdge(pdl, a, b, r, (int)(T.lgSpecTop * 255 * 0.6f));
            } else if (liquid()) {
                lg::Shape sh = lgShape(LG::Panel, r);
                liquidAt(pdl, a, b, sh);
                pdl->AddRect(a, b, C(T.hairline, T.hairlineAlpha), r, 0, std::max(1.f, s));
            } else {
                settingsCardPanel(pdl, a, b, CARD);
            }
        }
        ImGui::SameLine(0, 14 * s);
    }

    // ---- the page: its own scrolling column, at most 720px wide and centred (padding 26 / 30 / 30)
    ImGui::BeginChild("##setdetail", ImVec2(0, availY), 0, ImGuiWindowFlags_NoBackground);
    g_setDetailWin = ImGui::GetCurrentWindow();
    if (qChanged && !q.empty()) ImGui::SetScrollY(0);  // results start at the top
    float dw = ImGui::GetContentRegionAvail().x;
    float side = narrow ? 4 * s : 30 * s, edge = 8 * s;  // `edge`: room for the cards' shadows
    float colW = std::min(720 * s, dw - side * 2);
    float x0 = std::max(0.f, (dw - colW) * 0.5f);
    ImGui::SetCursorPos(ImVec2(x0 - edge, ImGui::GetCursorPosY() + (narrow ? 8 : 26) * s - edge));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(edge, edge));
    ImGui::BeginChild("##setcol", ImVec2(colW + edge * 2, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14 * s, 6 * s));  // pill buttons, 6px 14px
    ImVec2 colTop = ImGui::GetCursorScreenPos();
    auto pageHeader = [&](int c) {  // 22px title, the 13px grey lead line right under it
        textColored(fPage, TEXT, "%s", kSetCats[c].name);
        ImGui::Dummy(ImVec2(0, -4 * s));
        muted("%s", kSetCats[c].sub);
        ImGui::Dummy(ImVec2(0, 10 * s));
    };
    if (q.empty() && g_setSub == 1) {
        g_setQuery = nullptr;
        whatsNewPage();
    } else if (q.empty()) {
        g_setQuery = nullptr;
        pageHeader(g_setCat);
        settingsCategory(g_setCat, d);
        goodToKnow(g_setCat);
    } else {
        g_setQuery = &q;
        bool any = false;
        for (int c = 0; c < SC_COUNT; ++c) {
            if (pageHits(c, q) == 0) continue;
            any = true;
            ImGui::PushID(c);
            textColored(fSmall, MUTED, "%s", kSetCats[c].name);  // each matching page under its small grey title
            ImGui::Dummy(ImVec2(0, 2 * s));
            settingsCategory(c, d);
            ImGui::PopID();
            ImGui::Dummy(ImVec2(0, 6 * s));
        }
        if (any && g_setBest) textColored(fSmall, DIM, "Enter opens the most lit setting on its page.");
        g_setQuery = nullptr;
        if (!any) {
            ImGui::Dummy(ImVec2(0, 30 * s));
            ImGui::PushFont(fSemi);
            ImGui::TextWrapped("No settings match “%s”.", g_setSearch.c_str());
            ImGui::PopFont();
            muted("Try another word, like theme, tray, update or mouse.");
            ImGui::Dummy(ImVec2(0, 6 * s));
            if (button(I_CANCEL "  Clear search")) g_setSearch.clear();
        }
    }
    ImGui::Dummy(ImVec2(0, 30 * s - edge));
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGuiWindow* detail = ImGui::GetCurrentWindow();
    // "Saved": a small pill top-right for 1.4 s after a change (every change saves and applies at once)
    if (!sameSettings(before, app::cfg.s)) savedAt = GetTickCount64();
    {
        ULONGLONG age = savedAt ? GetTickCount64() - savedAt : 99999;
        if (age < 1400) {
            g_animating = true;
            float a = age < 1100 ? 1.f : 1.f - (age - 1100) / 300.f;
            if (!g_motion) a = 1.f;
            ImGui::PushFont(fSmall);
            const char* txt = I_CHECK " Saved";
            ImVec2 ts = ImGui::CalcTextSize(txt);
            ImVec2 sz = ts + ImVec2(22 * s, 8 * s);
            ImVec2 p(detail->Pos.x + detail->Size.x - sz.x - 22 * s, std::max(colTop.y, detail->Pos.y + 6 * s) + (narrow ? 0 : 4 * s));
            ImDrawList* odl = ImGui::GetWindowDrawList();
            odl->AddRectFilled(p, p + sz, C(T.mode == theme::Oled ? 0x000000 : 0x11141D, (int)(235 * a)), sz.y * 0.5f);
            odl->AddRectFilled(p, p + sz, C(GREEN, (int)(36 * a)), sz.y * 0.5f);
            odl->AddRect(p, p + sz, C(GREEN, (int)(150 * a)), sz.y * 0.5f, 0, std::max(1.f, s));
            textCentred(odl, p + sz * 0.5f, C(GREEN, (int)(255 * a)), txt);
            ImGui::PopFont();
        }
    }
    ImGui::EndChild();
    g_rowId = nullptr;
    g_setDetailWin = nullptr;
    // switching page, into / out of a search, or into / out of a page inside a page
    viewMotion(detail, "setcat", q.empty() ? g_setCat + g_setSub * 100 : -1);

    // Esc: clears the search first, then leaves a page inside a page, then goes back to where Settings was opened from
    if (!g_escUsed && !g_capture.type && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        if (!g_setSearch.empty()) g_setSearch.clear();
        else if (g_setSub) g_setSub = 0;
        else settingsBack();
    }
    g_setUi = false;
}

// ---------------------------------------------------------------- what's new
static const char* kChangelog =
#include "changelog.inc"
    ;

static std::string stripBold(std::string t) {
    for (size_t p; (p = t.find("**")) != std::string::npos;) t.erase(p, 2);
    return t;
}

// Settings > Updates > What's new: a page inside the Settings page (never a pop-up), with a back arrow
static void whatsNewPage() {
    if (button(I_BACK "  Updates")) {  // (Esc also goes back: pageSettings)
        g_setSub = 0;
        return;
    }
    ImGui::Dummy(ImVec2(0, 4 * s));
    ImGui::PushFont(fHead);
    ImGui::TextUnformatted("What's new");
    ImGui::PopFont();
    muted("The changes in each version, newest first.");
    ImGui::Dummy(ImVec2(0, 8 * s));
    // the changelog is split into lines once, not on every frame the page is open
    static std::vector<std::string> lines;
    if (lines.empty()) {
        std::string all = kChangelog;
        size_t pos = 0;
        while (pos < all.size()) {
            size_t e = all.find('\n', pos);
            if (e == std::string::npos) e = all.size();
            std::string line = all.substr(pos, e - pos);
            pos = e + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("## ", 0) == 0) lines.push_back(line);
            else if (line.rfind("- ", 0) == 0) lines.push_back(stripBold(line));
        }
    }
    // one glass card per version, newest first
    int versions = 0;
    bool open = false;
    for (const std::string& line : lines) {
        if (line.rfind("## ", 0) == 0) {
            if (open) {
                endCard();
                ImGui::Dummy(ImVec2(0, 6 * s));
            }
            ++versions;
            char cid[24];
            snprintf(cid, sizeof cid, "##ver%d", versions);  // (an ID pushed around BeginChild would end up inside it)
            beginCard(cid, ImVec2(-1, 0));
            open = true;
            std::string v = "Plume " + line.substr(3);
            textColored(fSemi, versions == 1 ? TEXT : TEXT_SOFT, "%s", v.c_str());
            ImGui::Dummy(ImVec2(0, 2 * s));
        } else if (open && line.rfind("- ", 0) == 0) {
            ImVec2 p = ImGui::GetCursorScreenPos();
            DL()->AddCircleFilled(p + ImVec2(6 * s, ImGui::GetFontSize() * 0.55f), 2 * s, C(versions == 1 ? MUTED : DIM), 10);
            ImGui::SetCursorScreenPos(p + ImVec2(18 * s, 0));
            ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 4 * s);
            ImGui::PushStyleColor(ImGuiCol_Text, V(versions == 1 ? TEXT : TEXT_NAV));
            ImGui::TextWrapped("%s", line.c_str() + 2);
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
        }
    }
    if (open) endCard();
    ImGui::Dummy(ImVec2(0, 8 * s));
    if (button(I_OPEN_EXT "  All releases on GitHub"))
        ShellExecuteW(nullptr, L"open", L"https://github.com/" PLUME_REPO_W L"/releases", nullptr, nullptr, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------- window chrome
static float g_capH = 52;  // top of the page content; above it the header strip is a drag area
static constexpr float kSidebarW = 212;  // navigation sidebar width (unscaled)

// a small pill at the top of the window for a moment after the zoom changes ("Zoom 110%")
static void zoomToast() {
    if (g_zoomToastAt < 0) return;
    double age = ImGui::GetTime() - g_zoomToastAt;
    if (age > 1.3) {
        g_zoomToastAt = -1;
        return;
    }
    g_animating = true;
    float a = !g_motion ? 1.f : age < 0.12 ? (float)(age / 0.12) : age > 1.0 ? (float)(1.0 - (age - 1.0) / 0.3) : 1.f;
    char txt[32];
    snprintf(txt, sizeof txt, "Zoom %d%%", g_zoom);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImGui::PushFont(fSemi);
    ImVec2 ts = ImGui::CalcTextSize(txt), sz = ts + ImVec2(28 * s, 12 * s);
    ImVec2 p(std::round(vp->Pos.x + (vp->Size.x - sz.x) * 0.5f), vp->Pos.y + 12 * s);
    dl->AddRectFilled(p, p + sz, C(T.mode == theme::Oled ? 0x000000 : POPUP, (int)(240 * a)), sz.y * 0.5f);
    dl->AddRect(p, p + sz, C(T.hairline, (int)(std::min(255, T.hairlineAlpha + 30) * a)), sz.y * 0.5f, 0, std::max(1.f, s));
    textCentred(dl, p + sz * 0.5f, C(TEXT, (int)(255 * a)), txt);
    ImGui::PopFont();
}

static void windowButtons() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    float bw = 46 * s, bh = 34 * s;
    ImVec2 p(vp->Pos.x + vp->Size.x - bw * 2, vp->Pos.y);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const char* ic[2] = {I_MIN, I_CLOSE};
    for (int i = 0; i < 2; ++i) {
        ImVec2 a = p + ImVec2(bw * i, 0);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        bool pressed = ImGui::InvisibleButton("##wb", ImVec2(bw, bh));
        bool hov = ImGui::IsItemHovered();
        float hv = tw(ImGui::GetID("##wbhv"), hov ? 1.f : 0.f, fd(motion::kFast));
        ImGui::PopID();
        // the top bar follows the glass style: with Liquid Glass, minimise lights up as a small glass pill; Frosted
        // and Solid use a flat fill; close is Windows' red in every style
        if (hv > 0.f) {
            if (i == 0 && liquid()) {
                lg::Shape sh = lgShape(LG::Pill, 8 * s);
                sh.tintA += T.ctlHoverAlpha / 255.f;
                lgPointer(sh, hv);
                liquidAt(dl, a + ImVec2(5 * s, 4 * s), a + ImVec2(bw - 5 * s, bh - 4 * s), sh, hv);
            } else {
                dl->AddRectFilled(a, a + ImVec2(bw, bh), i == 1 ? C(0xC42B1C, (int)(255 * hv)) : C(HOVER_OVL, (int)((HOVER_A + 8) * hv)));
            }
        }
        ImGui::PushFont(fSmall);
        ImVec2 ts = ImGui::CalcTextSize(ic[i]);
        dl->AddText(a + (ImVec2(bw, bh) - ts) / 2 - ImVec2(0, 2 * s), C(hov ? (i == 1 ? 0xFFFFFF : TEXT) : MUTED), ic[i]);
        ImGui::PopFont();
        if (pressed) {
            if (i == 0) ShowWindow(g_hwnd, SW_MINIMIZE);
            else g_running = false;
        }
    }
}

// A soft round glow: `a` (0..255) at the centre fading smoothly to nothing at radius `r`. One static mesh, no animation.
static void radialGlow(ImDrawList* dl, ImVec2 c, float r, uint32_t rgb, int a) {
    if (a <= 0 || r <= 1) return;
    if (liquid()) {  // the GPU pass draws it dithered, so a glow this faint shows no 8-bit bands
        lg::Shape sh;
        sh.glow = true, sh.tint = rgb, sh.tintA = a / 255.f;
        liquidAt(dl, c - ImVec2(r, r), c + ImVec2(r, r), sh);
        return;
    }
    const int seg = 96, nr = 12;  // fine rings with a smooth (gaussian-like) falloff, so the faint glow has no visible bands
    ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(seg * 3 + seg * 6 * (nr - 1), 1 + seg * nr);
    ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(c, uv, C(rgb, a));
    for (int k = 1; k <= nr; ++k) {
        float f = (float)k / nr, fa = k == nr ? 0.f : std::exp(-3.2f * f * f) * (1.f - f * f);
        for (int i = 0; i < seg; ++i) {
            float ang = i * 2.f * IM_PI / seg;
            dl->PrimWriteVtx(c + ImVec2(std::cos(ang), std::sin(ang)) * (r * f), uv, C(rgb, (int)(a * fa + 0.5f)));
        }
    }
    auto ring = [&](int k, int i) { return (ImDrawIdx)(base + 1 + (k - 1) * seg + (i % seg)); };
    for (int i = 0; i < seg; ++i) {  // centre fan
        dl->PrimWriteIdx(base);
        dl->PrimWriteIdx(ring(1, i));
        dl->PrimWriteIdx(ring(1, i + 1));
    }
    for (int k = 1; k < nr; ++k)  // bands between rings
        for (int i = 0; i < seg; ++i) {
            dl->PrimWriteIdx(ring(k, i)), dl->PrimWriteIdx(ring(k + 1, i)), dl->PrimWriteIdx(ring(k + 1, i + 1));
            dl->PrimWriteIdx(ring(k, i)), dl->PrimWriteIdx(ring(k + 1, i + 1)), dl->PrimWriteIdx(ring(k, i + 1));
        }
}

static void drawFrame() {
    lg::beginFrame();  // this frame's Liquid Glass shapes (drawn when ImGui renders, after this function)
    // motion bookkeeping: frame counter, stagger order, and instant layout while the window is being resized
    ++g_frameNo;
    g_revealIdx = 0;
    {
        static ImVec2 lastSize;
        ImVec2 vs = ImGui::GetMainViewport()->Size;
        g_layoutSnap = (lastSize.x > 0 && (vs.x != lastSize.x || vs.y != lastSize.y)) || g_zoomSnap;
        g_zoomSnap = false;
        lastSize = vs;
        if (g_frameNo % 120 == 0) g_tw.gc(g_frameNo, 240);  // forget widgets that are no longer drawn
    }
    DeviceStatus d;
    {
        std::lock_guard<std::mutex> lk(app::devMx);
        d = app::dev;
        g_kbStatus = app::keyboards;
        g_wheelStatus = app::wheels;
    }
    if (g_page != P_SETTINGS) g_beforeSettings = g_page;  // where Settings' Done button goes back to
    // every way into Settings lands on this window's Settings page: the tray menu, Ctrl+comma, and "What's new"
    // after an update (Settings > Updates > What's new); nothing about settings opens a window of its own
    {
        int want = app::openSettings.exchange(-1);
        if (want >= 0) {
            g_page = P_SETTINGS, g_setCat = std::clamp(want, 0, SC_COUNT - 1), g_setSub = 0, g_setSearch.clear();
            g_capture = {};
        }
        if (app::showWhatsNew.exchange(false)) {
            g_page = P_SETTINGS, g_setCat = SC_UPDATES, g_setSub = 1, g_setSearch.clear();
            g_capture = {};
        }
        if (!g_capture.type && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Comma, ImGuiInputFlags_RouteGlobal)) {
            g_page = P_SETTINGS, g_setSub = 0;
            g_capture = {};
        }
        // zoom: Ctrl + plus / minus, Ctrl + 0 for 100% (Ctrl + mouse wheel is in wndProc)
        if (!g_capture.type) {
            auto key = [](ImGuiKey k) { return ImGui::Shortcut(ImGuiMod_Ctrl | k, ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_Repeat); };
            if (key(ImGuiKey_Equal) || key(ImGuiKey_KeypadAdd)) zoomBy(+kZoomStep);
            if (key(ImGuiKey_Minus) || key(ImGuiKey_KeypadSubtract)) zoomBy(-kZoomStep);
            if (key(ImGuiKey_0) || key(ImGuiKey_Keypad0)) zoomTo(100);
        }
    }
    wheels::setTesting(g_page == P_WHEEL || g_page == P_WBUTTONS || g_page == P_WTEST);
    hooks::suspendHotkeys(g_capture.type != 0);  // let Plume capture e.g. F8 while you choose a key
    // Follow what's happening: a game profile turning on, a different mouse, the DPI button
    if (app::activeProfileId != g_lastActive) {
        g_lastActive = app::activeProfileId;
        g_editId = g_lastActive;
        g_selProfile = g_lastActive;
        g_capture = {};
        g_lastStage = -1;
    }
    if (app::mouseKey != g_lastMouseKey) {
        g_lastMouseKey = app::mouseKey;
        g_editMouse = app::mouseKey;
        g_lastStage = -1;
    }
    // the mouse being edited was forgotten or merged into another entry: edit a mouse that still exists, so its
    // settings aren't quietly created again under the old name
    if (!g_editMouse.empty() && !app::cfg.models.empty() && !app::cfg.model(g_editMouse)) {
        g_editMouse = app::cfg.model(app::mouseKey) ? app::mouseKey : app::cfg.models[0].key;
        g_lastStage = -1;
    }
    if (app::currentStage != g_lastStage) {
        g_lastStage = app::currentStage;
        if (Profile* p = app::profileById(g_editId))
            if (editingLive(*p)) g_selStage = std::clamp(g_lastStage, 0, (int)editSettings(*p).stages.size() - 1);
    }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    float sbW = kSidebarW * s;
    ImDrawList* dl = DL();
    // the canvas: a quiet vertical shade from the top of the window down (Dark); OLED's top and bottom are both black
    if (T.bgTop != T.bg) dl->AddRectFilledMultiColor(vp->Pos, vp->Pos + vp->Size, C(T.bgTop), C(T.bgTop), C(BG), C(BG));
    // ambient light: a few static, very faint accent glows behind where the floating glass sits, so the glass has
    // colour and luminance underneath to refract (on OLED everything else stays #000000). Never animated.
    if (T.ambientAlpha > 0 && T.mode != theme::Oled) {  // OLED: no lit canvas, only thin halos at glass edges
        ImVec2 o = vp->Pos, sz = vp->Size;
        float cw = sz.x - sbW;
        // a few soft pools of the accent and two neighbouring hues, placed so card and panel edges cross their
        // gradients (that is what the glass rims visibly bend)
        float big = std::max(cw, sz.y);
        uint32_t L = T.ambient;
        radialGlow(dl, o + ImVec2(sbW + cw * 0.18f, sz.y * 0.16f), big * 0.42f, L, T.ambientAlpha);
        radialGlow(dl, o + ImVec2(sbW + cw * 0.78f, sz.y * 0.42f), big * 0.36f, theme::rotateHue(L, 38.f), T.ambientAlpha * 4 / 5);
        radialGlow(dl, o + ImVec2(sbW * 0.70f, sz.y * 0.86f), sz.y * 0.40f, theme::rotateHue(L, -42.f), T.ambientAlpha * 4 / 5);
        radialGlow(dl, o + ImVec2(sbW + cw * 0.46f, sz.y * 1.02f), big * 0.30f, L, T.ambientAlpha * 3 / 5);
    }
    // navigation: a recessed column with a 1px hairline edge (Liquid Glass: a smoked glass column whose right edge
    // bends the glow behind it; its other edges sit outside the window)
    if (liquid()) {
        lg::Shape sh = lgShape(LG::Panel, 0);
        sh.tintA = std::min(0.92f, sh.tintA + 0.10f);  // the navigation stays a little calmer than the cards
        float m = 64 * s;
        if (T.mode == theme::Oled && T.ambientAlpha > 0) {  // its right edge gets the same thin halo
            lg::Shape h;
            h.halo = true, h.radius = 0, h.tint = T.ambient, h.tintA = T.ambientAlpha / 255.f;
            h.haloOut = 12 * s, h.haloIn = 7 * s;
            liquidAt(dl, vp->Pos - ImVec2(m, m), vp->Pos + ImVec2(sbW, vp->Size.y + m), h);
        }
        liquidAt(dl, vp->Pos - ImVec2(m, m), vp->Pos + ImVec2(sbW, vp->Size.y + m), sh);
    } else {
        dl->AddRectFilled(vp->Pos, vp->Pos + ImVec2(sbW, vp->Size.y), C(SIDEBAR, T.sidebarAlpha));
    }
    dl->AddLine(vp->Pos + ImVec2(sbW - 0.5f, 0), vp->Pos + ImVec2(sbW - 0.5f, vp->Size.y), C(T.tint, T.sideEdgeAlpha), std::max(1.f, s));

    sidebar(d, sbW, vp->Size.y);

    float pad = 32 * s;
    ImGui::SetCursorPos(ImVec2(sbW + pad, g_capH * s));
    ImGui::BeginChild("##content", ImVec2(vp->Size.x - sbW - pad * 2 + 10 * s, vp->Size.y - g_capH * s - 20 * s), 0,
                      ImGuiWindowFlags_NoBackground);
    ImGuiWindow* contentWin = ImGui::GetCurrentWindow();
    ImGui::PushFont(fBody);
    if (configUnreadable) {  // rare: config.json stayed locked at start, so nothing is saved (see loadConfig)
        ImGui::PushTextWrapPos(0);
        textColored(fSemi, DANGER_TEXT, I_INFO "  Plume couldn't open your settings file, so it's running on defaults and won't "
                                        "save changes. Your saved settings are untouched: close Plume and open it again to load them.");
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4 * s));
    }
    switch (g_page) {
        case P_HOME: pageHome(d); break;
        case P_DPI: pageDpi(d); break;
        case P_BUTTONS: pageButtons(d); break;
        case P_MLIGHT: pageMouseLight(d); break;
        case P_KKEYS: pageKbKeys(); break;
        case P_KLIGHT: pageKbLight(); break;
        case P_KSET: pageKbSettings(); break;
        case P_WHEEL: pageWheel(); break;
        case P_WBUTTONS: pageWheelButtons(); break;
        case P_WTEST: pageWheelTest(); break;
        case P_MACROS: pageMacros(); break;
        case P_PROFILES: pageProfiles(); break;
        case P_SETTINGS: pageSettings(d); break;
    }
    ImGui::PopFont();
    ImGui::EndChild();
    viewMotion(contentWin, "page", g_page);  // the new page rises and fades in
    windowButtons();
    zoomToast();
    ImGui::End();
    overlayMotion();  // dialogs, dropdowns, popovers and tooltips: entrances, and exits after they close
}

// ---------------------------------------------------------------- Win32
static COLORREF ref(uint32_t c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); }

// Native window chrome follows the theme and the glass style (the shared Settings spec's title-bar values). Plume
// draws its own top bar (the canvas, with its own minimise and close buttons), so Windows' parts are the frame: dark
// mode for it, and on Windows 11 the caption colour, border colour and caption text (the caption shows in Alt+Space
// menus and the taskbar preview; the border all round the window). OLED: all black, text dimmed, so no grey line
// or strip shows at the top. Dark: Liquid Glass #0b0d14 with the accent mixed 42% into the border; Frosted #0d1017 /
// #1d212b; Solid (also Windows' transparency effects off) #11141d / #222631. DwmSetWindowAttribute is looked up
// at run time, and Windows 10 simply turns down the attributes it doesn't know.
static void applyWindowTheme() {
    if (!g_hwnd) return;
    using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static SetAttr set = [] {
        HMODULE m = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m ? (SetAttr)(void*)GetProcAddress(m, "DwmSetWindowAttribute") : nullptr;
    }();
    if (!set) return;
    BOOL dark = TRUE;
    if (FAILED(set(g_hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark))))
        set(g_hwnd, 19 /*the same, Windows 10 1809-1909*/, &dark, sizeof(dark));
    uint32_t caption, border, text;
    if (T.mode == theme::Oled) {
        caption = 0x000000, border = 0x000000, text = 0x9AA1AD;
    } else if (T.glass == theme::Liquid) {
        caption = 0x0B0D14, border = lerpCol(caption, T.accent, 0.42f), text = T.text;
    } else if (T.glass == theme::Frosted) {
        caption = 0x0D1017, border = 0x1D212B, text = T.text;
    } else {
        caption = 0x11141D, border = 0x222631, text = T.text;
    }
    COLORREF cc = ref(caption), bc = ref(border), tc = ref(text);
    set(g_hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &cc, sizeof(cc));
    set(g_hwnd, 34 /*DWMWA_BORDER_COLOR*/, &bc, sizeof(bc));
    set(g_hwnd, 36 /*DWMWA_TEXT_COLOR*/, &tc, sizeof(tc));
}

// The theme or accent changed: cross-fade the tokens and ImGui's style colours from what is on screen to the new
// palette over a short "standard" transition (instant with reduced motion, and on the very first frame). Only
// colours change, so nothing moves or reflows. Returns true while a frame should be drawn for it.
static theme::Palette g_palFrom, g_palTo;
static ULONGLONG g_palStart = 0;
static bool g_palFading = false, g_palReady = false;
static bool syncTheme() {
    uint32_t gen = theme::generation();
    if (gen != g_themeGen) {
        g_themeGen = gen;
        g_palTo = theme::current();
        if (g_palReady && g_motion && g_running) {
            g_palFrom = T;  // whatever is on screen right now, also mid-fade
            g_palStart = GetTickCount64();
            g_palFading = true;
        } else {
            g_palFading = false;
            loadTheme(g_palTo);
            applyStyle();
            applyWindowTheme();
            g_palReady = true;
            return true;
        }
    }
    if (!g_palFading) return false;
    float t = std::min(1.f, (GetTickCount64() - g_palStart) / 1000.f / motion::kStandard);
    loadTheme(theme::blend(g_palFrom, g_palTo, motion::ease(Ease::Out, t)));
    applyStyle();
    if (t >= 1.f) {
        g_palFading = false;
        applyWindowTheme();
    }
    return true;
}

static int refineVk(int vk, LPARAM lp) {
    int sc = (lp >> 16) & 0xFF;
    bool ext = (lp >> 24) & 1;
    if (vk == VK_SHIFT) return (int)MapVirtualKeyW(sc, 3 /*MAPVK_VSC_TO_VK_EX*/);
    if (vk == VK_CONTROL) return ext ? VK_RCONTROL : VK_LCONTROL;
    if (vk == VK_MENU) return ext ? VK_RMENU : VK_LMENU;
    return vk;
}

static bool g_msgSeen = false;  // a message reached the window (sent ones never pass through the loop's PeekMessage)
static LRESULT WINAPI wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg != 0x0118) g_msgSeen = true;  // (WM_SYSTIMER, the caret blink, changes nothing on screen)
    // while recording a macro, keys go to the recorder only (so Space/Enter can't click buttons here)
    if (hooks::isRecording() && (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP ||
                                 msg == WM_CHAR || msg == WM_SYSCHAR))
        return 0;
    if (g_capture.type) {
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            if (wp == VK_ESCAPE) g_capture = {};
            else g_capturedVk = refineVk((int)wp, lp);
            return 0;
        }
        if (msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR || msg == WM_SYSCHAR) return 0;
    }
    // Ctrl + mouse wheel zooms the whole window (and never scrolls it)
    if (msg == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL)) {
        static int acc = 0;
        acc += GET_WHEEL_DELTA_WPARAM(wp);
        while (acc >= WHEEL_DELTA) acc -= WHEEL_DELTA, zoomBy(+1);
        while (acc <= -WHEEL_DELTA) acc += WHEEL_DELTA, zoomBy(-1);
        return 0;
    }
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(h, msg, wp, lp)) return TRUE;
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp) {
                if (IsZoomed(h)) {
                    auto* p = (NCCALCSIZE_PARAMS*)lp;
                    UINT dpi = GetDpiForWindow(h);
                    int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    p->rgrc[0].left += fx;
                    p->rgrc[0].right -= fx;
                    p->rgrc[0].top += fy;
                    p->rgrc[0].bottom -= fy;
                }
                return 0;
            }
            break;
        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(h, &pt);
            RECT rc;
            GetClientRect(h, &rc);
            int b = (int)(6 * s);
            if (!IsZoomed(h)) {
                bool l = pt.x < b, r = pt.x >= rc.right - b, t = pt.y < b, bo = pt.y >= rc.bottom - b;
                if (t && l) return HTTOPLEFT;
                if (t && r) return HTTOPRIGHT;
                if (bo && l) return HTBOTTOMLEFT;
                if (bo && r) return HTBOTTOMRIGHT;
                if (l) return HTLEFT;
                if (r) return HTRIGHT;
                if (t) return HTTOP;
                if (bo) return HTBOTTOM;
            }
            int sbW = (int)(kSidebarW * s);
            bool inTop = pt.y < (int)(g_capH * s) && pt.x < rc.right - (int)(92 * s);
            bool inLogo = pt.x < sbW && pt.y < (int)(80 * s);
            if (inTop && !(pt.x < sbW && pt.y >= (int)(80 * s))) return HTCAPTION;
            if (inLogo) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_NCACTIVATE: return DefWindowProcW(h, msg, wp, -1);
        case WM_ERASEBKGND: {  // before the first DirectX frame: paint the theme's background, never a stale colour
            RECT rc;
            GetClientRect(h, &rc);
            HBRUSH b = CreateSolidBrush(ref(BG));
            FillRect((HDC)wp, &rc, b);
            DeleteObject(b);
            return 1;
        }
        case WM_SETTINGCHANGE:
            if (wp == SPI_SETCLIENTAREAANIMATION) g_motion = theme::motionEnabled();  // "Show animations" toggled
            // "Transparency effects" or high contrast may have switched: Solid surfaces follow Windows' choice
            // (one registry read; the palette is only rebuilt when it actually changed)
            theme::refreshSystem();
            break;
        case WM_GETMINMAXINFO: {  // the smallest window grows with the zoom, but never past the screen
            auto* mm = (MINMAXINFO*)lp;
            POINT mn = minWindowSize(h);
            mm->ptMinTrackSize.x = mn.x;
            mm->ptMinTrackSize.y = mn.y;
            return 0;
        }
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) return 0;
            g_resizeW = LOWORD(lp);
            g_resizeH = HIWORD(lp);
            return 0;
        case WM_DPICHANGED: {
            g_dpiS = HIWORD(wp) / 96.f;
            s = g_dpiS * g_zoom / 100.f;
            g_rebuildFonts = true;
            auto* r = (RECT*)lp;
            SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wp & 0xFFF0) == SC_KEYMENU) return 0;
            break;
        case WM_CLOSE: g_running = false; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// What the idle refresh would show: if none of it changed since the last look, no frame is drawn. Covers the
// mouse, keyboards and wheels (connection, battery, DPI, rate), the updater, the active profile and DPI stage, which
// macros are running and macro recording.
static uint64_t g_idleSig = 0;
static uint64_t idleSignature() {
    uint64_t h = 1469598103934665603ull;
    auto mixIn = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    auto mixStr = [&](const std::string& t) { for (unsigned char c : t) mixIn(c); mixIn(0xFF); };
    {
        std::lock_guard<std::mutex> lk(app::devMx);
        const DeviceStatus& d = app::dev;
        mixIn(d.state), mixStr(d.name), mixStr(d.via), mixIn((uint64_t)(int64_t)d.battery), mixIn(d.charging);
        mixIn(d.currentDpi), mixIn(d.currentHz), mixIn(d.hostMode), mixIn(d.hasDpi), mixIn(d.hasRate);
        for (const KeyboardStatus& k : app::keyboards)
            mixStr(k.key), mixIn(k.connected), mixIn((uint64_t)(int64_t)k.battery), mixIn(k.charging), mixIn(k.lightingOwned);
        for (const WheelStatus& w : app::wheels) mixStr(w.key), mixIn(w.connected), mixIn(w.compat), mixIn(w.needsDriver), mixStr(w.note);
    }
    updater::Status us = updater::status();
    mixIn((int)us.state), mixIn(us.progress), mixStr(us.latest), mixStr(us.error);
    mixIn(app::activeProfileId), mixIn(app::currentStage), mixIn(hooks::isRecording());
    {
        std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
        for (const Macro& m : app::cfg.macros) mixIn(actions::macroRunning(m.id)), mixIn(hooks::hotkeyTaken(m.id));
        mixIn(app::cfg.profiles.size()), mixIn(app::cfg.macros.size()), mixStr(app::mouseKey);
        mixIn(app::cfg.models.size()), mixIn(app::cfg.keyboards.size()), mixIn(app::cfg.wheels.size());
    }
    if (g_page == P_WTEST) mixIn(GetTickCount64());  // the wheel test page shows live input
    return h;
}

#ifdef PLUME_STRESS
#include "stress.inc"
#endif

void run() {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style = CS_CLASSDC;
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
        wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;  // WM_ERASEBKGND paints the theme background
        wc.lpszClassName = L"PlumeMainWnd";
        RegisterClassExW(&wc);
        registered = true;
    }
    // theme first: the window's very first paint already uses it (no flash of the wrong theme)
    g_themeGen = theme::generation();
    g_palFading = false;
    loadTheme(theme::current());
    g_palReady = true;  // the window opens in this palette, so the first switch can fade from it
    // size for the monitor the cursor is on
    POINT cur;
    GetCursorPos(&cur);
    HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    s = 1.f;
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"PlumeMainWnd", L"Plume",
                             WS_OVERLAPPEDWINDOW,
                             mi.rcWork.left + 100, mi.rcWork.top + 100, 1000, 700, nullptr, nullptr, inst, nullptr);
    if (!g_hwnd) return;
    g_dpiS = GetDpiForWindow(g_hwnd) / 96.f;
    g_zoom = zoomNearest(std::clamp(app::cfg.s.zoom, kZoomMin, kZoomMax));
    g_zoomWant = 0;
    s = g_dpiS * g_zoom / 100.f;
    int W = (int)(1100 * s), H = (int)(740 * s);
    W = std::min<int>(W, mi.rcWork.right - mi.rcWork.left - 40);
    H = std::min<int>(H, mi.rcWork.bottom - mi.rcWork.top - 40);
    SetWindowPos(g_hwnd, nullptr, (mi.rcWork.left + mi.rcWork.right - W) / 2, (mi.rcWork.top + mi.rcWork.bottom - H) / 2, W, H,
                 SWP_NOZORDER | SWP_FRAMECHANGED);
    MARGINS mg{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(g_hwnd, &mg);
    applyWindowTheme();
    int corner = 2;  // DWMWCP_ROUND (Windows 11)
    DwmSetWindowAttribute(g_hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof(corner));

    if (!createDevice(g_hwnd)) {
        destroyDevice();
        DestroyWindow(g_hwnd);
        g_hwnd = nullptr;
        MessageBoxW(nullptr, L"Plume couldn't start DirectX 11 to draw its window.\nYour mouse settings keep working in the tray.",
                    L"Plume", MB_ICONWARNING);
        return;
    }
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    motionReset();  // the new context starts its clock at zero
    g_navPill.clear();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;  // Tab / arrows / Space / Enter / Escape work everywhere
    g_motion = theme::motionEnabled();
    buildFonts();
    applyStyle();
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    g_dxReady = true;

    {
        std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
        g_editId = app::activeProfileId;
        g_selProfile = g_editId;
        g_editMouse = app::mouseKey;
        g_lastActive = g_editId;
        g_lastMouseKey = app::mouseKey;
        g_lastStage = app::currentStage;
        Profile* p = app::profileById(g_editId);
        g_selStage = p ? std::clamp(app::currentStage.load(), 0, (int)editSettings(*p).stages.size() - 1) : 0;
    }
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    SetForegroundWindow(g_hwnd);

    g_running = true;
    int framesLeft = 3;
    while (g_running) {
        if (WaitForSingleObject(app::quitEvent, 0) == WAIT_OBJECT_0) break;
        if (framesLeft <= 0) {
            HANDLE hs[2] = {app::showEvent, app::quitEvent};
            DWORD timeout = IsIconic(g_hwnd) ? INFINITE : (hooks::isRecording() ? 100 : 500);
            DWORD w = MsgWaitForMultipleObjects(2, hs, FALSE, timeout, QS_ALLINPUT);
            if (w == WAIT_OBJECT_0) {
                if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
                SetForegroundWindow(g_hwnd);
            } else if (w == WAIT_OBJECT_0 + 1) {
                break;
            }
            // the idle refresh (battery, DPI, connection state) needs one frame, but only when something it shows
            // has changed; input and wake-ups get two
            if (w == WAIT_TIMEOUT) {
                uint64_t sig = idleSignature();
                // while a text box is in use its cursor blinks: one frame per half-second wake-up keeps it blinking
                // (ImGui shows it 0.8 s of every 1.2 s) without drawing ten frames a second
                framesLeft = sig != g_idleSig || io.WantTextInput ? 1 : 0;
                g_idleSig = sig;
                if (!framesLeft) continue;
            } else {
                framesLeft = w == WAIT_OBJECT_0 ? 2 : 0;  // a message: the loop below decides whether it needs a frame
            }
#ifdef PLUME_STRESS
            stress::noteWake(w == WAIT_TIMEOUT ? 0 : w == WAIT_OBJECT_0 ? 1 : 2);
#endif
        }
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message != 0x0118) framesLeft = 3;  // (WM_SYSTIMER, the caret blink: nothing to draw)
#ifdef PLUME_STRESS
            stress::noteMsg(msg.message);
#endif
        }
        if (g_msgSeen) {  // e.g. WM_SIZE, WM_DPICHANGED and WM_SETTINGCHANGE arrive as sent messages
            g_msgSeen = false;
            framesLeft = std::max(framesLeft, 3);
        }
        if (framesLeft <= 0 && !g_zoomWant && !g_rebuildFonts) {  // woken by a message that changes nothing on screen
            if (!g_running) break;
            continue;
        }
        if (!g_running) break;
        if (IsIconic(g_hwnd)) {
            framesLeft = 0;
            continue;
        }
        if (!g_dxReady && !recreateDevice()) {  // device lost and not back yet: try again in a moment
            framesLeft = 0;
            continue;
        }
        if (g_resizeW && g_resizeH) {
            cleanupRT();
            HRESULT rr = g_sc->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0);
            g_resizeW = g_resizeH = 0;
            if (rr == DXGI_ERROR_DEVICE_REMOVED || rr == DXGI_ERROR_DEVICE_RESET) {
                if (!recreateDevice()) framesLeft = 0;
                continue;
            }
            createRT();
        }
#ifdef PLUME_STRESS
        stress::betweenFrames();
#endif
        if (g_zoomWant) applyZoom();  // between frames, so no frame mixes two sizes
        if (g_rebuildFonts) {
            g_rebuildFonts = false;
            // a fading-out popup's last frame refers to the old font texture, which is about to be freed
            g_ghosts.clear();
            ImGui_ImplDX11_InvalidateDeviceObjects();
            buildFonts();
            applyStyle();
        }
        if (syncTheme()) framesLeft = std::max(framesLeft, 2);
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        g_animating = false;
        {
            std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
#ifdef PLUME_STRESS
            stress::frameStep();
#endif
            drawFrame();
            if (g_dirty) {
                g_dirty = false;
                app::publishBindings();
                app::markDirty();
                kbd::post(0);
                wheels::post(0);
                if (g_page == P_MLIGHT) devmgr::post(devmgr::Cmd::Apply, 0);
            }
        }
        ImGui::Render();
        const float clear[4] = {((BG >> 16) & 255) / 255.f, ((BG >> 8) & 255) / 255.f, (BG & 255) / 255.f, 1.f};
        if (!g_rtv) {  // no back buffer view (a resize failed): try to get one, skip this frame
            createRT();
            framesLeft = 0;  // waits for the next message or half a second, so a failure can't spin
            continue;
        }
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        HRESULT pr = g_sc->Present(1, 0);
        if (pr == DXGI_ERROR_DEVICE_REMOVED || pr == DXGI_ERROR_DEVICE_RESET) {
            if (!recreateDevice()) framesLeft = 0;  // retried on the next pass of the loop
            else framesLeft = 2;
            continue;
        }
        --framesLeft;
        if (ImGui::IsAnyItemActive() || g_capture.type || g_animating) framesLeft = std::max(framesLeft, 1);
        // ImGui hands queued input over one change per frame (a fast Ctrl+0 is four changes): keep drawing until it
        // has all of it, or a quick shortcut would wait for the next wake-up
        if (GImGui->InputEventsQueue.Size > 0) framesLeft = std::max(framesLeft, 1);
#ifdef PLUME_STRESS
        stress::noteFrame(g_animating, ImGui::IsAnyItemActive());
#endif
    }

    if (hooks::isRecording()) hooks::stopRecording();
    g_capture = {};
    if (g_dxReady) ImGui_ImplDX11_Shutdown();
    g_dxReady = false;
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    destroyDevice();
    DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    // drain WM_DESTROY etc.
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
}

}  // namespace ui
