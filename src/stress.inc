// Stress test (only in the stress build: tests/build_stress.sh defines PLUME_STRESS; never in Plume.exe).
// Drives the real window as fast as it can draw for a few thousand frames: page and Settings page switching,
// Settings search, theme / glass / glow / strength / accent spam, zoom, window resizes, simulated DPI changes,
// hundreds of profiles and macros, macros running, profile switching through the tray commands and Settings asked
// for from the tray. Then it sits idle and counts the frames drawn and the CPU used. It logs frame times, memory,
// handles, GDI/USER objects and the size of every per-widget cache, plus any failed ImGui check, to stress.log in
// the settings folder, then quits.

static FILE* g_stressLog = nullptr;

namespace stress {
static int frame = 0, phase = 0;  // 0 chaos, 1 idle, 2 done
static const int kChaosFrames = 4000;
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
static void demoStep() {
    // the made-up mouse reports the DPI of the active stage, as a real one does (so the header and pills agree)
    int demoDpi = 1600;
    {
        MouseSettings ms = app::activeSettings();
        int st = app::currentStage;
        if (st >= 0 && st < (int)ms.stages.size()) demoDpi = ms.stages[st];
    }
    // PLUME_FLYOUT=<path.bmp>: after the window has settled, paint the tray menu into that file (PLUME_FLYHOT: the
    // hovered item's index), then go on as usual
    static int demoFrames = 0;
    if (++demoFrames == 30) {
        const char* fp = getenv("PLUME_FLYOUT");
        if (fp && *fp) {
            const char* hv = getenv("PLUME_FLYHOT");
            std::wstring w(fp, fp + strlen(fp));
            flyout::shot(w.c_str(), hv && *hv ? atoi(hv) : -1);
        }
    }
    {
        std::lock_guard<std::mutex> lk(app::devMx);
        DeviceStatus& d = app::dev;
        d.state = DeviceStatus::Connected, d.name = "PRO X SUPERLIGHT", d.via = "LIGHTSPEED receiver";
        d.battery = 87, d.charging = false, d.currentDpi = demoDpi, d.currentHz = 1000, d.hasDpi = d.hasRate = true;
        d.hostMode = true, d.hasBattery = true, d.rates = {125, 250, 500, 1000, 2000, 4000, 8000};
    }
    static bool once = false;
    if (!once) {
        once = true;
        const char* pg = getenv("PLUME_PAGE");
        if (pg && *pg) g_page = atoi(pg), g_devPicked = true, g_devKind = DevKind::Mouse;
        const char* cat = getenv("PLUME_SETCAT");
        if (cat && *cat) g_setCat = atoi(cat);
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
    }
}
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
        else if (r < 31) setTheme(rnd(2) ? theme::Oled : theme::Dark, app::cfg.s.accent);
        else if (r < 34) setGlass(rnd(3));
        else if (r < 38) {
            app::cfg.s.glowDark = rnd(141), app::cfg.s.glowOled = rnd(101);
            app::cfg.s.strengthDark = rnd(151), app::cfg.s.strengthOled = rnd(121);
            theme::setGlow(app::cfg.s.glowDark, app::cfg.s.glowOled);
            theme::setStrength(app::cfg.s.strengthDark, app::cfg.s.strengthOled);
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
                Sleep(1500);  // let the last transitions finish first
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
