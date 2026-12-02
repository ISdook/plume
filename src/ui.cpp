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
#include <d3d11.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <set>
#include <cmath>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace ui {

// ---------------------------------------------------------------- palette
static ImU32 C(uint32_t rgb, int a = 255) { return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, a); }
static ImVec4 V(uint32_t rgb, float a = 1.f) { return ImGui::ColorConvertU32ToFloat4(C(rgb, (int)(a * 255))); }
// Theme tokens (theme.h). Filled by loadTheme() from the current palette; switching the theme only
// changes these values and ImGui's style colours, so the next frame simply draws with the new ones.
static theme::Palette T;
static uint32_t g_themeGen = 0;
static uint32_t BG, SIDEBAR, CARD, CARD_HI, BORDER, FRAME, TEXT, MUTED, DIM, GREEN, AMBER, RED;
static uint32_t ACCENT,   // accent fill
    ACCENT_HI,            // accent fill, hovered
    ACCENT2,              // cyan status colour (charging, key-up steps)
    ON_ACCENT,            // text / icons on an accent fill
    ACCENT_TEXT,          // accent used as text, icons and outlines
    ACCENT_SUBTLE, ACCENT_BORDER;
static uint32_t POPUP, WELL, DIVIDER, TEXT_SOFT, TEXT_NAV, ICON_LINE, HOVER_OVL, TOGGLE_OFF, TOGGLE_OFF_HI, BADGE, BADGE_LINE,
    BTN_DIM, BTN_HI, DANGER_BG, DANGER_HI, DANGER_TEXT;
static int HOVER_A = 10;
static void loadTheme() {
    T = theme::current();
    BG = T.bg, SIDEBAR = T.sidebar, CARD = T.card, CARD_HI = T.cardHi, BORDER = T.border, FRAME = T.frame;
    TEXT = T.text, MUTED = T.muted, DIM = T.dim, GREEN = T.green, AMBER = T.amber, RED = T.red;
    ACCENT = T.accent, ACCENT_HI = T.accentHover, ACCENT2 = T.cyan, ON_ACCENT = T.onAccent, ACCENT_TEXT = T.accentText;
    ACCENT_SUBTLE = T.accentSubtle, ACCENT_BORDER = T.accentBorder;
    POPUP = T.popup, WELL = T.well, DIVIDER = T.divider, TEXT_SOFT = T.textSoft, TEXT_NAV = T.textNav, ICON_LINE = T.iconLine;
    HOVER_OVL = T.hoverOverlay, HOVER_A = T.hoverAlpha, TOGGLE_OFF = T.toggleOff, TOGGLE_OFF_HI = T.toggleOffHover;
    BADGE = T.badge, BADGE_LINE = T.badgeLine, BTN_DIM = T.buttonDim, BTN_HI = T.buttonHover;
    DANGER_BG = T.dangerBg, DANGER_HI = T.dangerHover, DANGER_TEXT = T.dangerText;
    art::setTheme(T.accent, T.muted, T.dim, T.light);
}

// Segoe Fluent Icons / Segoe MDL2 Assets code points
#define I_BOLT ""
#define I_MOUSE ""
#define I_KEYBOARD ""
#define I_GAME ""
#define I_GEAR ""
#define I_ADD ""
#define I_DELETE ""
#define I_COPY ""
#define I_UP ""
#define I_DOWN ""
#define I_RECORD ""
#define I_STOP ""
#define I_FOLDER ""
#define I_CLOSE ""
#define I_MIN ""
#define I_CHECK ""
#define I_REFRESH ""
#define I_TIMER ""
#define I_PLAY ""
#define I_EDIT ""
#define I_INFO ""
#define I_SHIELD ""
#define I_POWER ""
#define I_HOME "\xEE\xA0\x8F"
#define I_COLOR "\xEE\x9E\x90"
#define I_CAR "\xEE\xA0\x84"
#define I_TEST "\xEE\xA7\x99"
#define I_CANCEL ""

// ---------------------------------------------------------------- state
static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static IDXGISwapChain* g_sc = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static ID3D11ShaderResourceView* g_logo = nullptr;
static HWND g_hwnd = nullptr;
static float s = 1.f;  // DPI scale
static bool g_rebuildFonts = false, g_running = false;
static UINT g_resizeW = 0, g_resizeH = 0;
static ImFont *fBody, *fSemi, *fTitle, *fBig, *fSmall;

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
        bb->Release();
    }
}
static void cleanupRT() {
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
    if (hr == DXGI_ERROR_UNSUPPORTED)  // no GPU driver: software rasterizer
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, fls, 3, D3D11_SDK_VERSION, &sd,
                                           &g_sc, &g_dev, &fl, &g_ctx);
    if (FAILED(hr)) return false;
    createRT();
    return true;
}
static void destroyDevice() {
    cleanupRT();
    if (g_logo) g_logo->Release();
    if (g_sc) g_sc->Release();
    if (g_ctx) g_ctx->Release();
    if (g_dev) g_dev->Release();
    g_logo = nullptr;
    g_sc = nullptr;
    g_ctx = nullptr;
    g_dev = nullptr;
}

static ID3D11ShaderResourceView* iconTexture(int size) {
    HICON ic = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
    if (!ic) return nullptr;
    ICONINFO ii{};
    GetIconInfo(ic, &ii);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    std::vector<uint32_t> px(size * size);
    HDC dc = GetDC(nullptr);
    GetDIBits(dc, ii.hbmColor, 0, size, px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    for (auto& p : px) p = (p & 0xFF00FF00) | ((p & 0xFF) << 16) | ((p >> 16) & 0xFF);  // BGRA -> RGBA
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    DestroyIcon(ic);

    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = size;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sr{px.data(), (UINT)size * 4, 0};
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(g_dev->CreateTexture2D(&td, &sr, &tex))) return nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = td.Format;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = 1;
    g_dev->CreateShaderResourceView(tex, &vd, &srv);
    tex->Release();
    return srv;
}

// ---------------------------------------------------------------- fonts + style
static bool fileExists(const char* p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }

static void buildFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    static ImVector<ImWchar> ranges;
    ranges.clear();
    ImFontGlyphRangesBuilder rb;
    rb.AddRanges(io.Fonts->GetGlyphRangesDefault());
    rb.AddText("·—–•…←→↑↓★●×−");
    rb.BuildRanges(&ranges);

    char win[MAX_PATH];
    GetWindowsDirectoryA(win, MAX_PATH);
    std::string fonts = std::string(win) + "\\Fonts\\";
    std::string reg = fonts + "segoeui.ttf", semi = fonts + "seguisb.ttf";
    std::string icons = fonts + "SegoeIcons.ttf";
    if (!fileExists(icons.c_str())) icons = fonts + "segmdl2.ttf";
    bool haveIcons = fileExists(icons.c_str());
    if (!fileExists(semi.c_str())) semi = reg;

    static const ImWchar iconRange[] = {0xE700, 0xF8FF, 0};
    auto add = [&](const std::string& path, float px, bool withIcons) -> ImFont* {
        ImFontConfig fc;
        fc.OversampleH = 2;
        fc.OversampleV = 1;
        ImFont* f;
        if (fileExists(path.c_str())) {
            f = io.Fonts->AddFontFromFileTTF(path.c_str(), px * s, &fc, ranges.Data);
        } else {
            fc.SizePixels = px * s;
            f = io.Fonts->AddFontDefault(&fc);
        }
        if (withIcons && haveIcons) {
            ImFontConfig ic;
            ic.MergeMode = true;
            ic.PixelSnapH = true;
            ic.GlyphOffset = ImVec2(0, 0.18f * px * s);
            ic.GlyphMinAdvanceX = px * s;
            io.Fonts->AddFontFromFileTTF(icons.c_str(), px * s * 0.92f, &ic, iconRange);
        }
        return f;
    };
    fBody = add(reg, 15.5f, true);
    fSemi = add(semi, 15.5f, true);
    fSmall = add(reg, 13.f, true);
    fTitle = add(semi, 23.f, true);
    fBig = add(semi, 48.f, false);
    io.Fonts->Build();
}

static void applyStyle() {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    if (T.light) ImGui::StyleColorsLight(&st);
    else ImGui::StyleColorsDark(&st);
    st.WindowRounding = 0;
    st.ChildRounding = 12;
    st.FrameRounding = 8;
    st.PopupRounding = 10;
    st.GrabRounding = 8;
    st.ScrollbarRounding = 8;
    st.TabRounding = 8;
    st.FramePadding = ImVec2(11, 7);
    st.ItemSpacing = ImVec2(10, 9);
    st.ItemInnerSpacing = ImVec2(8, 6);
    st.WindowPadding = ImVec2(0, 0);
    st.ScrollbarSize = 9;
    st.WindowBorderSize = 0;
    st.ChildBorderSize = 0;
    st.PopupBorderSize = 1;
    st.FrameBorderSize = 0;
    st.GrabMinSize = 16;
    st.SelectableTextAlign = ImVec2(0, 0.5f);
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = V(TEXT);
    c[ImGuiCol_TextDisabled] = V(MUTED);
    c[ImGuiCol_WindowBg] = V(BG);
    c[ImGuiCol_ChildBg] = V(0, 0);
    c[ImGuiCol_PopupBg] = V(POPUP);
    c[ImGuiCol_Border] = V(BORDER);
    c[ImGuiCol_FrameBg] = V(FRAME);
    c[ImGuiCol_FrameBgHovered] = V(T.frameHover);
    c[ImGuiCol_FrameBgActive] = V(T.frameActive);
    c[ImGuiCol_Button] = V(T.button);
    c[ImGuiCol_ButtonHovered] = V(T.buttonHover);
    c[ImGuiCol_ButtonActive] = V(T.buttonActive);
    c[ImGuiCol_Header] = V(T.frameHover);
    c[ImGuiCol_HeaderHovered] = V(T.frameActive);
    c[ImGuiCol_HeaderActive] = V(T.buttonActive);
    c[ImGuiCol_SliderGrab] = V(ACCENT);
    c[ImGuiCol_SliderGrabActive] = V(ACCENT_HI);
    c[ImGuiCol_CheckMark] = V(ACCENT_TEXT);
    c[ImGuiCol_ScrollbarBg] = V(0, 0);
    c[ImGuiCol_ScrollbarGrab] = V(T.scroll);
    c[ImGuiCol_ScrollbarGrabHovered] = V(T.scrollHover);
    c[ImGuiCol_ScrollbarGrabActive] = V(T.scrollActive);
    c[ImGuiCol_Separator] = V(BORDER);
    c[ImGuiCol_SeparatorHovered] = V(ACCENT_TEXT, 0.6f);
    c[ImGuiCol_SeparatorActive] = V(ACCENT_TEXT);
    c[ImGuiCol_ResizeGrip] = V(0, 0);
    c[ImGuiCol_ResizeGripHovered] = V(ACCENT_TEXT, 0.5f);
    c[ImGuiCol_ResizeGripActive] = V(ACCENT_TEXT);
    c[ImGuiCol_Tab] = V(T.button);
    c[ImGuiCol_TabHovered] = V(T.buttonHover);
    c[ImGuiCol_TabSelected] = V(ACCENT_SUBTLE);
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

// ---------------------------------------------------------------- widgets
static ImDrawList* DL() { return ImGui::GetWindowDrawList(); }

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

static bool beginCard(const char* id, ImVec2 size, uint32_t bg = CARD) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V(bg));
    ImGui::PushStyleColor(ImGuiCol_Border, V(BORDER));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * s, 18 * s));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 14 * s);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.f);
    ImGuiChildFlags cf = ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders;
    if (size.y == 0) cf |= ImGuiChildFlags_AutoResizeY;
    bool r = ImGui::BeginChild(id, size, cf, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    return r;
}
static void endCard() {
    ImGui::EndChild();
    // soft shadow under the card on the light theme (the parent draws before its children, so it lands underneath)
    if (T.shadowAlpha > 0) {
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int i = 1; i <= 4; ++i) {
            float g = i * 1.5f * s;
            dl->AddRectFilled(a + ImVec2(-g * 0.5f, g * 0.4f), b + ImVec2(g * 0.5f, g * 1.1f), C(0x000000, T.shadowAlpha / i),
                              14 * s + g);
        }
    }
}

static void cardTitle(const char* icon, const char* title, const char* sub = nullptr) {
    ImGui::PushFont(fSemi);
    if (icon) {
        ImGui::PushStyleColor(ImGuiCol_Text, V(ACCENT_TEXT));
        ImGui::TextUnformatted(icon);
        ImGui::PopStyleColor();
        ImGui::SameLine(0, 10 * s);
    }
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    if (sub) muted("%s", sub);
    ImGui::Dummy(ImVec2(0, 4 * s));
}

static bool coloredButton(const char* label, uint32_t base, uint32_t hover, ImVec2 size = ImVec2(0, 0), uint32_t text = 0xFFFFFF) {
    ImGui::PushStyleColor(ImGuiCol_Button, V(base));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V(hover));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, V(base));
    ImGui::PushStyleColor(ImGuiCol_Text, V(text));
    ImGui::PushFont(fSemi);
    bool r = ImGui::Button(label, size);
    ImGui::PopFont();
    ImGui::PopStyleColor(4);
    return r;
}
static bool accentButton(const char* label, ImVec2 size = ImVec2(0, 0)) {
    // an accent close to the card colour (e.g. a very dark accent on Dark / OLED) gets an outline so the button stays visible
    if (T.accentEdge) {
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
        ImGui::PushStyleColor(ImGuiCol_Border, V(ACCENT_BORDER));
    }
    bool r = coloredButton(label, ACCENT, ACCENT_HI, size, ON_ACCENT);
    if (T.accentEdge) {
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
    return r;
}
static bool dangerButton(const char* label, ImVec2 size = ImVec2(0, 0)) {
    return coloredButton(label, DANGER_BG, DANGER_HI, size, DANGER_TEXT);
}

static bool toggle(const char* id, bool* v) {
    float h = 22 * s, w = 40 * s;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(w, h));
    bool changed = false;
    if (ImGui::IsItemClicked()) {
        *v = !*v;
        changed = true;
    }
    bool hov = ImGui::IsItemHovered();
    ImGuiStorage* st = ImGui::GetStateStorage();
    ImGuiID aid = ImGui::GetID(id);
    float t = st->GetFloat(aid, *v ? 1.f : 0.f);
    float target = *v ? 1.f : 0.f;
    t += (target - t) * std::min(1.f, ImGui::GetIO().DeltaTime * 18.f);
    if (fabsf(target - t) < 0.01f) t = target;
    st->SetFloat(aid, t);
    ImU32 off = C(hov ? TOGGLE_OFF_HI : TOGGLE_OFF), on = C(hov ? ACCENT_HI : ACCENT);
    ImVec4 a = ImGui::ColorConvertU32ToFloat4(off), b = ImGui::ColorConvertU32ToFloat4(on);
    ImVec4 m(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1);
    DL()->AddRectFilled(p, p + ImVec2(w, h), ImGui::ColorConvertFloat4ToU32(m), h / 2);
    float r = h / 2 - 3.5f * s;
    if (T.accentEdge && t > 0.f) DL()->AddRect(p, p + ImVec2(w, h), C(ACCENT_BORDER), h / 2, 0, 1.f * s);
    DL()->AddCircleFilled(ImVec2(p.x + h / 2 + t * (w - h), p.y + h / 2), r, C(theme::mix(0xFFFFFF, ON_ACCENT, t)), 24);
    return changed;
}

// label + description on the left, switch on the right
static bool toggleRow(const char* label, const char* desc, bool* v) {
    ImGui::PushID(label);
    float avail = ImGui::GetContentRegionAvail().x;
    ImVec2 start = ImGui::GetCursorScreenPos();
    float startX = ImGui::GetCursorPosX();
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(startX + avail - 64 * s);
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
    ImGui::SetCursorScreenPos(ImVec2(start.x + avail - 40 * s, start.y + 2 * s));
    bool ch = toggle("##t", v);
    ImGui::SetCursorScreenPos(end);
    ImGui::Dummy(ImVec2(0, 6 * s));
    ImGui::PopID();
    return ch;
}

static bool segmented(const char* id, const std::vector<std::string>& items, int* sel, float width = 0) {
    ImGui::PushID(id);
    float h = 36 * s;
    float w = width > 0 ? width : ImGui::GetContentRegionAvail().x;
    ImVec2 p = ImGui::GetCursorScreenPos();
    DL()->AddRectFilled(p, p + ImVec2(w, h), C(FRAME), 10 * s);
    float iw = w / items.size();
    bool changed = false;
    for (size_t i = 0; i < items.size(); ++i) {
        ImVec2 a = p + ImVec2(iw * i, 0);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID((int)i);
        ImGui::InvisibleButton("##seg", ImVec2(iw, h));
        ImGui::PopID();
        bool hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked() && *sel != (int)i) {
            *sel = (int)i;
            changed = true;
        }
        if (*sel == (int)i) {
            DL()->AddRectFilled(a + ImVec2(3, 3) * s, a + ImVec2(iw, h) - ImVec2(3, 3) * s, C(ACCENT), 8 * s);
            if (T.accentEdge) DL()->AddRect(a + ImVec2(3, 3) * s, a + ImVec2(iw, h) - ImVec2(3, 3) * s, C(ACCENT_BORDER), 8 * s, 0, 1.f * s);
        }
        else if (hov)
            DL()->AddRectFilled(a + ImVec2(3, 3) * s, a + ImVec2(iw, h) - ImVec2(3, 3) * s, C(T.frameActive), 8 * s);
        ImGui::PushFont(*sel == (int)i ? fSemi : fBody);
        ImVec2 ts = ImGui::CalcTextSize(items[i].c_str());
        DL()->AddText(a + ImVec2((iw - ts.x) / 2, (h - ts.y) / 2), C(*sel == (int)i ? ON_ACCENT : (hov ? TEXT : MUTED)),
                      items[i].c_str());
        ImGui::PopFont();
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h));
    ImGui::PopID();
    return changed;
}

static void statusDot(ImVec2 c, uint32_t col, float r) {
    DL()->AddCircleFilled(c, r * 2.2f, C(col, 40), 20);
    DL()->AddCircleFilled(c, r, C(col), 16);
}

static void chip(const char* text, uint32_t col) {
    ImGui::PushFont(fSmall);
    ImVec2 ts = ImGui::CalcTextSize(text);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 sz(ts.x + 26 * s, ts.y + 8 * s);
    DL()->AddRectFilled(p, p + sz, C(col, 34), sz.y / 2);
    DL()->AddCircleFilled(p + ImVec2(10 * s, sz.y / 2), 3.5f * s, C(col), 12);
    DL()->AddText(p + ImVec2(18 * s, 4 * s), C(col), text);
    ImGui::Dummy(sz);
    ImGui::PopFont();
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
        if (ImGui::Button((label + "##kf").c_str(), ImVec2(width, 0))) {
            g_capture = me;
            g_capturedVk = -1;
        }
        ImGui::PopFont();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click, then press the key you want");
    }
    ImGui::SameLine(0, 6 * s);
    ImGui::SetNextItemWidth(34 * s);
    if (ImGui::BeginCombo("##more", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_HeightLarge)) {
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
    if (ImGui::BeginCombo(id, mouseBtnName(*b))) {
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
static bool navItem(const char* icon, const char* label, bool selected) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x, h = 38 * s;
    ImGui::PushID(label);
    ImGui::InvisibleButton("##nav", ImVec2(w, h));
    ImGui::PopID();
    bool hov = ImGui::IsItemHovered();
    bool clicked = ImGui::IsItemClicked();
    if (selected) {
        DL()->AddRectFilled(p, p + ImVec2(w, h), C(ACCENT, 38), 10 * s);
        DL()->AddRectFilled(p + ImVec2(0, 11 * s), p + ImVec2(3.5f * s, h - 11 * s), C(ACCENT_TEXT), 2 * s);
    } else if (hov) {
        DL()->AddRectFilled(p, p + ImVec2(w, h), C(HOVER_OVL, HOVER_A), 10 * s);
    }
    ImGui::PushFont(selected ? fSemi : fBody);
    float ty = p.y + (h - ImGui::GetFontSize()) / 2;
    DL()->AddText(ImVec2(p.x + 16 * s, ty), C(selected ? ACCENT_TEXT : (hov ? TEXT : MUTED)), icon);
    DL()->AddText(ImVec2(p.x + 46 * s, ty), C(selected || hov ? TEXT : TEXT_NAV), label);
    ImGui::PopFont();
    return clicked;
}

static void batteryIcon(ImVec2 p, float w, float h, int pct, bool charging) {
    uint32_t col = charging ? ACCENT2 : (pct < 0 ? DIM : (pct <= 15 ? RED : (pct <= 35 ? AMBER : GREEN)));
    DL()->AddRect(p, p + ImVec2(w, h), C(ICON_LINE), 3 * s, 0, 1.4f * s);
    DL()->AddRectFilled(p + ImVec2(w + 1 * s, h * 0.3f), p + ImVec2(w + 3.2f * s, h * 0.7f), C(ICON_LINE), 1 * s);
    if (pct > 0) {
        float fw = (w - 4 * s) * std::min(100, pct) / 100.f;
        DL()->AddRectFilled(p + ImVec2(2, 2) * s, p + ImVec2(2 * s + fw, h - 2 * s), C(col), 1.5f * s);
    }
}

static void sidebar(const DeviceStatus& d, float sbW, float height) {
    ImGui::SetCursorPos(ImVec2(18 * s, 18 * s));
    if (g_logo) {
        ImGui::Image((ImTextureID)(intptr_t)g_logo, ImVec2(36, 36) * s);
        ImGui::SameLine(0, 12 * s);
    }
    ImGui::BeginGroup();
    ImGui::PushFont(fTitle);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 3 * s);
    ImGui::TextUnformatted("Plume");
    ImGui::PopFont();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 7 * s);
    textColored(fSmall, MUTED, "device control");
    ImGui::EndGroup();

    ImGui::SetCursorPos(ImVec2(12 * s, 86 * s));
    bool badge;
    {
        updater::Status us = updater::status();
        badge = us.state == updater::State::Available || us.state == updater::State::Downloading || us.state == updater::State::Installing;
    }
    ImGui::BeginChild("##nav", ImVec2(sbW - 24 * s, height - 86 * s - 170 * s - (badge ? 46 * s : 0)), 0,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
    auto go = [&](int page) {
        g_page = page;
        g_capture = {};
    };
    if (navItem(I_HOME, "Devices", g_page == P_HOME)) go(P_HOME);
    if (g_devPicked) {
        // the device opened from the home screen
        std::string name = g_devKind == DevKind::Mouse ? (g_editMouse.empty() ? "Mouse" : g_editMouse)
                         : g_devKind == DevKind::Keyboard ? g_editKbd : g_editWheel;
        ImGui::Dummy(ImVec2(0, 6 * s));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 14 * s);
        textColored(fSmall, DIM, "%s", name.c_str());
        ImGui::Dummy(ImVec2(0, 1 * s));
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
    DL()->AddLine(lp + ImVec2(14 * s, 0), lp + ImVec2(sbW - 50 * s, 0), C(DIVIDER), 1 * s);
    ImGui::Dummy(ImVec2(0, 6 * s));
    if (navItem(I_RECORD, "Macros", g_page == P_MACROS)) go(P_MACROS);
    if (navItem(I_GAME, "Game profiles", g_page == P_PROFILES)) go(P_PROFILES);
    if (navItem(I_GEAR, "Settings", g_page == P_SETTINGS)) go(P_SETTINGS);
    ImGui::EndChild();

    // "update available" badge
    {
        updater::Status us = updater::status();
        if (us.state == updater::State::Available || us.state == updater::State::Downloading || us.state == updater::State::Installing) {
            float bh = 34 * s, bw = sbW - 24 * s;
            ImGui::SetCursorPos(ImVec2(12 * s, height - 150 * s - 14 * s - bh - 10 * s));
            ImVec2 bp = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##updbadge", ImVec2(bw, bh));
            bool hov = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked()) g_page = P_SETTINGS;
            DL()->AddRectFilled(bp, bp + ImVec2(bw, bh), C(ACCENT, hov ? 70 : 45), 10 * s);
            std::string t = us.state == updater::State::Available ? (I_REFRESH "  Update to " + us.latest)
                          : us.state == updater::State::Downloading ? ("Downloading " + std::to_string(us.progress) + "%")
                                                                     : std::string("Installing\u2026");
            ImGui::PushFont(fSemi);
            DL()->AddText(bp + ImVec2(14 * s, (bh - ImGui::GetFontSize()) / 2), C(TEXT), t.c_str());
            ImGui::PopFont();
        }
    }

    // device card
    float ch = 150 * s;
    ImGui::SetCursorPos(ImVec2(12 * s, height - ch - 14 * s));
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = sbW - 24 * s;
    DL()->AddRectFilled(p, p + ImVec2(w, ch), C(CARD), 14 * s);
    ImVec2 q = p + ImVec2(16 * s, 16 * s);
    bool kbPage = g_devPicked && g_devKind == DevKind::Keyboard && g_page >= P_KKEYS && g_page <= P_KSET;
    bool whPage = g_devPicked && g_devKind == DevKind::Wheel && g_page >= P_WHEEL && g_page <= P_WTEST;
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
        statusDot(q + ImVec2(4 * s, 9 * s), con ? GREEN : DIM, 4 * s);
        ImGui::PushFont(fSmall);
        DL()->AddText(q + ImVec2(16 * s, 1 * s), C(MUTED), con ? "Connected" : "Not connected");
        ImGui::PopFont();
        ImGui::PushFont(fSemi);
        DL()->PushClipRect(q, q + ImVec2(w - 32 * s, 200 * s), true);
        DL()->AddText(q + ImVec2(0, 24 * s), C(con ? TEXT : MUTED), name.c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        ImGui::PushFont(fSmall);
        if (con) {
            DL()->AddText(q + ImVec2(0, 46 * s), C(DIM), via.c_str());
            if (hasB && batt >= 0) {
                batteryIcon(q + ImVec2(0, 76 * s), 26 * s, 13 * s, batt, chg);
                char b[64];
                snprintf(b, sizeof b, "%d%%%s", batt, chg ? "  charging" : "");
                DL()->AddText(q + ImVec2(36 * s, 74 * s), C(TEXT), b);
            }
        } else {
            DL()->AddText(q + ImVec2(0, 46 * s), C(DIM), kbPage ? "Switch it on or plug it in." : "Plug it in.");
        }
        ImGui::PopFont();
        return;
    }
    uint32_t dot = d.state == DeviceStatus::Connected ? GREEN : (d.state == DeviceStatus::Waiting ? AMBER : DIM);
    statusDot(q + ImVec2(4 * s, 9 * s), dot, 4 * s);
    const char* status = d.state == DeviceStatus::Connected ? "Connected" : (d.state == DeviceStatus::Waiting ? "Asleep / off" : "Not found");
    ImGui::PushFont(fSmall);
    DL()->AddText(q + ImVec2(16 * s, 1 * s), C(MUTED), status);
    ImGui::PopFont();
    ImGui::PushFont(fSemi);
    std::string nm = d.state == DeviceStatus::Connected ? d.name : (app::mouseKey.empty() ? "Logitech mouse" : app::mouseKey);
    DL()->PushClipRect(q, q + ImVec2(w - 32 * s, 200 * s), true);
    DL()->AddText(q + ImVec2(0, 24 * s), C(d.state == DeviceStatus::Connected ? TEXT : MUTED), nm.c_str());
    DL()->PopClipRect();
    ImGui::PopFont();
    ImGui::PushFont(fSmall);
    if (d.state == DeviceStatus::Connected) {
        DL()->AddText(q + ImVec2(0, 46 * s), C(DIM), d.via.c_str());
        if (d.hasBattery) {
            batteryIcon(q + ImVec2(0, 76 * s), 26 * s, 13 * s, d.battery, d.charging);
            char b[64];
            if (d.battery >= 0) snprintf(b, sizeof b, "%d%%%s", d.battery, d.charging ? "  charging" : "");
            else snprintf(b, sizeof b, "Battery \xE2\x80\x94");
            DL()->AddText(q + ImVec2(36 * s, 74 * s), C(TEXT), b);
        } else {
            DL()->AddText(q + ImVec2(0, 74 * s), C(MUTED), "Cable mouse");
        }
        char l[64];
        snprintf(l, sizeof l, "%d DPI  ·  %d Hz", d.currentDpi, d.currentHz ? d.currentHz : 1000);
        DL()->AddText(q + ImVec2(0, 100 * s), C(MUTED), l);
    } else if (d.state == DeviceStatus::Waiting) {
        DL()->AddText(q + ImVec2(0, 46 * s), C(DIM), "Receiver found");
        DL()->AddText(q + ImVec2(0, 74 * s), C(MUTED), "Move or click the mouse");
        DL()->AddText(q + ImVec2(0, 92 * s), C(MUTED), "to wake it up.");
    } else {
        DL()->AddText(q + ImVec2(0, 46 * s), C(DIM), "Plug in the receiver");
        DL()->AddText(q + ImVec2(0, 64 * s), C(DIM), "or USB cable.");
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
    ImGui::SetCursorPos(ImVec2(x, start.y + 4 * s));

    // which mouse these settings are for
    if (showMouse) {
    ImGui::SetNextItemWidth(mouseW);
    ImGui::PushFont(fSemi);
    std::string mlabel = std::string(I_MOUSE "  ") + (g_editMouse.empty() ? "Any mouse" : g_editMouse);
    if (ImGui::BeginCombo("##editmouse", mlabel.c_str())) {
        ImGui::PushFont(fBody);
        ImGui::TextDisabled("Each mouse keeps its own settings");
        for (auto& m : app::cfg.models) {
            bool connected = m.key == app::mouseKey && app::dev.state == DeviceStatus::Connected;
            std::string l = m.key + (connected ? "   ● connected" : "") + "##" + m.key;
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
    if (ImGui::BeginCombo("##editprofile", (std::string(I_GAME "  ") + ep->name).c_str())) {
        ImGui::PushFont(fBody);
        for (auto& p : app::cfg.profiles) {
            std::string l = p.name + (p.id == app::activeProfileId ? "   ● active" : "") + "##" + std::to_string(p.id);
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
        if (accentButton(I_PLAY "  Use now", ImVec2(btnW, 0))) {
            app::manualOverride = true;
            app::setActiveProfile(ep->id, true);
        }
    }
    ImGui::SetCursorPos(ImVec2(start.x, std::max(ImGui::GetCursorPosY(), start.y + 64 * s)));
}

static void deviceBanner(const DeviceStatus& d) {
    if (d.state == DeviceStatus::Connected) return;
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x, h = 44 * s;
    uint32_t col = d.state == DeviceStatus::Waiting ? AMBER : MUTED;
    DL()->AddRectFilled(p, p + ImVec2(w, h), C(col, 22), 10 * s);
    ImGui::PushFont(fBody);
    const char* msg = d.state == DeviceStatus::Waiting
                          ? I_INFO "   Your mouse is asleep. Move it to wake it up — settings apply automatically."
                          : I_INFO "   Mouse not found. Changes are saved and applied as soon as it connects.";
    DL()->AddText(p + ImVec2(14 * s, (h - ImGui::GetFontSize()) / 2), C(col == MUTED ? TEXT : AMBER), msg);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(w, h + 6 * s));
}

// ---------------------------------------------------------------- page: DPI
static void pageDpi(const DeviceStatus& d) {
    profileHeader("DPI & Speed", "Set how fast your cursor moves. Changes apply instantly.");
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
    cardTitle(I_BOLT, "DPI stages", mm.button(BTN_DPI)
                                        ? "The DPI button on your mouse cycles through these. The starred stage is used when the profile starts."
                                        : "Assign \"DPI cycle\" to a button to switch between these. The starred stage is used when the profile starts.");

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
        DL()->AddRectFilled(cp, cp + ImVec2(chipW, chipH), C(sel ? ACCENT_SUBTLE : (hov ? CARD_HI : FRAME)), 12 * s);
        if (sel) DL()->AddRect(cp, cp + ImVec2(chipW, chipH), C(ACCENT_TEXT), 12 * s, 0, 1.8f * s);
        char lbl[32];
        snprintf(lbl, sizeof lbl, "STAGE %d", i + 1);
        ImGui::PushFont(fSmall);
        DL()->AddText(cp + ImVec2(14 * s, 12 * s), C(sel ? ACCENT_TEXT : MUTED), lbl);
        if (i == ms.defaultStage) DL()->AddText(cp + ImVec2(chipW - 26 * s, 11 * s), C(AMBER), "★");
        ImGui::PopFont();
        ImGui::PushFont(fTitle);
        char v[16];
        snprintf(v, sizeof v, "%d", ms.stages[i]);
        DL()->AddText(cp + ImVec2(14 * s, 34 * s), C(TEXT), v);
        ImGui::PopFont();
        if (isLive) statusDot(cp + ImVec2(chipW - 16 * s, chipH - 16 * s), GREEN, 3.5f * s);
        ImGui::PopID();
        ImGui::SameLine(0, gap);
    }
    if (n < 5) {
        ImVec2 cp = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##addstage", ImVec2(chipH, chipH));
        bool hov = ImGui::IsItemHovered();
        DL()->AddRect(cp, cp + ImVec2(chipH, chipH), C(hov ? ACCENT_TEXT : BORDER), 12 * s, 0, 1.5f * s);
        ImGui::PushFont(fTitle);
        ImVec2 ts = ImGui::CalcTextSize(I_ADD);
        DL()->AddText(cp + (ImVec2(chipH, chipH) - ts) / 2, C(hov ? ACCENT_TEXT : MUTED), I_ADD);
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
    if (ImGui::SliderInt("##dpi", &tmp, lo, hi, "", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp)) {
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
    if (ImGui::Button("−", ImVec2(36 * s, 0))) {
        val = mm.stepDpi(val, -1);
        g_dirty = stageChanged = true;
    }
    ImGui::SameLine(0, 6 * s);
    ImGui::SetNextItemWidth(96 * s);
    int typed = val;
    if (ImGui::InputInt("##exact", &typed, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit()) {
        val = mm.snapDpi(typed);
        g_dirty = stageChanged = true;
    }
    ImGui::SameLine(0, 6 * s);
    if (ImGui::Button("+", ImVec2(36 * s, 0))) {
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
        ImGui::PushStyleColor(ImGuiCol_Button, V(val == sv ? ACCENT_SUBTLE : BTN_DIM));
        if (ImGui::Button(b)) {
            val = sv;
            g_dirty = stageChanged = true;
        }
        ImGui::PopStyleColor();
        ImGui::PopID();
        ImGui::SameLine(0, 6 * s);
    }
    {
        float rw = (g_selStage != ms.defaultStage ? 150 * s : 0) + (n > 1 ? 44 * s : 0);
        float rx = ImGui::GetWindowContentRegionMax().x - rw;
        if (rw > 0 && ImGui::GetCursorPosX() < rx) {
            ImGui::SetCursorPosX(rx);
            if (g_selStage != ms.defaultStage) {
                if (ImGui::Button("★  Starting stage", ImVec2(140 * s, 0))) {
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
    float cardH = 168 * s;
    beginCard("##sniper", ImVec2(half, cardH));
    cardTitle(I_MOUSE, "DPI shift (sniper)", "Hold a button set to \"DPI shift\" to slow down for precise aim. Assign it on the Buttons page.");
    ImGui::PushFont(fTitle);
    ImGui::Text("%d", ms.shiftDpi);
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6 * s);
    ImGui::TextDisabled("DPI");
    ImGui::SetNextItemWidth(-1);
    int sv = ms.shiftDpi;
    if (ImGui::SliderInt("##shift", &sv, lo, std::max(lo + 1, std::min(hi, 6400)), "", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp)) {
        ms.shiftDpi = mm.snapDpi(sv);
        g_dirty = true;
    }
    endCard();
    ImGui::SameLine(0, 14 * s);
    beginCard("##rate", ImVec2(half, cardH));
    char rateSub[160];
    snprintf(rateSub, sizeof rateSub, "How often the mouse reports to the PC. This mouse supports up to %d Hz; higher uses more battery and CPU.",
             mm.rates.empty() ? 1000 : mm.rates.back());
    cardTitle(I_BOLT, "Polling rate", rateSub);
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
    if (ImGui::BeginCombo("##act", cur.c_str(), ImGuiComboFlags_HeightLarge)) {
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
                if (ImGui::Checkbox(mn[i], &on)) {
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
                if (accentButton(I_ADD "  Create a macro")) {
                    Macro& m = createMacro();
                    b.macro = m.id;
                    g_page = P_MACROS;
                }
                break;
            }
            Macro* m = macroById(b.macro);
            ImGui::SetNextItemWidth(std::min(w, 320 * s));
            if (ImGui::BeginCombo("##macro", m ? m->name.c_str() : "Choose a macro")) {
                for (auto& x : app::cfg.macros)
                    if (ImGui::Selectable(x.name.c_str(), x.id == b.macro)) {
                        b.macro = x.id;
                        g_dirty = true;
                    }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button(I_EDIT "  Edit")) {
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
            if (ImGui::SliderInt("##sh", &ms.shiftDpi, mm.dpiMin(), std::max(mm.dpiMin() + 1, std::min(mm.dpiMax(), 6400)), "%d DPI", ImGuiSliderFlags_Logarithmic)) {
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
    profileHeader("Buttons", "Click a button on the mouse or in the list to change what it does.");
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
    cardTitle(I_MOUSE, mm.key.empty() ? "Your mouse" : mm.key.c_str());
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
        ImGui::InvisibleButton("##hdr", ImVec2(ImGui::GetContentRegionAvail().x, 40 * s));
        if (ImGui::IsItemClicked()) g_selBtn = btn;
        DL()->AddCircleFilled(rp + ImVec2(14 * s, 20 * s), 13 * s, C(sel ? ACCENT : BADGE), 24);
        char num[4];
        snprintf(num, sizeof num, "%d", k + 1);
        ImGui::PushFont(fSemi);
        ImVec2 ns = ImGui::CalcTextSize(num);
        DL()->AddText(rp + ImVec2(14 * s, 20 * s) - ns / 2, C(sel ? ON_ACCENT : TEXT), num);
        DL()->AddText(rp + ImVec2(40 * s, 1 * s), C(TEXT), buttonName(btn, &mm).c_str());
        ImGui::PopFont();
        ImGui::PushFont(fSmall);
        Binding cb = ms.get(btn);
        std::string sum = cb.act == Act::Default ? defaultLabel(btn, mm) : bindingSummary(cb, app::cfg);
        DL()->AddText(rp + ImVec2(40 * s, 22 * s), C(cb.act == Act::Default ? MUTED : ACCENT_TEXT), sum.c_str());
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
        muted("Plume didn't find extra buttons on this mouse (besides the standard five).");
    muted("Left and right click are always left alone so you can never lock yourself out.");
    ImGui::EndChild();
}

// ---------------------------------------------------------------- page: macros
static void stepIcon(StepKind k, ImVec2 p) {
    const char* ic = k == StepKind::Delay ? I_TIMER : (k == StepKind::KeyDown || k == StepKind::KeyUp) ? I_KEYBOARD : I_MOUSE;
    uint32_t col = k == StepKind::Delay ? MUTED : (k == StepKind::KeyDown || k == StepKind::MouseDown) ? ACCENT_TEXT : ACCENT2;
    DL()->AddText(p, C(col), ic);
}

static const char* kindTitle(MacroKind k) {
    switch (k) {
        case MacroKind::Clicker: return "Auto-clicker";
        case MacroKind::KeySpam: return "Spam a key";
        case MacroKind::Combo: return "Key combo";
        default: return "Recorded / custom";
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

// numbered section header: (1) What it does
static void sectionHeader(int n, const char* title) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float r = 11 * s;
    DL()->AddCircleFilled(p + ImVec2(r, r + 1 * s), r, C(ACCENT), 20);
    char t[4];
    snprintf(t, sizeof t, "%d", n);
    ImGui::PushFont(fSemi);
    ImVec2 ts = ImGui::CalcTextSize(t);
    DL()->AddText(p + ImVec2(r, r + 1 * s) - ts / 2, C(ON_ACCENT), t);
    DL()->AddText(p + ImVec2(2 * r + 10 * s, r + 1 * s - ts.y / 2), C(TEXT), title);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, 2 * r + 6 * s));
}

static bool modCheckboxes(int* mods) {
    bool ch = false;
    const char* mn[3] = {"Ctrl", "Shift", "Alt"};
    for (int i = 0; i < 3; ++i) {
        bool on = *mods & (1 << i);
        if (ImGui::Checkbox(mn[i], &on)) {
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
        if (coloredButton(I_STOP "  Stop recording", 0xB91C1C, 0xDC2626)) {
            hooks::stopRecording();
            auto steps = hooks::takeRecording();
            m->steps.insert(m->steps.end(), steps.begin(), steps.end());
            g_dirty = true;
        }
    } else if (coloredButton(I_RECORD "  Record keys", DANGER_BG, DANGER_HI, ImVec2(0, 0), DANGER_TEXT)) {
        g_capture = {};
        ImGui::ClearActiveID();
        hooks::startRecording();
    }
    ImGui::SameLine();
    if (ImGui::Button(I_ADD "  Key press")) {
        m->steps.push_back({StepKind::KeyDown, 'E'});
        m->steps.push_back({StepKind::Delay, 30});
        m->steps.push_back({StepKind::KeyUp, 'E'});
        g_dirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(I_ADD "  Click")) {
        m->steps.push_back({StepKind::MouseDown, MBT_LEFT});
        m->steps.push_back({StepKind::Delay, 30});
        m->steps.push_back({StepKind::MouseUp, MBT_LEFT});
        g_dirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(I_ADD "  Wait")) {
        m->steps.push_back({StepKind::Delay, 50});
        g_dirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(I_CANCEL "  Clear")) {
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
        stepIcon(st.kind, rp + ImVec2(4 * s, 7 * s));
        ImGui::SetCursorScreenPos(rp + ImVec2(32 * s, 2 * s));
        ImGui::SetNextItemWidth(120 * s);
        if (ImGui::BeginCombo("##kind", stepKindName(st.kind))) {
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
            if (keyField("k", &vk, {2, m->id, i}, 140 * s)) st.value = vk, g_dirty = true;
        } else if (st.kind == StepKind::MouseDown || st.kind == StepKind::MouseUp) {
            if (mouseCombo("##mb", &st.value, 140 * s)) g_dirty = true;
        } else {
            ImGui::SetNextItemWidth(140 * s);
            if (ImGui::DragInt("##ms", &st.value, 1.f, 0, 60000, "%d ms", ImGuiSliderFlags_AlwaysClamp)) g_dirty = true;
        }
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(std::max(rp.x + rw - 3 * 34 * s, ImGui::GetCursorScreenPos().x), rp.y + 2 * s));
        ImGui::PushStyleColor(ImGuiCol_Button, V(0, 0));
        if (ImGui::Button(I_UP, ImVec2(30 * s, 0))) moveUp = i;
        ImGui::SameLine(0, 4 * s);
        if (ImGui::Button(I_DOWN, ImVec2(30 * s, 0))) moveDown = i;
        ImGui::SameLine(0, 4 * s);
        ImGui::PushStyleColor(ImGuiCol_Text, V(DANGER_TEXT));
        if (ImGui::Button(I_CANCEL, ImVec2(30 * s, 0))) remove = i;
        ImGui::PopStyleColor(2);
        ImGui::SetCursorScreenPos(rp + ImVec2(0, 40 * s));
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::PopID();
    }
    if (remove >= 0) m->steps.erase(m->steps.begin() + remove), g_capture = {}, g_dirty = true;
    if (moveUp > 0) std::swap(m->steps[moveUp], m->steps[moveUp - 1]), g_dirty = true;
    if (moveDown >= 0 && moveDown + 1 < (int)m->steps.size()) std::swap(m->steps[moveDown], m->steps[moveDown + 1]), g_dirty = true;
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

static void templatePicker() {
    ImGui::SetNextWindowSize(ImVec2(420 * s, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * s, 12 * s));
    if (ImGui::BeginPopup("##newmacro")) {
        ImGui::PushFont(fSemi);
        ImGui::TextUnformatted("What should the macro do?");
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, 4 * s));
        struct T {
            MacroKind kind;
            const char* icon;
            const char* title;
            const char* desc;
        } ts[] = {
            {MacroKind::Clicker, I_MOUSE, "Auto-clicker", "Clicks for you, e.g. skipping dialogue in games"},
            {MacroKind::KeySpam, I_KEYBOARD, "Spam a key", "Presses one key over and over"},
            {MacroKind::Combo, I_KEYBOARD, "Key combo", "A shortcut like Ctrl + C on one key or button"},
            {MacroKind::Custom, I_RECORD, "Record your own", "Record a sequence of keys and edit it"},
        };
        for (auto& t : ts) {
            ImGui::PushID(t.title);
            ImVec2 p = ImGui::GetCursorScreenPos();
            float w = ImGui::GetContentRegionAvail().x, h = 52 * s;
            if (ImGui::InvisibleButton("##t", ImVec2(w, h))) {
                Macro m = makeTemplate(t.kind, newId());
                app::cfg.macros.push_back(m);
                g_selMacro = m.id;
                g_dirty = true;
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::IsItemHovered()) DL()->AddRectFilled(p, p + ImVec2(w, h), C(HOVER_OVL, HOVER_A + 2), 10 * s);
            ImGui::PushFont(fTitle);
            DL()->AddText(p + ImVec2(12 * s, 12 * s), C(ACCENT_TEXT), t.icon);
            ImGui::PopFont();
            ImGui::PushFont(fSemi);
            DL()->AddText(p + ImVec2(52 * s, 7 * s), C(TEXT), t.title);
            ImGui::PopFont();
            ImGui::PushFont(fSmall);
            DL()->AddText(p + ImVec2(52 * s, 28 * s), C(MUTED), t.desc);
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

// the built-in gacha dialogue skipper: what it's for and the administrator note for HoYoverse games
static void gachaInfoCard(const Macro& m) {
    std::string key = m.hotkeyVk ? hotkeyName(m.hotkeyVk, m.hotkeyMods) : "your key";
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    DL()->ChannelsSplit(2);
    DL()->ChannelsSetCurrent(1);
    ImGui::BeginGroup();
    ImGui::Indent(14 * s);
    ImGui::Dummy(ImVec2(0, 8 * s));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - 28 * s);
    textColored(fSemi, TEXT, I_GAME "  Made for gacha games");
    ImGui::PushFont(fSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, V(TEXT_SOFT));
    ImGui::TextWrapped("Gacha games are full of story quests, events and character stories with long conversations, and many of "
                       "them have no Skip button. This macro clicks through the dialogue for you: press %s to start it, and %s "
                       "again when you need to pick an answer.",
                       key.c_str(), m.hotkeyVk ? key.c_str() : "it");
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, 4 * s));
    textColored(fSemi, AMBER, I_SHIELD "  HoYoverse games need administrator");
    ImGui::PushStyleColor(ImGuiCol_Text, V(TEXT_SOFT));
    ImGui::TextWrapped("Genshin Impact, Honkai: Star Rail, Zenless Zone Zero and other HoYoverse games (and a few other gacha "
                       "games) run as administrator. Windows then blocks clicks from any app that isn't, so the macro does "
                       "nothing in them unless Plume runs as administrator too.");
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, 2 * s));
    Settings& st = app::cfg.s;
    if (app::isAdmin) {
        chip("Plume is running as administrator: ready for HoYoverse games", GREEN);
    } else {
        if (accentButton(I_SHIELD "  Restart as administrator")) restartAsAdmin();
        const char* always = I_POWER "  Always start as administrator";
        float need = ImGui::CalcTextSize(always).x + ImGui::GetStyle().FramePadding.x * 2 + 30 * s;
        if (ImGui::GetItemRectMax().x + need < p.x + w) ImGui::SameLine();
        if (!st.runAsAdmin) {
            if (ImGui::Button(always)) {
                st.runAsAdmin = true;
                g_dirty = true;
                app::applyAutostart();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Same as Settings > Start with administrator rights. Windows asks for permission once.");
        } else {
            ImGui::AlignTextToFramePadding();
            muted("Starts as administrator next time Windows starts.");
        }
    }
    ImGui::Dummy(ImVec2(0, 8 * s));
    ImGui::Unindent(14 * s);
    ImGui::EndGroup();
    ImVec2 q(p.x + w, ImGui::GetItemRectMax().y);
    DL()->ChannelsSetCurrent(0);
    DL()->AddRectFilled(p, q, C(ACCENT, 22), 10 * s);
    DL()->AddRect(p, q, C(ACCENT_BORDER), 10 * s, 0, 1.2f * s);
    DL()->ChannelsMerge();
}

static void pageMacros() {
    ImGui::PushFont(fTitle);
    ImGui::TextUnformatted("Macros");
    ImGui::PopFont();
    muted("A macro does something for you: clicks, key presses or a whole sequence. Pick what it does, how it runs, and the key that starts it.");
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
        ImGui::InvisibleButton("##m", ImVec2(w, 50 * s));
        bool sel = g_selMacro == m.id, hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) {
            g_selMacro = m.id;
            g_capture = {};
        }
        if (sel || hov) DL()->AddRectFilled(rp, rp + ImVec2(w, 50 * s), C(sel ? ACCENT_SUBTLE : CARD_HI), 10 * s);
        bool running = actions::macroRunning(m.id);
        ImGui::PushFont(fSemi);
        DL()->PushClipRect(rp, rp + ImVec2(w - 24 * s, 50 * s), true);
        DL()->AddText(rp + ImVec2(12 * s, 7 * s), C(m.enabled ? TEXT : DIM), m.name.c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        ImGui::PushFont(fSmall);
        DL()->PushClipRect(rp, rp + ImVec2(w - 6 * s, 50 * s), true);
        DL()->AddText(rp + ImVec2(12 * s, 28 * s), C(m.enabled ? MUTED : DIM),
                      ((m.enabled ? "" : "Off  ·  ") + macroSummary(m)).c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        if (running) statusDot(rp + ImVec2(w - 14 * s, 17 * s), GREEN, 3.5f * s);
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
        cardTitle(I_KEYBOARD, "No macros yet", "Click \"New macro\" and pick what it should do.");
        endCard();
        ImGui::EndChild();
        return;
    }
    ImGui::PushID(m->id);
    bool running = actions::macroRunning(m->id);

    // name, on/off switch, delete (the built-in macro can't be deleted)
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x - (m->builtIn ? 190 : 330) * s, 300 * s));
    ImGui::PushFont(fSemi);
    if (ImGui::InputText("##name", &m->name)) g_dirty = true;
    ImGui::PopFont();
    ImGui::SameLine();
    if (m->builtIn) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3 * s);
        chip("Built-in", ACCENT_TEXT);
        ImGui::SameLine();
    }
    if (running) chip("Running", GREEN);
    {
        float delW = m->builtIn ? 0 : 120 * s, gap = m->builtIn ? 0 : 14 * s;
        float right = ImGui::GetWindowContentRegionMax().x;
        const char* lbl = m->enabled ? "On" : "Off";
        ImGui::PushFont(fSemi);
        float lw = ImGui::CalcTextSize("Off").x;
        ImGui::SameLine(right - delW - gap - 40 * s - 8 * s - lw);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(V(m->enabled ? GREEN : MUTED), "%s", lbl);
        ImGui::PopFont();
        ImGui::SameLine(right - delW - gap - 40 * s);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6 * s);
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
            for (auto& p : app::cfg.profiles)
                for (auto& mk : p.mice)
                    for (auto& b : mk.second.bind)
                        if (b.second.act == Act::Macro && b.second.macro == id) b.second = Binding{};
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
    sectionHeader(1, (std::string("What it does  ·  ") + kindTitle(m->kind)).c_str());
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
        if (ImGui::SliderInt("##speed", &m->perSecond, 1, 30, m->kind == MacroKind::Clicker ? "%d clicks per second" : "%d presses per second"))
            rebuild = true;
        muted("10 per second is fast enough for game dialogue and still easy on the game.");
    }
    if (rebuild) {
        buildSteps(*m);
        g_dirty = true;
    }
    ImGui::Dummy(ImVec2(0, 10 * s));

    // (2) how it runs
    sectionHeader(2, "How it runs");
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
        ImGui::SetNextItemWidth(110 * s);
        if (ImGui::DragInt("##gap", &m->repeatGapMs, 1, 0, 10000, "%d ms")) g_dirty = true;
    }
    ImGui::Dummy(ImVec2(0, 10 * s));

    // (3) start / stop key
    sectionHeader(3, "Start / stop it with");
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
            if (ImGui::Button(I_CANCEL "##clearhk")) m->hotkeyVk = 0, m->hotkeyMods = 0, g_dirty = true;
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("No keyboard key");
        }
    }
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 130 * s);
    if (modCheckboxes(&m->hotkeyMods)) g_dirty = true;
    if (m->hotkeyVk && hooks::hotkeyTaken(m->id))
        textColored(fSmall, DANGER_TEXT, "Another app already uses %s. Pick a different key.", hotkeyName(m->hotkeyVk, m->hotkeyMods).c_str());
    else if (m->hotkeyVk)
        muted("Press %s in any app or game. F-keys like F8 work well because games rarely use them.",
              hotkeyName(m->hotkeyVk, m->hotkeyMods).c_str());
    else
        muted("Click the box and press the key you want, e.g. F8.");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Mouse button");
    ImGui::SameLine(130 * s);
    if (ImGui::Button(I_MOUSE "  Choose on the Buttons page")) g_page = P_BUTTONS, g_devPicked = true, g_devKind = DevKind::Mouse;

    // tips for repeating macros in games
    if ((m->kind == MacroKind::Clicker || m->kind == MacroKind::KeySpam) && m->mode != MacroMode::Once) {
        ImGui::Dummy(ImVec2(0, 10 * s));
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        ImGui::BeginGroup();
        ImGui::Indent(14 * s);
        ImGui::Dummy(ImVec2(0, 8 * s));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - 28 * s);
        textColored(fSemi, TEXT, I_INFO "  How to use it in a game");
        ImGui::PushFont(fSmall);
        ImGui::PushStyleColor(ImGuiCol_Text, V(TEXT_SOFT));
        ImGui::TextWrapped("1. Open the game and get to the conversation.");
        ImGui::TextWrapped("2. Point the mouse at an empty spot of the dialogue box (not on a choice).");
        ImGui::TextWrapped("3. Press %s to start, and %s again when you need to pick an answer.",
                           m->hotkeyVk ? hotkeyName(m->hotkeyVk, m->hotkeyMods).c_str() : "your key",
                           m->hotkeyVk ? hotkeyName(m->hotkeyVk, m->hotkeyMods).c_str() : "it");
        ImGui::PopStyleColor();
        if (!app::isAdmin && !m->builtIn) {
            ImGui::PushStyleColor(ImGuiCol_Text, V(AMBER));
            ImGui::TextWrapped("Games that run as administrator (Genshin Impact, Honkai: Star Rail, ...) ignore clicks from Plume "
                               "unless Plume runs as administrator too: Settings → Start with administrator rights.");
            ImGui::PopStyleColor();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, V(MUTED));
        ImGui::TextWrapped("Some games' rules don't allow auto-clickers; use it where it's allowed.");
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 6 * s));
        ImGui::Unindent(14 * s);
        ImGui::EndGroup();
        DL()->AddRect(p, ImVec2(p.x + w, ImGui::GetItemRectMax().y), C(ACCENT_BORDER), 10 * s, 0, 1.2f * s);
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
            muted("Plume switches to a game's profile when you open it, and back to Desktop when you leave. Last app in focus: %s",
                  fg.empty() ? "—" : fg.c_str());
        else
            muted("Automatic switching is off. Turn it on in Settings or the tray menu.");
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
        ImGui::InvisibleButton("##p", ImVec2(w, 50 * s));
        bool sel = g_selProfile == p.id, hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) g_selProfile = p.id;
        if (sel || hov) DL()->AddRectFilled(rp, rp + ImVec2(w, 50 * s), C(sel ? ACCENT_SUBTLE : CARD_HI), 10 * s);
        ImGui::PushFont(fSemi);
        DL()->PushClipRect(rp, rp + ImVec2(w - 26 * s, 50 * s), true);
        DL()->AddText(rp + ImVec2(12 * s, 7 * s), C(TEXT), p.name.c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        ImGui::PushFont(fSmall);
        std::string sub = i == 0 ? "Desktop & everything else" : (p.exes.empty() ? "No programs linked" : p.exes[0] + (p.exes.size() > 1 ? "  +" + std::to_string(p.exes.size() - 1) : ""));
        DL()->PushClipRect(rp, rp + ImVec2(w - 8 * s, 50 * s), true);
        DL()->AddText(rp + ImVec2(12 * s, 28 * s), C(MUTED), sub.c_str());
        DL()->PopClipRect();
        ImGui::PopFont();
        if (p.id == app::activeProfileId) statusDot(rp + ImVec2(w - 14 * s, 17 * s), GREEN, 3.5f * s);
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
    if (ImGui::InputText("##pname", &p->name)) g_dirty = true;
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, 8 * s));

    if (isDefault) {
        cardTitle(I_INFO, "Default profile", "Used on your desktop and in every program that doesn't have its own profile.");
    } else {
        cardTitle(I_GAME, "Programs", "This profile turns on while one of these programs is in focus.");
        if (p->exes.empty()) muted("No programs yet — add the game below.");
        int rm = -1;
        for (size_t i = 0; i < p->exes.size(); ++i) {
            ImGui::PushID((int)i);
            ImVec2 cp = ImGui::GetCursorScreenPos();
            std::string t = p->exes[i];
            ImVec2 ts = ImGui::CalcTextSize(t.c_str());
            float cw = ts.x + 52 * s, chh = 32 * s;
            if (ImGui::GetCursorPosX() + cw > ImGui::GetWindowContentRegionMax().x && i > 0) {
                ImGui::NewLine();
                cp = ImGui::GetCursorScreenPos();
            }
            DL()->AddRectFilled(cp, cp + ImVec2(cw, chh), C(FRAME), chh / 2);
            DL()->AddText(cp + ImVec2(14 * s, (chh - ts.y) / 2), C(TEXT), t.c_str());
            ImGui::SetCursorScreenPos(cp + ImVec2(cw - 30 * s, 4 * s));
            ImGui::PushStyleColor(ImGuiCol_Button, V(0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4 * s, 2 * s));
            if (ImGui::Button(I_CANCEL, ImVec2(24 * s, 24 * s))) rm = (int)i;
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
        if (accentButton(I_ADD "  Add running program")) {
            g_apps.clear();
            EnumWindows(enumWin, 0);
            std::sort(g_apps.begin(), g_apps.end(), [](auto& a, auto& b) { return a.exe < b.exe; });
            ImGui::OpenPopup("##running");
        }
        ImGui::SameLine();
        if (ImGui::Button(I_FOLDER "  Browse for .exe")) {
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
        bool enter = ImGui::InputTextWithHint("##typed", "or type game.exe", &typed, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("Add") || enter) && !typed.empty()) {
            addExe(*p, typed);
            typed.clear();
        }

        ImGui::SetNextWindowSize(ImVec2(440 * s, 380 * s), ImGuiCond_Appearing);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * s, 12 * s));
        if (ImGui::BeginPopup("##running")) {
            static std::string filter;
            ImGui::PushFont(fSemi);
            ImGui::TextUnformatted("Pick the game (start it first if it isn't listed)");
            ImGui::PopFont();
            ImGui::SetNextItemWidth(-1);
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::InputTextWithHint("##flt", "Search…", &filter);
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
    if (ImGui::Button(I_BOLT "  Edit DPI")) {
        g_editId = p->id;
        g_selStage = editSettings(*p).defaultStage;
        g_page = P_DPI, g_devPicked = true, g_devKind = DevKind::Mouse;
    }
    ImGui::SameLine();
    if (ImGui::Button(I_MOUSE "  Edit buttons")) {
        g_editId = p->id;
        g_page = P_BUTTONS, g_devPicked = true, g_devKind = DevKind::Mouse;
    }
    ImGui::SameLine();
    if (p->id != app::activeProfileId) {
        if (ImGui::Button(I_PLAY "  Use now")) {
            app::manualOverride = true;
            app::setActiveProfile(p->id, true);
        }
        ImGui::SameLine();
    }
    if (ImGui::Button(I_COPY "  Duplicate")) {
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
        if (dangerButton(I_DELETE "  Delete")) {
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

static void appearanceCard(float width) {
    Settings& st = app::cfg.s;
    beginCard("##appearance", ImVec2(width, 0));
    cardTitle(I_COLOR, "Appearance", "Theme and accent colour. Changes show instantly and are remembered.");

    ImGui::PushFont(fSemi);
    ImGui::TextUnformatted("Theme");
    ImGui::PopFont();
    int mode = st.theme;
    if (segmented("##thememode", {"System", "Light", "Dark", "OLED"}, &mode)) setTheme(mode, st.accent);
    if (st.theme == theme::System) muted("Follows Windows — currently %s.", T.light ? "light" : "dark");
    else if (st.theme == theme::Oled) muted("Pure black background for OLED screens.");
    ImGui::Dummy(ImVec2(0, 6 * s));

    ImGui::PushFont(fSemi);
    ImGui::TextUnformatted("Accent colour");
    ImGui::PopFont();
    struct Preset { const char* name; uint32_t rgb; };
    static const Preset presets[] = {
        {"Plume violet (default)", theme::kDefaultAccent}, {"Indigo", 0x6366F1}, {"Blue", 0x3B82F6}, {"Sky", 0x0EA5E9},
        {"Cyan", 0x06B6D4}, {"Teal", 0x14B8A6}, {"Green", 0x22C55E}, {"Lime", 0x84CC16}, {"Yellow", 0xEAB308},
        {"Orange", 0xF97316}, {"Red", 0xEF4444}, {"Pink", 0xEC4899},
    };
    float r = 12 * s, gap = 8 * s, right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    for (size_t i = 0; i < IM_ARRAYSIZE(presets); ++i) {
        const Preset& pr = presets[i];
        if (i > 0) {
            ImGui::SameLine(0, gap);
            if (ImGui::GetCursorScreenPos().x + r * 2 > right) ImGui::NewLine();
        }
        ImGui::PushID((int)i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##preset", ImVec2(r * 2, r * 2));
        bool hov = ImGui::IsItemHovered(), sel = st.accent == pr.rgb;
        if (ImGui::IsItemClicked()) setTheme(st.theme, pr.rgb);
        ImVec2 c = p + ImVec2(r, r);
        DL()->AddCircleFilled(c, r - (sel ? 3.5f * s : 0), C(pr.rgb), 28);
        if (theme::contrast(pr.rgb, CARD) < 1.6) DL()->AddCircle(c, r - (sel ? 3.5f * s : 0), C(BORDER), 28, 1.f);
        if (sel) DL()->AddCircle(c, r - 0.75f * s, C(TEXT), 28, 1.5f * s);
        else if (hov) DL()->AddCircle(c, r + 1.5f * s, C(TEXT, 120), 28, 1.f * s);
        if (sel) {
            ImGui::PushFont(fSmall);
            uint32_t mark = theme::contrast(0xFFFFFF, pr.rgb) >= theme::contrast(0x101114, pr.rgb) ? 0xFFFFFF : 0x101114;
            ImVec2 ts = ImGui::CalcTextSize(I_CHECK);
            DL()->AddText(c - ts / 2, C(mark), I_CHECK);
            ImGui::PopFont();
        }
        if (hov) ImGui::SetTooltip("%s  %s", pr.name, theme::toHex(pr.rgb).c_str());
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0, 2 * s));

    // custom colour: picker + hex field + reset
    float col[3] = {((st.accent >> 16) & 255) / 255.f, ((st.accent >> 8) & 255) / 255.f, (st.accent & 255) / 255.f};
    if (ImGui::ColorEdit3("##accentpick", col,
                          ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_PickerHueWheel |
                              ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoSidePreview))
        setTheme(st.theme, (uint32_t)std::lround(col[0] * 255) << 16 | (uint32_t)std::lround(col[1] * 255) << 8 |
                               (uint32_t)std::lround(col[2] * 255));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pick any colour");
    ImGui::SameLine(0, 8 * s);
    static std::string hex;
    static uint32_t hexOf = 0xFFFFFFFF;
    ImGuiID hexId = ImGui::GetID("##accenthex");
    if (ImGui::GetActiveID() != hexId && hexOf != st.accent) hex = theme::toHex(st.accent), hexOf = st.accent;
    ImGui::SetNextItemWidth(104 * s);
    bool typed = ImGui::InputText("##accenthex", &hex, ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_AutoSelectAll);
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
    if (ImGui::Button(I_REFRESH "  Reset to default")) setTheme(st.theme, theme::kDefaultAccent);
    ImGui::EndDisabled();
    if (!valid && !hex.empty()) textColored(fSmall, RED, "Use a hex colour like #7C5CFF.");

    // preview of what the accent does
    ImGui::Dummy(ImVec2(0, 4 * s));
    accentButton("Primary button");
    ImGui::SameLine(0, 12 * s);
    static bool demo = true;
    ImVec2 tp = ImGui::GetCursorPos();
    ImGui::SetCursorPosY(tp.y + (ImGui::GetFrameHeight() - 22 * s) / 2);
    toggle("##accentdemo", &demo);
    ImGui::SameLine(0, 12 * s);
    ImGui::SetCursorPosY(tp.y);
    ImGui::AlignTextToFramePadding();
    textColored(fSemi, ACCENT_TEXT, I_CHECK "  Selected");
    endCard();
}

static void pageSettings(const DeviceStatus& d) {
    ImGui::PushFont(fTitle);
    ImGui::TextUnformatted("Settings");
    ImGui::PopFont();
    muted("Plume " PLUME_VERSION " — a lightweight replacement for G HUB for Logitech mice.");
    ImGui::Dummy(ImVec2(0, 6 * s));
    float avail = ImGui::GetContentRegionAvail().x;
    float half = (avail - 14 * s) / 2;
    Settings& st = app::cfg.s;

    ImGui::BeginGroup();
    appearanceCard(half);
    ImGui::Dummy(ImVec2(0, 6 * s));
    beginCard("##startup", ImVec2(half, 0));
    cardTitle(I_POWER, "Startup");
    if (toggleRow("Start with Windows", "Plume starts quietly in the tray when you sign in.", &st.startWithWindows)) {
        g_dirty = true;
        app::applyAutostart();
    }
    if (toggleRow("Start minimized", "Opening Plume puts it straight in the tray. Click the tray icon to open the window.",
                  &st.startMinimized))
        g_dirty = true;
    if (toggleRow("Start with administrator rights",
                  "Needed for button remaps and macros inside games that run as administrator. Windows asks for permission once.",
                  &st.runAsAdmin)) {
        g_dirty = true;
        app::applyAutostart();
    }
    if (app::isAdmin) {
        chip("Running as administrator", GREEN);
    } else {
        if (ImGui::Button(I_SHIELD "  Restart as administrator")) restartAsAdmin();
    }
    endCard();
    ImGui::Dummy(ImVec2(0, 6 * s));
    beginCard("##behave", ImVec2(half, 0));
    cardTitle(I_GEAR, "Behaviour");
    if (toggleRow("Automatic game profiles", "Switch profiles when a linked game is in focus.", &st.autoSwitch)) {
        g_dirty = true;
        if (st.autoSwitch) {
            std::string fg = app::foregroundExe();
            app::cfg.s.autoSwitch = true;
            app::onForegroundExe(fg);
        }
    }
    if (toggleRow("On-screen popup", "Shows the new DPI or profile for a moment when it changes.", &st.osd)) g_dirty = true;
    if (toggleRow("Battery % in the tray icon", "The small icon next to the clock shows your mouse's battery level instead of the Plume logo.",
                  &st.trayBattery)) {
        g_dirty = true;
        app::refreshTray();
    }
    if (toggleRow("Keep running in the tray", "Closing this window keeps your settings working in the background.", &st.closeToTray))
        g_dirty = true;
    endCard();
    ImGui::EndGroup();

    ImGui::SameLine(0, 14 * s);
    ImGui::BeginGroup();
    beginCard("##device", ImVec2(half, 0));
    cardTitle(I_MOUSE, "Mouse");
    if (d.state == DeviceStatus::Connected) {
        ImGui::Text("%s", d.name.c_str());
        muted("Connected via %s", d.via.c_str());
        MouseModel cm = app::currentModel();
        muted("DPI %d \u2013 %d  \u00B7  polling up to %d Hz  \u00B7  %d extra button%s", cm.dpiMin(), cm.dpiMax(),
              cm.rates.empty() ? 1000 : cm.rates.back(), (int)cm.buttons.size(), cm.buttons.size() == 1 ? "" : "s");
        muted("Software mode: %s   \u00B7   HID++ features: %s", d.hostMode ? "on" : "n/a", d.features.c_str());
        if (app::cfg.models.size() > 1)
            muted("Plume remembers settings for %d mice. Each one gets its own DPI, polling rate and buttons.", (int)app::cfg.models.size());
    } else {
        muted(d.state == DeviceStatus::Waiting ? "Receiver found, mouse asleep or turned off." : "No Logitech mouse found yet.");
    }
    ImGui::Dummy(ImVec2(0, 4 * s));
    if (ImGui::Button(I_REFRESH "  Reconnect")) devmgr::post(devmgr::Cmd::Rescan, 1);
    ImGui::Dummy(ImVec2(0, 4 * s));
    if (toggleRow("Hand control back to the mouse on exit",
                  "When Plume closes, the mouse goes back to the profile saved in its own memory.", &st.restoreOnboard))
        g_dirty = true;
    muted("Quit G HUB before using Plume: both apps talking to the mouse at once makes settings jump around.");
    endCard();
    ImGui::Dummy(ImVec2(0, 6 * s));
    beginCard("##about", ImVec2(half, 0));
    cardTitle(I_INFO, "About");
    muted("Plume talks to your mouse directly with Logitech's HID++ protocol through the standard Windows driver. "
          "No Logitech software or extra drivers are needed.");
    ImGui::Dummy(ImVec2(0, 2 * s));
    if (ImGui::Button(I_FOLDER "  Open settings folder")) {
        std::wstring dir = configDir();
        ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    if (dangerButton(I_POWER "  Exit Plume")) app::requestQuit();
    endCard();
    ImGui::Dummy(ImVec2(0, 6 * s));
    beginCard("##updates", ImVec2(half, 0));
    cardTitle(I_REFRESH, "Updates", "Plume " PLUME_VERSION " \u00B7 new versions come straight from github.com/" PLUME_REPO);
    {
        updater::Status us = updater::status();
        bool busy = us.state == updater::State::Checking || us.state == updater::State::Downloading ||
                    us.state == updater::State::Installing;
        switch (us.state) {
            case updater::State::Idle: muted("Not checked yet."); break;
            case updater::State::Checking: textColored(fBody, MUTED, "Checking GitHub\u2026"); break;
            case updater::State::UpToDate: chip("You're up to date", GREEN); break;
            case updater::State::Available: chip(("Plume " + us.latest + " is available").c_str(), ACCENT_TEXT); break;
            case updater::State::Downloading: {
                textColored(fBody, TEXT, "Downloading Plume %s\u2026 %d%%", us.latest.c_str(), us.progress);
                ImVec2 p = ImGui::GetCursorScreenPos();
                float w = ImGui::GetContentRegionAvail().x, h = 6 * s;
                DL()->AddRectFilled(p, p + ImVec2(w, h), C(FRAME), h / 2);
                DL()->AddRectFilled(p, p + ImVec2(w * us.progress / 100.f, h), C(ACCENT), h / 2);
                ImGui::Dummy(ImVec2(w, h + 4 * s));
                break;
            }
            case updater::State::Installing: textColored(fBody, ACCENT_TEXT, "Installing \u2014 Plume restarts in a moment\u2026"); break;
            case updater::State::Error: break;
        }
        if (!us.error.empty() && (us.state == updater::State::Error || us.state == updater::State::Available))
            textColored(fSmall, DANGER_TEXT, "%s", us.error.c_str());
        ImGui::Dummy(ImVec2(0, 2 * s));
        bool canInstall = !us.latest.empty() && updater::isNewer(us.latest, PLUME_VERSION) && !busy;
        if (canInstall) {
            if (accentButton((I_REFRESH "  Update to " + us.latest).c_str())) updater::installNow();
            ImGui::SameLine();
            if (!us.pageUrl.empty() && ImGui::Button("What's new")) 
                ShellExecuteW(nullptr, L"open", toWide(us.pageUrl).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else {
            ImGui::BeginDisabled(busy);
            if (ImGui::Button(I_REFRESH "  Check for updates")) updater::checkNow();
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        if (ImGui::Button("What's new")) app::showWhatsNew = true;
        ImGui::Dummy(ImVec2(0, 4 * s));
        if (toggleRow("Update automatically",
                      "Installs new versions from GitHub by itself, only while you're not in a game. Plume restarts quietly in the tray.",
                      &st.autoUpdate))
            g_dirty = true;
    }
    endCard();
    ImGui::EndGroup();
}

// ---------------------------------------------------------------- what's new
static const char* kChangelog =
#include "changelog.inc"
    ;

static std::string stripBold(std::string t) {
    for (size_t p; (p = t.find("**")) != std::string::npos;) t.erase(p, 2);
    return t;
}

static void whatsNewWindow() {
    if (app::showWhatsNew.exchange(false)) ImGui::OpenPopup("##whatsnew");
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(560 * s, 520 * s));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24 * s, 20 * s));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14 * s);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, V(POPUP));
    if (ImGui::BeginPopupModal("##whatsnew", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        if (g_logo) {
            ImGui::Image((ImTextureID)(intptr_t)g_logo, ImVec2(40, 40) * s);
            ImGui::SameLine(0, 14 * s);
        }
        ImGui::BeginGroup();
        ImGui::PushFont(fTitle);
        ImGui::TextUnformatted("What's new in Plume " PLUME_VERSION);
        ImGui::PopFont();
        muted("You're on the latest version. Here's what changed.");
        ImGui::EndGroup();
        ImGui::Dummy(ImVec2(0, 6 * s));
        ImGui::BeginChild("##cl", ImVec2(0, -48 * s), 0, ImGuiWindowFlags_NoBackground);
        std::string all = kChangelog;
        size_t pos = 0;
        int versions = 0;
        while (pos < all.size()) {
            size_t e = all.find('\n', pos);
            if (e == std::string::npos) e = all.size();
            std::string line = all.substr(pos, e - pos);
            pos = e + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("## ", 0) == 0) {
                ++versions;
                if (versions > 1) ImGui::Dummy(ImVec2(0, 10 * s));
                bool current = versions == 1;
                ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::PushFont(fSemi);
                std::string v = "Plume " + line.substr(3);
                ImGui::PushStyleColor(ImGuiCol_Text, V(current ? ACCENT_TEXT : TEXT));
                ImGui::TextUnformatted(v.c_str());
                ImGui::PopStyleColor();
                ImGui::PopFont();
                if (current) {
                    ImGui::SameLine(0, 10 * s);
                    chip("New", GREEN);
                }
                (void)p;
            } else if (line.rfind("- ", 0) == 0) {
                ImVec2 p = ImGui::GetCursorScreenPos();
                DL()->AddCircleFilled(p + ImVec2(6 * s, ImGui::GetFontSize() * 0.55f), 2.5f * s, C(versions == 1 ? ACCENT_TEXT : DIM), 10);
                ImGui::SetCursorScreenPos(p + ImVec2(18 * s, 0));
                ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 4 * s);
                ImGui::PushStyleColor(ImGuiCol_Text, V(versions == 1 ? TEXT : TEXT_NAV));
                ImGui::TextWrapped("%s", stripBold(line.substr(2)).c_str());
                ImGui::PopStyleColor();
                ImGui::PopTextWrapPos();
            }
        }
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0, 4 * s));
        if (accentButton("Got it", ImVec2(140 * s, 0))) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ImGui::Button("All releases on GitHub"))
            ShellExecuteW(nullptr, L"open", L"https://github.com/" PLUME_REPO_W L"/releases", nullptr, nullptr, SW_SHOWNORMAL);
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// ---------------------------------------------------------------- window chrome
static float g_capH = 44;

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
        ImGui::InvisibleButton("##wb", ImVec2(bw, bh));
        ImGui::PopID();
        bool hov = ImGui::IsItemHovered();
        if (hov) dl->AddRectFilled(a, a + ImVec2(bw, bh), i == 1 ? C(0xC42B1C) : C(HOVER_OVL, HOVER_A + 8));
        ImGui::PushFont(fSmall);
        ImVec2 ts = ImGui::CalcTextSize(ic[i]);
        dl->AddText(a + (ImVec2(bw, bh) - ts) / 2 - ImVec2(0, 2 * s), C(hov ? (i == 1 ? 0xFFFFFF : TEXT) : MUTED), ic[i]);
        ImGui::PopFont();
        if (ImGui::IsItemClicked()) {
            if (i == 0) ShowWindow(g_hwnd, SW_MINIMIZE);
            else g_running = false;
        }
    }
}

static void drawFrame() {
    DeviceStatus d;
    {
        std::lock_guard<std::mutex> lk(app::devMx);
        d = app::dev;
        g_kbStatus = app::keyboards;
        g_wheelStatus = app::wheels;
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
    if (app::currentStage != g_lastStage) {
        g_lastStage = app::currentStage;
        if (Profile* p = app::profileById(g_editId))
            if (editingLive(*p)) g_selStage = std::clamp(g_lastStage, 0, (int)editSettings(*p).stages.size() - 1);
    }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("##root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    float sbW = 224 * s;
    ImDrawList* dl = DL();
    dl->AddRectFilled(vp->Pos, vp->Pos + ImVec2(sbW, vp->Size.y), C(SIDEBAR));
    dl->AddLine(vp->Pos + ImVec2(sbW, 0), vp->Pos + ImVec2(sbW, vp->Size.y), C(DIVIDER), 1);
    // accent glow at top
    dl->AddRectFilledMultiColor(vp->Pos + ImVec2(sbW, 0), vp->Pos + ImVec2(vp->Size.x, 3 * s), C(ACCENT, 200), C(T.accent2, 200),
                                C(T.accent2, 0), C(ACCENT, 0));

    sidebar(d, sbW, vp->Size.y);

    float pad = 30 * s;
    ImGui::SetCursorPos(ImVec2(sbW + pad, g_capH * s));
    ImGui::BeginChild("##content", ImVec2(vp->Size.x - sbW - pad * 2 + 10 * s, vp->Size.y - g_capH * s - 20 * s), 0,
                      ImGuiWindowFlags_NoBackground);
    ImGui::PushFont(fBody);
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
    windowButtons();
    ImGui::PushFont(fBody);
    whatsNewWindow();
    ImGui::PopFont();
    ImGui::End();
}

// ---------------------------------------------------------------- Win32
static COLORREF ref(uint32_t c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); }

// Native window chrome follows the theme: dark/light DWM frame and the Windows 11 border colour.
static void applyWindowTheme() {
    if (!g_hwnd) return;
    BOOL dark = T.light ? FALSE : TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    COLORREF border = ref(T.mode == theme::Oled ? T.border : T.light ? T.border : T.divider);
    DwmSetWindowAttribute(g_hwnd, 34 /*DWMWA_BORDER_COLOR (Windows 11)*/, &border, sizeof(border));
}

// The theme changed (Settings, or Windows switched light/dark while on "System"): swap the tokens and
// ImGui's style colours between frames. Nothing else is rebuilt.
static bool syncTheme() {
    uint32_t gen = theme::generation();
    if (gen == g_themeGen) return false;
    g_themeGen = gen;
    loadTheme();
    applyStyle();
    applyWindowTheme();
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

static LRESULT WINAPI wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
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
            int sbW = (int)(224 * s);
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
            if (lp && lstrcmpiW((LPCWSTR)lp, L"ImmersiveColorSet") == 0) theme::systemChanged();
            break;
        case WM_GETMINMAXINFO: {
            auto* mm = (MINMAXINFO*)lp;
            mm->ptMinTrackSize.x = (LONG)(940 * s);
            mm->ptMinTrackSize.y = (LONG)(640 * s);
            return 0;
        }
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) return 0;
            g_resizeW = LOWORD(lp);
            g_resizeH = HIWORD(lp);
            return 0;
        case WM_DPICHANGED: {
            s = HIWORD(wp) / 96.f;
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
    loadTheme();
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
    s = GetDpiForWindow(g_hwnd) / 96.f;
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
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    buildFonts();
    applyStyle();
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    g_logo = iconTexture((int)(64 * std::max(1.f, s)));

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
            DWORD timeout = IsIconic(g_hwnd) ? INFINITE : (io.WantTextInput || hooks::isRecording() ? 100 : 500);
            DWORD w = MsgWaitForMultipleObjects(2, hs, FALSE, timeout, QS_ALLINPUT);
            if (w == WAIT_OBJECT_0) {
                if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
                SetForegroundWindow(g_hwnd);
            } else if (w == WAIT_OBJECT_0 + 1) {
                break;
            }
            framesLeft = 2;
        }
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            framesLeft = 3;
        }
        if (!g_running) break;
        if (IsIconic(g_hwnd)) {
            framesLeft = 0;
            continue;
        }
        if (g_resizeW && g_resizeH) {
            cleanupRT();
            g_sc->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0);
            g_resizeW = g_resizeH = 0;
            createRT();
        }
        if (g_rebuildFonts) {
            g_rebuildFonts = false;
            ImGui_ImplDX11_InvalidateDeviceObjects();
            buildFonts();
            applyStyle();
        }
        if (syncTheme()) framesLeft = std::max(framesLeft, 2);
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        {
            std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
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
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_sc->Present(1, 0);
        --framesLeft;
        if (ImGui::IsAnyItemActive() || g_capture.type) framesLeft = std::max(framesLeft, 1);
    }

    if (hooks::isRecording()) hooks::stopRecording();
    g_capture = {};
    ImGui_ImplDX11_Shutdown();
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
