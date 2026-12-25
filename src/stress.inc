// Stress test (only in the stress build: tests/build_stress.sh defines PLUME_STRESS; never in Plume.exe).
// Drives the real window as fast as it can draw for a few thousand frames: page and Settings page switching,
// Settings search, style / background / glow / strength / accent spam, zoom, window resizes, simulated DPI changes,
// hundreds of profiles and macros, macros running, profile switching through the tray commands and Settings asked
// for from the tray. Then it sits idle and counts the frames drawn and the CPU used. It logs frame times, memory,
// handles, GDI/USER objects and the size of every per-widget cache, plus any failed ImGui check, to stress.log in
// the settings folder, then quits.

static FILE* g_stressLog = nullptr;

namespace stress {
static int frame = 0, phase = 0;  // 0 chaos, 1 idle, 2 done
static const int kChaosFrames = (getenv("PLUME_CHAOS") ? atoi(getenv("PLUME_CHAOS")) : 4000);
static std::mt19937 rng(12345);
static LARGE_INTEGER freq, last;
static std::vector<double> ms;
static std::atomic<int> idleStage{0};  // 1: settled, idle starts; 2: 20 s later (set by a timer thread)
static ULONG64 idleCpu0 = 0;
static int idleFrames = 0;
static float pendingDpi = 0.f;
static int macroBase = 0;
static bool noFonts = getenv("PLUME_STRESS_NOFONT") && *getenv("PLUME_STRESS_NOFONT");  // a run without zoom and DPI changes
static int wakes[3], animFrames, activeFrames;
static std::unordered_map<UINT, int> msgs;
static void noteWake(int k) { if (phase == 1 && idleCpu0) ++wakes[k]; }
static void noteMsg(UINT m) { if (phase == 1 && idleCpu0) ++msgs[m]; }
static void noteFrame(bool anim, bool active) { if (phase == 1 && idleCpu0) animFrames += anim, activeFrames += active; }

static int rnd(int n) { return (int)(rng() % (unsigned)n); }
static ULONG64 cpuTime() {
    FILETIME c, e, k, u;
    GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    return (((ULONG64)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONG64)u.dwHighDateTime << 32) | u.dwLowDateTime);
}
static void snapshot(const char* tag) {
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof pm;
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pm, sizeof pm);
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    fprintf(g_stressLog, "[%s] frame %d  private %.1f MB  working set %.1f MB  handles %lu  GDI %lu  USER %lu  tweens %d  row heights %d  nav pills %d  fonts %d\n",
            tag, frame, pm.PrivateUsage / 1048576.0, pm.WorkingSetSize / 1048576.0, handles,
            GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS), GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS),
            (int)g_tw.size(), (int)g_rowHeight.size(), (int)g_navPill.size(), ImGui::GetIO().Fonts->Fonts.Size);
    fflush(g_stressLog);
}
static void setup() {
    std::wstring path = configDir() + L"\\stress.log";
    g_stressLog = _wfopen(path.c_str(), L"w");
    ::g_stressAssertLog = g_stressLog;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    // lots of data: 300 game profiles and 300 macros (40 of them key spammers on F24, which nothing uses)
    std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
    for (int i = 0; i < 300; ++i) {
        Profile p = app::cfg.profiles.empty() ? Profile{} : app::cfg.profiles[0];
        p.id = app::cfg.nextId++;
        p.name = "Stress profile " + std::to_string(i) + " with a fairly long name to wrap";
        app::cfg.profiles.push_back(p);
    }
    macroBase = app::cfg.nextId;
    for (int i = 0; i < 300; ++i) {
        Macro m = makeTemplate(i < 40 ? MacroKind::KeySpam : (MacroKind)(i % 3 + 1), app::cfg.nextId++);
        m.name = "Stress macro " + std::to_string(i);
        if (m.kind == MacroKind::KeySpam || m.kind == MacroKind::Combo) m.keyVk = VK_F24;
        if (m.kind == MacroKind::Clicker) m.kind = MacroKind::KeySpam, m.keyVk = VK_F24;  // no real clicks
        buildSteps(m);
        app::cfg.macros.push_back(m);
    }
    fprintf(g_stressLog, "Plume stress test%s: %d profiles, %d macros\n", noFonts ? " (no zoom or DPI changes)" : "", (int)app::cfg.profiles.size(), (int)app::cfg.macros.size());
    snapshot("start");
}
static const char* kWords[] = {"glass", "theme", "tray", "update", "mouse", "zoom", "x", "", "exit", "osd", "glow strength", "zzz"};
// Demo mode (PLUME_DEMO=1): no chaos. A made-up connected mouse, and the page PLUME_PAGE (a Page number) open,
// so pages that need a device can be rendered and measured.
static bool demo = getenv("PLUME_DEMO") && *getenv("PLUME_DEMO");
static bool demoUnplugged = false;  // the wheel isn't connected
static void demoStep() {
    // the made-up mouse reports the DPI of the active stage, as a real one does (so the header and pills agree)
    int demoDpi = 1600;
    {
        MouseSettings ms = app::activeSettings();
        int st = app::currentStage;
        if (st >= 0 && st < (int)ms.stages.size()) demoDpi = ms.stages[st];
    }
    {
        std::lock_guard<std::mutex> lk(app::devMx);
        DeviceStatus& d = app::dev;
        d.state = DeviceStatus::Connected, d.name = "SUPERLIGHT", d.via = "LIGHTSPEED receiver";
        d.battery = 87, d.charging = false, d.currentDpi = demoDpi, d.currentHz = 1000, d.hasDpi = d.hasRate = true;
        d.hostMode = true, d.hasBattery = true, d.rates = {125, 250, 500, 1000, 2000, 4000, 8000};
        if (app::keyboards.empty()) {
            KeyboardStatus k;
            k.key = "G915 TKL", k.connected = true, k.via = "LIGHTSPEED receiver", k.battery = 64, k.hasBattery = true, k.lightingOwned = true;
            app::keyboards.push_back(k);
        }
        if (app::wheels.empty()) {
            WheelStatus w;
            w.key = "G29", w.connected = true;
            app::wheels.push_back(w);
        }
        app::wheels[0].connected = !demoUnplugged;
    }
    static bool once = false;
    if (!once) {
        once = true;
        LightCaps lc;
        lc.feature = 0x8071, lc.brightnessMax = 100;
        lc.zones = {{0, 1, {FX_OFF, FX_STATIC, FX_CYCLE, FX_WAVE, FX_BREATHE, FX_RIPPLE}}, {1, 2, {FX_OFF, FX_STATIC, FX_CYCLE, FX_BREATHE}}};
        MouseModel mm = genericModel();
        mm.key = "G502 X PLUS", mm.light = lc;
        app::onMouseConnected(mm);
        mm.key = "SUPERLIGHT", mm.light = {}, mm.rates = {125, 250, 500, 1000};
        app::onMouseConnected(mm);
        KeyboardModel km;
        km.key = "G915 TKL", km.family = "tkl", km.gkeys = 5, km.mkeys = 3, km.mr = true, km.fnInvert = true, km.hasBattery = true;
        km.rates = {125, 250, 500, 1000}, km.light = lc, km.light.perKey = true;
        for (int i = 4; i < 112; ++i) km.light.keyIds.push_back(i);
        app::onKeyboardConnected(km);
        WheelModel wm;
        wm.key = "G29", wm.family = "g29", wm.range = wm.autocenter = wm.leds = wm.gain = true, wm.buttons = 24, wm.axes = 4;
        app::onWheelConnected(wm);
        const char* pg = getenv("PLUME_PAGE");
        if (pg && *pg) g_page = atoi(pg), g_devPicked = true, g_devKind = DevKind::Mouse;
        const char* cat = getenv("PLUME_SETCAT");
        if (cat && *cat) g_setCat = atoi(cat);
        for (auto& p : app::cfg.profiles) g_editMouse = "SUPERLIGHT", editSettings(p);
        std::lock_guard<std::recursive_mutex> lk(app::cfgMx);
        if (app::cfg.macros.size() < 3)
            for (int i = 0; i < 12; ++i) {
                Macro m = makeTemplate((MacroKind)(i % 3 + 1), app::cfg.nextId++);
                m.name = "Macro " + std::to_string(i + 1);
                buildSteps(m);
                app::cfg.macros.push_back(m);
            }
        for (int i = 0; i < 8; ++i) {
            Profile p = app::cfg.profiles[0];
            p.id = app::cfg.nextId++;
            p.name = "Game " + std::to_string(i + 1);
            app::cfg.profiles.push_back(p);
        }
        if (!app::cfg.macros.empty()) g_selMacro = app::cfg.macros.back().id;
        if (!getenv("PLUME_TOUR")) app::osd(L"Game 2  \u00B7  1600 DPI");
    }
}
// Tour (PLUME_TOUR=<script file>, with PLUME_DEMO=1): plays a script on a clock that steps a fixed amount per frame,
// however slowly the frames are drawn, and saves chosen frames as pictures, so animations can be looked at frame by
// frame and turned into a video. One command per line; "at" times are seconds after the line before:
//   out <folder>          where pictures go                 fps <n>            frames per second (default 60)
//   page <n> / cat <n>    open a page / a Settings page     theme dark|oled|glass    background 0|1
//   move <x> <y> <secs>   glide the pointer there (unscaled px from the window's top left)
//   size <w> <h>          resize the window                  unplug on|off      the wheel
//   rclick                a right click
//   down / up             the left button                   wheel <notches>    search <text>
//   wait <secs>           let time pass                     shot <name>        save this frame as <name>.png
//   device <m|k|w> [key]  whose pages to show           stage on|off       the tray stage instead of the window
//   tray on|off           open / close the tray menu there
//   popup <text>          the small on-screen message (on the tray stage; empty: it leaves)
//   film on|off           save every frame as f00001.jpg…   cursor on|off      draw a pointer in the picture
//   quit
static bool tour = getenv("PLUME_TOUR") && *getenv("PLUME_TOUR");
struct Tour {
    std::vector<std::string> lines;
    size_t at = 0;
    double wait = 0, dt = 1 / 60.0, clock = 0;
    ImVec2 pos{-50, -50}, from, to;
    double moveT = 0, moveD = 0;
    bool down = false, film = false, cursor = false, saveNow = false;
    bool stage = false;  // the tray menu's stage: a plain backdrop, the menu and the popup on it
    int right = 0;       // frames left of a right click
    int press = 0;       // the button went down (1) or up (-1) this frame
    std::string out = ".", shot;
    int filmNo = 0;
};
static Tour tr;
static void saveBackbuffer(const std::string& path, bool jpg) {
    ID3D11Texture2D *bb = nullptr, *st = nullptr;
    if (FAILED(g_sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) return;
    D3D11_TEXTURE2D_DESC d;
    bb->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ, d.MiscFlags = 0;
    g_dev->CreateTexture2D(&d, nullptr, &st);
    g_ctx->CopyResource(st, bb);
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) {
        std::vector<BYTE> px(d.Width * d.Height * 3);  // BGR
        UINT outW = d.Width, outH = d.Height;
        bool bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM;
        for (UINT y = 0; y < d.Height; ++y) {
            const BYTE* s0 = (const BYTE*)m.pData + y * m.RowPitch;
            BYTE* o = &px[y * d.Width * 3];
            for (UINT x = 0; x < d.Width; ++x, s0 += 4, o += 3) o[0] = s0[bgra ? 0 : 2], o[1] = s0[1], o[2] = s0[bgra ? 2 : 0];
        }
        static IWICImagingFactory* f = nullptr;
        if (!f) CoInitializeEx(nullptr, COINIT_MULTITHREADED), CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
        // PLUME_FAKEDESK: the window over a picture of a desktop, as Windows would compose it (premultiplied alpha)
        static std::vector<BYTE> desk;
        static UINT deskW = 0, deskH = 0;
        if (desk.empty() && f && getenv("PLUME_FAKEDESK")) {
            std::string from = getenv("PLUME_FAKEDESK");
            std::wstring wf(from.begin(), from.end());
            IWICBitmapDecoder* dec = nullptr;
            IWICBitmapFrameDecode* one = nullptr;
            IWICFormatConverter* cv = nullptr;
            if (SUCCEEDED(f->CreateDecoderFromFilename(wf.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
                SUCCEEDED(dec->GetFrame(0, &one)) && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
                SUCCEEDED(cv->Initialize(one, GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                cv->GetSize(&deskW, &deskH);
                desk.resize((size_t)deskW * deskH * 3);
                cv->CopyPixels(nullptr, deskW * 3, (UINT)desk.size(), desk.data());
            }
            if (cv) cv->Release();
            if (one) one->Release();
            if (dec) dec->Release();
        }
        if (!desk.empty() && deskW >= d.Width && deskH >= d.Height) {
            std::vector<BYTE> all = desk;
            UINT ox = (deskW - d.Width) / 2, oy = (deskH - d.Height) / 2;
            for (UINT y = 0; y < d.Height; ++y) {
                const BYTE* s0 = (const BYTE*)m.pData + y * m.RowPitch;
                BYTE* o = &all[((size_t)(y + oy) * deskW + ox) * 3];
                for (UINT x = 0; x < d.Width; ++x, s0 += 4, o += 3) {
                    int k = g_see > 0.f ? 255 - s0[3] : 0;
                    for (int c = 0; c < 3; ++c) o[c] = (BYTE)std::min(255, px[((size_t)y * d.Width + x) * 3 + c] + o[c] * k / 255);
                }
            }
            px.swap(all);
            outW = deskW, outH = deskH;
        }
        g_ctx->Unmap(st, 0);
        IWICStream* s1 = nullptr;
        IWICBitmapEncoder* e = nullptr;
        IWICBitmapFrameEncode* fr = nullptr;
        IPropertyBag2* bag = nullptr;
        std::wstring w(path.begin(), path.end());
        if (f && SUCCEEDED(f->CreateStream(&s1)) && SUCCEEDED(s1->InitializeFromFilename(w.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(f->CreateEncoder(jpg ? GUID_ContainerFormatJpeg : GUID_ContainerFormatPng, nullptr, &e)) &&
            SUCCEEDED(e->Initialize(s1, WICBitmapEncoderNoCache)) && SUCCEEDED(e->CreateNewFrame(&fr, &bag))) {
            if (jpg && bag) {
                PROPBAG2 o{};
                o.pstrName = (LPOLESTR)L"ImageQuality";
                VARIANT v;
                VariantInit(&v);
                v.vt = VT_R4, v.fltVal = 0.95f;
                bag->Write(1, &o, &v);
            }
            fr->Initialize(bag);
            fr->SetSize(outW, outH);
            WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
            fr->SetPixelFormat(&pf);
            fr->WritePixels(outH, outW * 3, (UINT)px.size(), px.data());
            fr->Commit(), e->Commit();
        }
        if (bag) bag->Release();
        if (fr) fr->Release();
        if (e) e->Release();
        if (s1) s1->Release();
    }
    st->Release(), bb->Release();
}
// before ImGui::NewFrame: the fixed clock and the scripted pointer
static void tourInput() {
    if (!tour) return;
    if (tr.lines.empty()) {
        std::ifstream f(getenv("PLUME_TOUR"));
        for (std::string l; std::getline(f, l);)
            if (!l.empty() && l[0] != '#') tr.lines.push_back(l);
        tr.lines.push_back("quit");
        tr.wait = 1.0;
    }
    ImGuiIO& io = ImGui::GetIO();
    io.DeltaTime = (float)tr.dt;
    tr.clock += tr.dt;
    GImGui->InputEventsQueue.clear();
    bool wasDown = tr.down;
    tr.press = 0;
    if (tr.moveD > 0) {
        tr.moveT = std::min(tr.moveD, tr.moveT + tr.dt);
        float k = (float)(tr.moveT / tr.moveD);
        k = k * k * (3 - 2 * k);
        tr.pos = tr.from + (tr.to - tr.from) * k;
        if (tr.moveT >= tr.moveD) tr.moveD = 0;
    }
    tr.wait -= tr.dt;
    while (tr.wait <= 0 && tr.moveD <= 0 && tr.at < tr.lines.size() && !tr.saveNow) {
        std::istringstream in(tr.lines[tr.at++]);
        std::string c, a;
        in >> c;
        if (c == "wait") { double w; in >> w; tr.wait = w; }
        else if (c == "out") in >> tr.out;
        else if (c == "fps") { double n; in >> n; tr.dt = 1 / n; }
        else if (c == "page") { int n; in >> n; g_page = n; if (n != P_HOME) g_devPicked = true; }
        else if (c == "cat") { int n; in >> n; g_page = P_SETTINGS, g_setCat = n, g_setSub = 0; }
        else if (c == "theme") { in >> a; setTheme(theme::modeFromName(a), app::cfg.s.accent); }
        else if (c == "background") { int n; in >> n; setBackdrop(n); }
        else if (c == "see") { int n; in >> n; app::cfg.s.seeThrough = n; }
        else if (c == "move") { double w; in >> tr.to.x >> tr.to.y >> w; tr.from = tr.pos, tr.moveT = 0, tr.moveD = std::max(w, tr.dt); }
        else if (c == "down") { tr.down = true; tr.press = 1; tr.wait = tr.dt; }
        else if (c == "up") { tr.down = false; tr.press = -1; tr.wait = tr.dt; }
        else if (c == "rclick") { tr.right = 2; tr.wait = tr.dt * 3; }
        else if (c == "unplug") { in >> a; demoUnplugged = a == "on"; }
        else if (c == "size") { int w, h; in >> w >> h; SetWindowPos(g_hwnd, nullptr, 0, 0, (int)(w * s), (int)(h * s), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); }
        else if (c == "zoom") { int n; in >> n; zoomTo(n); }
        else if (c == "wheel") { float n; in >> n; g_wheel += n; }
        else if (c == "search") { std::getline(in >> std::ws, a); g_setSearch = a; }
        else if (c == "device") {
            in >> a >> std::ws;
            std::string key;
            std::getline(in, key);
            g_devPicked = true, g_devKind = a == "k" ? DevKind::Keyboard : a == "w" ? DevKind::Wheel : DevKind::Mouse;
            if (!key.empty()) (a == "k" ? g_editKbd : a == "w" ? g_editWheel : g_editMouse) = key;
        } else if (c == "stage") { in >> a; tr.stage = a == "on"; }
        else if (c == "tray") { in >> a; flyout::demoMenu(a == "on", s); }
        else if (c == "popup") { std::getline(in >> std::ws, a); flyout::demoPopup(toWide(a), s); }
        else if (c == "film") { in >> a; tr.film = a == "on"; }
        else if (c == "cursor") { in >> a; tr.cursor = a == "on"; }
        else if (c == "shot") { in >> tr.shot; tr.saveNow = true; }
        else if (c == "quit") app::requestQuit();
    }
    if (tr.stage) io.AddMousePosEvent(-50, -50);
    else {
        io.AddMousePosEvent(tr.pos.x * s, tr.pos.y * s);
        if (wasDown != tr.down) io.AddMouseButtonEvent(0, tr.down);
        if (tr.right > 0) io.AddMouseButtonEvent(1, --tr.right > 0);
    }
    g_animating = true;
}
// a picture the tray code painted (premultiplied), shown through a texture that is replaced every frame
static void demoImage(ImDrawList* fg, const flyout::DemoImage& d, ImVec2 p, int slot) {
    static ID3D11ShaderResourceView* srv[2] = {};
    if (srv[slot]) srv[slot]->Release(), srv[slot] = nullptr;
    if (!d.px || !d.w) return;
    std::vector<uint32_t> px(d.px, d.px + (size_t)d.w * d.h);
    for (uint32_t& v : px) {  // to straight alpha, as ImGui blends
        uint32_t a = v >> 24;
        if (!a) continue;
        auto ch = [&](int sh) { return std::min(255u, ((v >> sh) & 255) * 255 / a) << sh; };
        v = a << 24 | ch(16) | ch(8) | ch(0);
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = d.w, td.Height = d.h, td.MipLevels = td.ArraySize = 1, td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1, td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd{px.data(), (UINT)d.w * 4, 0};
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(g_dev->CreateTexture2D(&td, &sd, &tex))) return;
    g_dev->CreateShaderResourceView(tex, nullptr, &srv[slot]);
    tex->Release();
    fg->AddImage((ImTextureID)(intptr_t)srv[slot], p, p + ImVec2((float)d.w, (float)d.h), {}, {1, 1}, IM_COL32(255, 255, 255, (int)(255 * d.alpha + 0.5f)));
}
static void tourStage() {
    if (!tr.stage) return;
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    ImVec2 sz = ImGui::GetIO().DisplaySize;
    // a quiet dusk behind them, so the menu's edges and shadow can be judged
    fg->AddRectFilledMultiColor({}, sz, IM_COL32(58, 66, 84, 255), IM_COL32(38, 44, 60, 255), IM_COL32(20, 23, 32, 255), IM_COL32(33, 37, 50, 255));
    static ID3D11ShaderResourceView* wall = nullptr;  // PLUME_WALL: the same wallpaper the glass shows, on the "desktop"
    if (!wall && getenv("PLUME_WALL")) {
        backdrop::Image im = backdrop::demoRaw();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = im.w, td.Height = im.h, td.MipLevels = td.ArraySize = 1, td.Format = DXGI_FORMAT_B8G8R8X8_UNORM;
        td.SampleDesc.Count = 1, td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd{im.px.data(), (UINT)im.w * 4, 0};
        ID3D11Texture2D* tex = nullptr;
        if (im.w && SUCCEEDED(g_dev->CreateTexture2D(&td, &sd, &tex))) {
            g_dev->CreateShaderResourceView(tex, nullptr, &wall);
            tex->Release();
        }
    }
    if (wall) fg->AddImage((ImTextureID)(intptr_t)wall, {}, sz);
    flyout::demoStage((int)sz.x, (int)sz.y, s);
    static ImVec2 at;
    flyout::DemoImage m = flyout::demoMenuFrame((float)tr.dt, tr.pos.x * s - at.x, tr.pos.y * s - at.y, tr.press);
    if (m.px) at = ImFloor(ImVec2((sz.x - m.w) / 2, (sz.y - m.h) / 2));
    demoImage(fg, m, at, 0);
    flyout::DemoImage p = flyout::demoPopupFrame((float)tr.dt);
    demoImage(fg, p, ImFloor(ImVec2((sz.x - p.w) / 2, sz.y - p.h - 20 * s)), 1);
}
static void tourPointer() {  // after drawFrame: a pointer, for the video
    if (tour) tourStage();
    if (!tour || !tr.cursor) return;
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    ImVec2 p = tr.pos * s;
    const ImVec2 pts[] = {{0, 0}, {12.4f, 12}, {6.9f, 12.2f}, {9.6f, 18}, {6.9f, 19.2f}, {4.2f, 13.2f}, {0, 17}};  // clockwise
    ImVec2 q[7];
    for (int i = 0; i < 7; ++i) q[i] = p + pts[i] * s;
    fg->AddConcavePolyFilled(q, 7, IM_COL32(255, 255, 255, 255));
    fg->AddPolyline(q, 7, IM_COL32(0, 0, 0, 220), ImDrawFlags_Closed, 1.2f * s);
}
static void tourSave() {  // after the frame is drawn, before it is presented
    if (!tour) return;
    if (tr.film) {
        char n[32];
        snprintf(n, sizeof n, "\\f%05d.jpg", ++tr.filmNo);
        saveBackbuffer(tr.out + n, true);
    }
    if (tr.saveNow) saveBackbuffer(tr.out + "\\" + tr.shot + ".png", false), tr.saveNow = false;
}
// milliseconds for the theme's cross-fade: the tour's clock while one plays
static ULONGLONG ticks() { return tour ? (ULONGLONG)(tr.clock * 1000) + 1 : GetTickCount64(); }

// one frame of chaos, before drawFrame
static void frameStep() {
    if (demo) {
        demoStep();
        return;
    }
    if (frame == 0) setup();
    ++frame;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    double dt = (now.QuadPart - last.QuadPart) * 1000.0 / freq.QuadPart;
    last = now;
    if (phase == 0) {
        if (frame > 2) ms.push_back(dt);
        g_animating = true;  // never wait: draw as fast as possible
        int r = rnd(100);
        static const int pages[] = {P_HOME, P_MACROS, P_PROFILES, P_SETTINGS, P_SETTINGS, P_DPI, P_BUTTONS};
        if (r < 12) g_page = pages[rnd(7)];
        else if (r < 22) g_page = P_SETTINGS, g_setCat = rnd(SC_COUNT), g_setSub = rnd(6) == 0;
        else if (r < 28) g_setSearch = kWords[rnd(12)];
        else if (r < 31) setTheme(styleMode(rnd(3)), app::cfg.s.accent);
        else if (r < 34) setBackdrop(rnd(2));
        else if (r < 38) {
            theme::setGlow(app::cfg.s.glow = rnd(141));
            theme::setStrength(app::cfg.s.strength = rnd(151));
            app::cfg.s.seeThrough = rnd(3) ? rnd(91) : 0;
        } else if (r < 40) setTheme(app::cfg.s.theme, (uint32_t)(rng() & 0xFFFFFF));
        else if (r < 43 && !noFonts) zoomTo(kZoomSteps[rnd(IM_ARRAYSIZE(kZoomSteps))]);
        else if (r < 46) {
            int w = 900 + rnd(900), h = 600 + rnd(500);
            SetWindowPos(g_hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        } else if (r < 47 && !noFonts) {
            static const float d[] = {1.f, 1.25f, 1.5f, 2.f};
            pendingDpi = d[rnd(4)];
        } else if (r < 52) {  // macros start and stop (F24 key spam), like their hotkeys do
            int id = macroBase + rnd(40);
            actions::macroEvent(id, true);
            actions::macroEvent(id, false);
        } else if (r < 55) {
            tray::command(1000 + rnd(50), true);  // the tray menu's profile switch
        } else if (r < 56) {
            tray::command(7);  // the tray menu's Settings item
        } else if (r < 57) {
            jumpToSetting(kSetEntries[rnd(IM_ARRAYSIZE(kSetEntries))].id);
        } else if (r < 58) {
            g_selMacro = macroBase + rnd(300);
        } else if (r < 60) {
            tray::command(2000 + rnd(4));  // a DPI stage, with the on-screen popup
        } else if (r < 62) {
            PostMessageW(app::trayHwnd, WM_APP + 10, 0, WM_CONTEXTMENU);  // a click on the tray icon: the tray menu opens or closes
        }
        // move the pointer over the window now and then, so hover states and the glass sheen run too
        if (rnd(4) == 0) {
            RECT rc;
            GetWindowRect(g_hwnd, &rc);
            SetCursorPos(rc.left + rnd(std::max(1L, rc.right - rc.left)), rc.top + rnd(std::max(1L, rc.bottom - rc.top)));
        }
        if (frame % 1000 == 0) snapshot("chaos");
        if (frame >= kChaosFrames) {
            actions::stopAllMacros();
            g_page = P_HOME, g_setSearch.clear();
            zoomTo(100);
            phase = 1;
            // nothing redraws on its own while idle, so a helper thread wakes the window to start and end the count
            HWND hw = g_hwnd;
            std::thread([hw] {
                // clicks on the tray icon can still be waiting, so close the tray menu until it stays closed, then let
                // the last transitions finish
                for (int i = 0, quiet = 0; i < 100 && quiet < 15; ++i, Sleep(100)) {
                    HWND f = FindWindowW(L"PlumeTrayFlyout", nullptr);
                    if (f) PostMessageW(f, WM_KEYDOWN, VK_ESCAPE, 0);
                    quiet = f ? 0 : quiet + 1;
                }
                idleStage = 1;
                PostMessageW(hw, WM_APP + 77, 0, 0);
                Sleep(20000);
                idleStage = 2;
                PostMessageW(hw, WM_APP + 77, 0, 0);
            }).detach();
        }
    } else if (phase == 1) {
        if (idleStage >= 1 && idleCpu0 == 0) {
            idleCpu0 = cpuTime(), idleFrames = 0;
            snapshot("idle start");
        } else if (idleCpu0 && idleStage < 2) {
            ++idleFrames;
        }
        if (idleCpu0 && idleStage >= 2) {
            double cpuMs = (cpuTime() - idleCpu0) / 10000.0;
            std::vector<double> v = ms;
            std::sort(v.begin(), v.end());
            double sum = 0;
            for (double x : v) sum += x;
            auto pct = [&](double p) { return v.empty() ? 0.0 : v[std::min(v.size() - 1, (size_t)(p * v.size()))]; };
            fprintf(g_stressLog, "chaos frames %d: mean %.1f ms  median %.1f  p95 %.1f  p99 %.1f  max %.1f\n", (int)v.size(),
                    v.empty() ? 0 : sum / v.size(), pct(0.5), pct(0.95), pct(0.99), v.empty() ? 0 : v.back());
            fprintf(g_stressLog, "idle 20 s (wake-ups to start and stop the count not included): %d frames drawn, CPU %.0f ms (%.2f%% of one core)\n", idleFrames, cpuMs, cpuMs / 200.0);
            fprintf(g_stressLog, "idle wake-ups: %d timeouts, %d show, %d messages; frames still animating %d, item active %d\n",
                    wakes[0], wakes[1], wakes[2], animFrames, activeFrames);
            for (auto& [m, n] : msgs) fprintf(g_stressLog, "  message 0x%04X x%d\n", m, n);
            fprintf(g_stressLog, "ImGui checks failed: %d\n", ::g_stressAssertCount);
            ::g_stressAssertLog = nullptr;
            snapshot("end");
            fclose(g_stressLog);
            g_stressLog = nullptr;
            phase = 2;
            app::requestQuit();
        }
    }
}
// between frames (DPI changes rebuild the fonts there, like WM_DPICHANGED)
static void betweenFrames() {
    if (pendingDpi > 0.f) {
        g_dpiS = pendingDpi;
        s = g_dpiS * g_zoom / 100.f;
        g_rebuildFonts = true;
        pendingDpi = 0.f;
    }
}
}  // namespace stress
