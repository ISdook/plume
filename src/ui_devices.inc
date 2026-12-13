// Included by ui.cpp: the home screen (your devices), the mouse picture, lighting, keyboards, racing wheels.
// Uses ui.cpp's widgets and state.


// ---------------------------------------------------------------- device cards
struct DevCard {
    DevKind kind;
    std::string key, family;
    bool connected = false, asleep = false;
    int battery = -1;
    bool charging = false, hasBattery = false;
    bool editable = true;
    std::string via, note;
    int devType = 0;  // keyboard list entry that is really a headset / speaker / ... (lighting only)
};

// name of a lighting-only Logitech device by its HID++ device type
static const char* lightTypeName(int t, const std::string& name) {
    std::string u = name;
    for (auto& c : u) c = (char)toupper((unsigned char)c);
    if (u.find("POWERPLAY") != std::string::npos || u.find("PAD") != std::string::npos) return "Mouse pad";
    switch (t) {
        case 8: return "Headset";
        case 9: return "Webcam";
        case 14: return "Speakers";
        case 15: return "Microphone";
        case 16: return "Light";
        case 13: return "Dock";
        default: return "Accessory";
    }
}

// simple vector pictures for the lighting-only devices
static void lightDevPicture(ImDrawList* dl, ImVec2 c, float r, const char* kind, bool on) {
    ImU32 body = C(on ? T.artBody : T.artBodyOff), dark = C(T.artDark), acc = C(ACCENT_TEXT, on ? 255 : 120);
    float t = r * 0.06f;
    std::string k = kind;
    if (k == "Headset") {
        dl->PathArcTo(ImVec2(c.x, c.y + r * 0.05f), r * 0.68f, 1.05f * IM_PI, 1.95f * IM_PI, 32);
        dl->PathStroke(body, 0, t * 1.6f);
        for (int sd = -1; sd <= 1; sd += 2) {
            ImVec2 cc(c.x + sd * r * 0.66f, c.y + r * 0.25f);
            dl->AddRectFilled(cc - ImVec2(r * 0.17f, r * 0.34f), cc + ImVec2(r * 0.17f, r * 0.34f), body, r * 0.16f);
            dl->AddRectFilled(cc - ImVec2(r * 0.05f, r * 0.2f), cc + ImVec2(r * 0.05f, r * 0.2f), acc, r * 0.05f);
        }
        dl->AddBezierQuadratic(ImVec2(c.x - r * 0.6f, c.y + r * 0.55f), ImVec2(c.x - r * 0.5f, c.y + r * 0.88f),
                               ImVec2(c.x - r * 0.12f, c.y + r * 0.82f), body, t, 16);
        dl->AddCircleFilled(ImVec2(c.x - r * 0.1f, c.y + r * 0.82f), r * 0.06f, body);
    } else if (k == "Microphone") {
        ImVec2 h0(c.x - r * 0.26f, c.y - r * 0.95f), h1(c.x + r * 0.26f, c.y + r * 0.15f);
        dl->AddRectFilled(h0, h1, body, r * 0.26f);
        for (int i = 1; i < 6; ++i) {
            float y = h0.y + (h1.y - h0.y) * i / 6.0f;
            dl->AddLine(ImVec2(h0.x + r * 0.07f, y), ImVec2(h1.x - r * 0.07f, y), dark, t * 0.6f);
        }
        dl->AddRectFilled(ImVec2(c.x - r * 0.26f, c.y - r * 0.1f), ImVec2(c.x + r * 0.26f, c.y + r * 0.0f), acc);
        dl->PathArcTo(ImVec2(c.x, c.y - r * 0.2f), r * 0.42f, 0.15f * IM_PI, 0.85f * IM_PI, 24);
        dl->PathStroke(body, 0, t);
        dl->AddLine(ImVec2(c.x, c.y + r * 0.22f), ImVec2(c.x, c.y + r * 0.72f), body, t);
        dl->AddRectFilled(ImVec2(c.x - r * 0.42f, c.y + r * 0.7f), ImVec2(c.x + r * 0.42f, c.y + r * 0.84f), body, r * 0.07f);
    } else if (k == "Speakers") {
        for (int sd = -1; sd <= 1; sd += 2) {
            ImVec2 cc(c.x + sd * r * 0.5f, c.y);
            dl->AddRectFilled(cc - ImVec2(r * 0.3f, r * 0.7f), cc + ImVec2(r * 0.3f, r * 0.7f), body, r * 0.08f);
            dl->AddCircleFilled(cc + ImVec2(0, r * 0.22f), r * 0.2f, dark, 24);
            dl->AddCircleFilled(cc - ImVec2(0, r * 0.35f), r * 0.09f, dark, 16);
            dl->AddRectFilled(cc + ImVec2(-r * 0.3f, r * 0.62f), cc + ImVec2(r * 0.3f, r * 0.7f), acc);
        }
    } else if (k == "Mouse pad") {
        ImVec2 a(c.x - r * 0.95f, c.y - r * 0.55f), b(c.x + r * 0.95f, c.y + r * 0.6f);
        dl->AddRectFilled(a, b, C(T.artPad), r * 0.12f);
        dl->AddRect(a, b, acc, r * 0.12f, 0, t);
        dl->AddRectFilled(ImVec2(a.x + r * 0.1f, a.y + r * 0.08f), ImVec2(a.x + r * 0.4f, a.y + r * 0.16f), body, r * 0.04f);
    } else if (k == "Light") {
        dl->AddRectFilled(ImVec2(c.x - r * 0.75f, c.y - r * 0.6f), ImVec2(c.x + r * 0.75f, c.y - r * 0.2f), body, r * 0.1f);
        dl->AddRectFilled(ImVec2(c.x - r * 0.65f, c.y - r * 0.52f), ImVec2(c.x + r * 0.65f, c.y - r * 0.28f), acc, r * 0.06f);
        dl->AddLine(ImVec2(c.x, c.y - r * 0.2f), ImVec2(c.x, c.y + r * 0.7f), body, t);
        dl->AddRectFilled(ImVec2(c.x - r * 0.4f, c.y + r * 0.68f), ImVec2(c.x + r * 0.4f, c.y + r * 0.8f), body, r * 0.06f);
    } else {
        dl->AddRectFilled(c - ImVec2(r * 0.6f, r * 0.6f), c + ImVec2(r * 0.6f, r * 0.6f), body, r * 0.18f);
        for (int i = 0; i < 3; ++i) dl->AddCircleFilled(ImVec2(c.x - r * 0.3f + i * r * 0.3f, c.y), r * 0.08f, acc);
    }
}

static std::vector<DevCard> deviceCards(const DeviceStatus& d) {
    std::vector<DevCard> v;
    for (auto& m : app::cfg.models) {
        // one card per mouse, even if the list still holds the same name twice (it is merged on the next save)
        if (std::any_of(v.begin(), v.end(), [&](const DevCard& o) { return o.key == m.key; })) continue;
        DevCard c;
        c.kind = DevKind::Mouse;
        c.key = m.key;
        c.family = mouseFamily(m.key);
        bool cur = m.key == app::mouseKey;
        c.connected = cur && d.state == DeviceStatus::Connected;
        c.asleep = cur && d.state == DeviceStatus::Waiting;
        c.hasBattery = cur && d.state == DeviceStatus::Connected ? d.hasBattery : m.hasBattery;
        if (c.connected) c.battery = d.battery, c.charging = d.charging, c.via = d.via;
        v.push_back(c);
    }
    if (app::cfg.models.empty()) {  // nothing seen yet: show what's happening with the mouse
        DevCard c;
        c.kind = DevKind::Mouse;
        c.key = d.state == DeviceStatus::Connected ? d.name : "Logitech mouse";
        c.family = mouseFamily(c.key);
        c.connected = d.state == DeviceStatus::Connected;
        c.asleep = d.state == DeviceStatus::Waiting;
        c.editable = c.connected;
        if (!c.connected) c.note = c.asleep ? "Move the mouse to wake it up" : "Plug in its receiver or cable";
        v.push_back(c);
    }
    for (auto& k : app::cfg.keyboards) {
        DevCard c;
        c.kind = DevKind::Keyboard;
        c.key = k.key;
        c.family = k.family;
        c.devType = k.devType;
        c.hasBattery = k.hasBattery;
        for (auto& st : g_kbStatus)
            if (st.key == k.key) {
                c.connected = st.connected;
                c.asleep = !st.connected;
                c.battery = st.battery, c.charging = st.charging, c.via = st.via;
            }
        v.push_back(c);
    }
    for (auto& w : app::cfg.wheels) {
        DevCard c;
        c.kind = DevKind::Wheel;
        c.key = w.key;
        c.family = w.family;
        for (auto& st : g_wheelStatus)
            if (st.key == w.key) c.connected = st.connected, c.note = st.compat ? "Compatibility mode" : "";
        v.push_back(c);
    }
    for (auto& st : g_wheelStatus)
        if (st.needsDriver) {
            DevCard c;
            c.kind = DevKind::Wheel;
            c.key = st.key;
            c.family = "g920";
            c.connected = true;
            c.editable = false;
            c.note = "In Xbox mode";
            v.push_back(c);
        }
    std::stable_sort(v.begin(), v.end(), [](const DevCard& a, const DevCard& b) { return a.connected > b.connected; });
    return v;
}

static int firstPage(DevKind k) { return k == DevKind::Mouse ? P_DPI : k == DevKind::Keyboard ? P_KKEYS : P_WHEEL; }

static void openDevice(const DevCard& c) {
    g_devKind = c.kind;
    g_devPicked = true;
    if (c.kind == DevKind::Mouse) g_editMouse = c.key;
    if (c.kind == DevKind::Keyboard) g_editKbd = c.key;
    if (c.kind == DevKind::Wheel) g_editWheel = c.key;
    g_page = c.kind == DevKind::Keyboard && c.devType ? P_KLIGHT : firstPage(c.kind);
    g_capture = {};
}

static void forgetDevice(const DevCard& c) {
    auto& cfg = app::cfg;
    if (c.kind == DevKind::Mouse) {
        cfg.models.erase(std::remove_if(cfg.models.begin(), cfg.models.end(), [&](const MouseModel& m) { return m.key == c.key; }), cfg.models.end());
        for (auto& p : cfg.profiles) p.mice.erase(c.key);
        if (cfg.lastMouse == c.key) cfg.lastMouse.clear();  // so the next start doesn't bring its settings back
    } else if (c.kind == DevKind::Keyboard) {
        cfg.keyboards.erase(std::remove_if(cfg.keyboards.begin(), cfg.keyboards.end(), [&](const KeyboardModel& m) { return m.key == c.key; }),
                            cfg.keyboards.end());
        for (auto& p : cfg.profiles) p.keyboards.erase(c.key);
    } else {
        cfg.wheels.erase(std::remove_if(cfg.wheels.begin(), cfg.wheels.end(), [&](const WheelModel& m) { return m.key == c.key; }), cfg.wheels.end());
        for (auto& p : cfg.profiles) p.wheels.erase(c.key);
    }
    g_dirty = true;
}

static const char* kindWord(DevKind k) { return k == DevKind::Mouse ? "Mouse" : k == DevKind::Keyboard ? "Keyboard" : "Racing wheel"; }

static void pageHome(const DeviceStatus& d) {
    ImGui::PushFont(fTitle);
    ImGui::TextUnformatted("Your devices");
    ImGui::PopFont();
    muted("Choose a device to customize it. Plume finds Logitech mice, keyboards and racing wheels by itself, "
          "and the lighting of Logitech headsets, speakers, POWERPLAY and other RGB gear.");
    ImGui::Dummy(ImVec2(0, 10 * s));
    auto cards = deviceCards(d);
    float avail = ImGui::GetContentRegionAvail().x;
    float gap = 16 * s, cw = 250 * s, ch = 262 * s;
    int cols = std::max(1, (int)((avail + gap) / (cw + gap)));
    cw = (avail - gap * (cols - 1)) / cols;
    static int ctxCard = -1;
    for (int i = 0; i < (int)cards.size(); ++i) {
        const DevCard& c = cards[i];
        if (i % cols) ImGui::SameLine(0, gap);
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##card", ImVec2(cw, ch));
        bool hov = ImGui::IsItemHovered() && c.editable;
        if (ImGui::IsItemClicked() && c.editable) openDevice(c);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !c.connected) {
            ctxCard = i;
            ImGui::OpenPopup("##forget");
        }
        ImDrawList* dl = DL();
        dl->AddRectFilled(p, p + ImVec2(cw, ch), C(hov ? CARD_HI : CARD), 16 * s);
        if (hov) dl->AddRect(p, p + ImVec2(cw, ch), C(ACCENT_TEXT, 200), 16 * s, 0, 1.5f * s);
        else dl->AddRect(p, p + ImVec2(cw, ch), C(BORDER), 16 * s, 0, 1.f);
        // picture
        ImVec2 ip = p + ImVec2(20 * s, 18 * s), is(cw - 40 * s, 150 * s);
        dl->AddRectFilled(ip, ip + is, C(WELL), 12 * s);
        if (c.connected) dl->AddCircleFilled(ip + is * 0.5f, is.y * 0.42f, C(ACCENT, 18), 48);
        ImGui::PushFont(fSmall);
        float pad = c.kind == DevKind::Keyboard ? 10 * s : 16 * s;
        if (c.devType) lightDevPicture(dl, ip + is * 0.5f, is.y * 0.4f, lightTypeName(c.devType, c.key), c.connected);
        else art::thumb(dl, ip + ImVec2(pad, pad), is - ImVec2(pad, pad) * 2, c.kind, c.family, s);
        ImGui::PopFont();
        // kind chip
        ImGui::PushFont(fSmall);
        dl->AddText(p + ImVec2(20 * s, 178 * s), C(DIM), c.devType ? lightTypeName(c.devType, c.key) : kindWord(c.kind));
        ImGui::PopFont();
        ImGui::PushFont(fSemi);
        dl->PushClipRect(p, p + ImVec2(cw - 16 * s, ch), true);
        dl->AddText(p + ImVec2(20 * s, 196 * s), C(c.connected ? TEXT : MUTED), c.key.c_str());
        dl->PopClipRect();
        ImGui::PopFont();
        ImGui::PushFont(fSmall);
        ImVec2 sp = p + ImVec2(20 * s, 228 * s);
        uint32_t dc = c.connected ? GREEN : c.asleep ? AMBER : DIM;
        statusDot(sp + ImVec2(4 * s, 8 * s), dc, 3.5f * s);
        std::string st = !c.note.empty() ? c.note : c.connected ? "Connected" : c.asleep ? "Asleep" : "Not connected";
        dl->AddText(sp + ImVec2(16 * s, 0), C(c.connected ? TEXT : MUTED), st.c_str());
        if (c.connected && c.hasBattery && c.battery >= 0) {
            char b[32];
            snprintf(b, sizeof b, "%d%%%s", c.battery, c.charging ? " \xE2\x86\x91" : "");
            ImVec2 ts = ImGui::CalcTextSize(b);
            float bx = p.x + cw - 20 * s - ts.x;
            dl->AddText(ImVec2(bx, sp.y), C(TEXT), b);
            batteryIcon(ImVec2(bx - 34 * s, sp.y + 2 * s), 24 * s, 12 * s, c.battery, c.charging);
        }
        ImGui::PopFont();
        if (hov) ImGui::SetTooltip(c.connected ? "Click to customize" : "Not connected: you can still change its settings");
        ImGui::PopID();
    }
    if (ImGui::BeginPopup("##forget")) {
        if (ctxCard >= 0 && ctxCard < (int)cards.size()) {
            ImGui::TextDisabled("%s", cards[ctxCard].key.c_str());
            if (ImGui::Selectable(I_DELETE "  Forget this device")) forgetDevice(cards[ctxCard]);
        }
        ImGui::EndPopup();
    }
    ImGui::Dummy(ImVec2(0, 14 * s));
    muted("Don't see a device? Plug it in, switch it on or move it to wake it up; it shows up here by itself. "
          "Right-click a device that isn't connected to forget it.");
}

// ---------------------------------------------------------------- mouse picture (Buttons page)
static void mouseArt(ImVec2 size, const MouseModel& mm, const std::vector<int>& order) {
    ImVec2 o = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##mouseart", size);
    bool hovered = ImGui::IsItemHovered(), clicked = ImGui::IsItemClicked();
    std::vector<int> have = {BTN_MIDDLE, BTN_BACK, BTN_FORWARD};
    for (auto& b : mm.buttons) have.push_back(b.id);
    std::vector<art::Spot> spots;
    std::vector<ImVec2> body;
    ImGui::PushFont(fSmall);
    int hot = art::mouse(DL(), o + ImVec2(44 * s, 10 * s), size - ImVec2(88 * s, 20 * s), mouseFamily(mm.key), have, g_selBtn, s, &spots,
                         hovered, &body);
    ImGui::PopFont();
    if (hovered && hot >= 0) {
        ImGui::SetTooltip("%s", buttonName(hot, &mm).c_str());
        if (clicked) g_selBtn = hot;
    }
    // number badges outside the body, same numbers as the list; nudged apart so they never overlap
    float cx = o.x + size.x / 2;
    struct B {
        ImVec2 from, at;
        int num, id;
        bool left;
    };
    std::vector<B> bs;
    for (auto& sp : spots) {
        int num = -1;
        for (int k = 0; k < (int)order.size(); ++k)
            if (order[k] == sp.id) num = k + 1;
        if (num < 0) continue;
        bool left = sp.pos.x < cx && sp.id != BTN_MIDDLE;
        float ex = body.empty() ? (left ? sp.a.x : sp.b.x) : art::edgeX(body, sp.pos.y, left);
        if (ex > 1e8f || ex < -1e8f) ex = left ? sp.a.x : sp.b.x;
        bs.push_back({left ? ImVec2(sp.a.x, sp.pos.y) : ImVec2(sp.b.x, sp.pos.y), ImVec2(left ? ex - 22 * s : ex + 22 * s, sp.pos.y), num,
                      sp.id, left});
    }
    for (int side = 0; side < 2; ++side) {
        std::vector<B*> col;
        for (auto& b : bs)
            if (b.left == (side == 0)) col.push_back(&b);
        std::sort(col.begin(), col.end(), [](B* a, B* b) { return a->at.y < b->at.y; });
        for (size_t i = 1; i < col.size(); ++i)
            if (col[i]->at.y < col[i - 1]->at.y + 24 * s) col[i]->at.y = col[i - 1]->at.y + 24 * s;
        float x = side == 0 ? 1e9f : -1e9f;  // one tidy column per side
        for (auto* b : col) x = side == 0 ? std::min(x, b->at.x) : std::max(x, b->at.x);
        for (auto* b : col) b->at.x = x;
    }
    for (auto& b : bs) {
        DL()->AddLine(b.from, b.at, C(g_selBtn == b.id ? ACCENT_TEXT : BADGE_LINE), 1 * s);
        DL()->AddCircleFilled(b.at, 10 * s, C(g_selBtn == b.id ? ACCENT : BADGE), 20);
        char t[4];
        snprintf(t, sizeof t, "%d", b.num);
        ImGui::PushFont(fSmall);
        ImVec2 ts = ImGui::CalcTextSize(t);
        DL()->AddText(b.at - ts / 2, C(g_selBtn == b.id ? ON_ACCENT : TEXT), t);
        ImGui::PopFont();
    }
}

// ---------------------------------------------------------------- lighting editor (mice and keyboards)
static bool colorField(const char* id, uint32_t* rgb) {
    float c[3] = {((*rgb >> 16) & 255) / 255.f, ((*rgb >> 8) & 255) / 255.f, (*rgb & 255) / 255.f};
    bool ch = ImGui::ColorEdit3(id, c, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
    if (ch) *rgb = ((uint32_t)std::lround(c[0] * 255) << 16) | ((uint32_t)std::lround(c[1] * 255) << 8) | (uint32_t)std::lround(c[2] * 255);
    return ch;
}

static bool swatches(uint32_t* rgb) {
    static const uint32_t sw[] = {0xFFFFFF, 0x7C5CFF, 0x22D3EE, 0x3B82F6, 0x22C55E, 0xEAB308, 0xF97316, 0xEF4444, 0xEC4899, 0x000000};
    bool ch = false;
    for (int i = 0; i < 10; ++i) {
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float r = 11 * s;
        ImGui::InvisibleButton("##sw", ImVec2(r * 2, r * 2));
        if (ImGui::IsItemClicked()) *rgb = sw[i], ch = true;
        DL()->AddCircleFilled(p + ImVec2(r, r), r - 1, C(sw[i] ? sw[i] : 0x0B0C10), 20);
        DL()->AddCircle(p + ImVec2(r, r), r, C(*rgb == sw[i] ? TEXT : BADGE_LINE), 20, (*rgb == sw[i] ? 2 : 1) * s);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(sw[i] ? "Colour" : "Off (black)");
        ImGui::PopID();
        ImGui::SameLine(0, 6 * s);
    }
    ch |= colorField("##custom", rgb);
    return ch;
}

static const std::vector<int>& knownEffects() {
    static std::vector<int> v = {FX_OFF, FX_STATIC, FX_BREATHE, FX_CYCLE, FX_WAVE, FX_PULSE, FX_RIPPLE};
    return v;
}

static void lightingEditor(const LightCaps& caps, LightSettings& L, bool keyboard) {
    float avail = ImGui::GetContentRegionAvail().x;
    bool own = L.touched();
    beginCard("##lightmain", ImVec2(avail, 0));
    cardTitle(I_COLOR, "Lighting", keyboard ? "Colours and effects for this profile." : "Colours and effects of this mouse for this profile.");
    bool v = own;
    if (toggleRow("Plume controls the lighting",
                  "Off: the device keeps its own lighting (what it shows without any software). On: pick colours and effects here.", &v)) {
        if (v) {
            for (auto& z : caps.zones) L.zones[z.index].effect = FX_STATIC;
            if (caps.zones.empty() && caps.perKey) L.perKeyOn = true;
        } else {
            for (auto& kv : L.zones) kv.second.effect = -1;
            L.perKeyOn = false;
            L.brightness = -1;
        }
        g_dirty = true;
    }
    endCard();
    if (!v) return;
    ImGui::Dummy(ImVec2(0, 8 * s));
    for (auto& z : caps.zones) {
        ImGui::PushID(z.index);
        LightSetting& ls = L.zones[z.index];
        beginCard("##zone", ImVec2(avail, 0));
        cardTitle(nullptr, zoneName(z.location).c_str());
        std::vector<int> fx;
        for (int e : knownEffects())
            if (std::find(z.effects.begin(), z.effects.end(), e) != z.effects.end()) fx.push_back(e);
        if (fx.empty()) {
            muted("This zone doesn't offer effects Plume knows.");
            endCard();
            ImGui::PopID();
            continue;
        }
        std::vector<std::string> names;
        int sel = 0;
        for (size_t i = 0; i < fx.size(); ++i) {
            names.push_back(effectName(fx[i]));
            if (fx[i] == ls.effect) sel = (int)i;
        }
        if (ls.effect < 0) ls.effect = fx[std::min<size_t>(1, fx.size() - 1)];
        if (segmented("##fx", names, &sel)) {
            ls.effect = fx[sel];
            g_dirty = true;
        }
        ImGui::Dummy(ImVec2(0, 6 * s));
        bool usesColor = ls.effect == FX_STATIC || ls.effect == FX_BREATHE || ls.effect == FX_PULSE || ls.effect == FX_RIPPLE;
        bool usesSpeed = ls.effect == FX_BREATHE || ls.effect == FX_CYCLE || ls.effect == FX_WAVE || ls.effect == FX_PULSE || ls.effect == FX_RIPPLE;
        if (usesColor) {
            ImGui::TextDisabled("Colour");
            if (swatches(&ls.color)) g_dirty = true;
        }
        if (usesSpeed) {
            ImGui::TextDisabled("Speed");
            ImGui::SetNextItemWidth(std::min(avail - 40 * s, 360 * s));
            float sec = ls.periodMs / 1000.f;
            if (ImGui::SliderFloat("##speed", &sec, 1.f, 20.f, "%.1f s per cycle")) {
                ls.periodMs = (int)std::lround(sec * 1000);
                g_dirty = true;
            }
        }
        if (ls.effect == FX_CYCLE || ls.effect == FX_BREATHE) {
            ImGui::TextDisabled("Brightness of the effect");
            ImGui::SetNextItemWidth(std::min(avail - 40 * s, 360 * s));
            if (ImGui::SliderInt("##int", &ls.intensity, 1, 100, "%d %%")) g_dirty = true;
        }
        endCard();
        ImGui::Dummy(ImVec2(0, 8 * s));
        ImGui::PopID();
    }
    if (caps.brightnessMax) {
        beginCard("##bright", ImVec2(avail, 0));
        cardTitle(nullptr, "Overall brightness");
        bool keep = L.brightness < 0;
        if (checkbox("Leave as it is", &keep)) {
            L.brightness = keep ? -1 : 80;
            g_dirty = true;
        }
        if (!keep) {
            ImGui::SetNextItemWidth(std::min(avail - 40 * s, 360 * s));
            if (ImGui::SliderInt("##b", &L.brightness, 0, 100, "%d %%")) g_dirty = true;
        }
        endCard();
        ImGui::Dummy(ImVec2(0, 8 * s));
    }
}

// ---------------------------------------------------------------- mouse lighting page
static void pageMouseLight(const DeviceStatus& d) {
    profileHeader("Lighting", "Make your mouse glow the way you like.", true);
    deviceBanner(d);
    Profile& p = *app::profileById(g_editId);
    MouseSettings& ms = editSettings(p);
    MouseModel mm = editModel();
    if (!mm.light.any()) {
        muted("This mouse has no lighting Plume can change.");
        return;
    }
    ImGui::BeginChild("##ml", ImVec2(0, 0), 0, ImGuiWindowFlags_NoBackground);
    lightingEditor(mm.light, ms.light, false);
    ImGui::EndChild();
}

// ---------------------------------------------------------------- keyboards
static const KeyboardModel* editKbdModel() { return app::cfg.keyboard(g_editKbd); }
static KeyboardSettings& editKbd(Profile& p) { return app::cfg.keyboardSettings(p, g_editKbd); }
static const KeyboardStatus* kbdStatus() {
    for (auto& k : g_kbStatus)
        if (k.key == g_editKbd) return &k;
    return nullptr;
}

static void kbdBanner() {
    const KeyboardStatus* st = kbdStatus();
    if (st && st->connected) return;
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x, h = 44 * s;
    DL()->AddRectFilled(p, p + ImVec2(w, h), C(MUTED, 22), 10 * s);
    DL()->AddText(p + ImVec2(14 * s, (h - ImGui::GetFontSize()) / 2), C(TEXT),
                  I_INFO "   Not connected. Changes are saved and applied when it connects.");
    ImGui::Dummy(ImVec2(w, h + 6 * s));
}

// the binding editor for keyboard keys and wheel buttons (same actions as mouse buttons)
static void simpleBindingEditor(Profile& p, std::map<int, Binding>& binds, int id, const char* defaultText) {
    Binding& b = binds[id];
    float w = ImGui::GetContentRegionAvail().x;
    ImGui::TextDisabled("Action");
    ImGui::SetNextItemWidth(std::min(w, 320 * s));
    std::string cur = b.act == Act::Default ? defaultText : actName(b.act);
    if (ImGui::BeginCombo("##act", cur.c_str(), ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < (int)Act::COUNT; ++i) {
            Act a = (Act)i;
            if (a == Act::DpiShift) continue;
            std::string l = a == Act::Default ? defaultText : actName(a);
            if (a == Act::DpiUp || a == Act::DpiDown || a == Act::DpiCycle) l += " (mouse)";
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
            ImGui::TextDisabled("Key (held as long as you hold it)");
            if (keyField("key", &b.vk, {1, p.id, id}, 190 * s)) g_dirty = true;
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
            if (mouseCombo("##mb", &mb, 220 * s)) b.mouse = (uint8_t)mb, g_dirty = true;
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
                    if (ImGui::Selectable(x.name.c_str(), x.id == b.macro)) b.macro = x.id, g_dirty = true;
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (button(I_EDIT "  Edit")) {
                if (m) g_selMacro = m->id;
                g_page = P_MACROS;
            }
            break;
        }
        case Act::DpiUp:
        case Act::DpiDown:
        case Act::DpiCycle: muted("Changes your mouse's DPI (stages from the mouse's DPI & Speed page)."); break;
        case Act::Disabled: muted("Does nothing."); break;
        default: break;
    }
}

static void pageKbKeys() {
    profileHeader("Keys", "G-keys, M-keys and the MR key: give them keys, mouse buttons or macros.", false);
    kbdBanner();
    Profile& p = *app::profileById(g_editId);
    const KeyboardModel* km = editKbdModel();
    if (!km) return;
    KeyboardSettings& ks = editKbd(p);
    float avail = ImGui::GetContentRegionAvail().x;
    std::vector<int> ids;
    for (int i = 1; i <= km->gkeys; ++i) ids.push_back(KEY_G_BASE + i);
    for (int i = 1; i <= km->mkeys; ++i) ids.push_back(KEY_M_BASE + i);
    if (km->mr) ids.push_back(KEY_MR);
    // picture
    beginCard("##kbpic", ImVec2(avail, 300 * s));
    cardTitle(I_KEYBOARD, km->key.c_str());
    ImVec2 o = ImGui::GetCursorScreenPos();
    ImVec2 sz(ImGui::GetContentRegionAvail().x, 230 * s);
    ImGui::InvisibleButton("##kb", sz);
    bool hov = ImGui::IsItemHovered(), clicked = ImGui::IsItemClicked();
    int selG = g_selKey >= KEY_MR ? 200 : g_selKey >= KEY_M_BASE ? 100 + (g_selKey - KEY_M_BASE) : g_selKey - KEY_G_BASE;
    std::vector<art::Key> keys;
    ImGui::PushFont(fSmall);
    art::keyboard(DL(), o, sz, km->family, km->gkeys, km->mkeys, km->mr, nullptr, 0, 0, selG, s, &keys);
    ImGui::PopFont();
    if (hov) {
        ImVec2 mp = ImGui::GetIO().MousePos;
        for (auto& k : keys)
            if (k.gkey && mp.x >= k.a.x && mp.x <= k.b.x && mp.y >= k.a.y && mp.y <= k.b.y) {
                int id = k.gkey >= 200 ? KEY_MR : k.gkey >= 100 ? KEY_M_BASE + (k.gkey - 100) : KEY_G_BASE + k.gkey;
                ImGui::SetTooltip("%s", keyName(id).c_str());
                if (clicked) g_selKey = id;
            }
    }
    endCard();
    ImGui::Dummy(ImVec2(0, 10 * s));
    if (ids.empty()) {
        muted("This keyboard has no G-keys, M-keys or MR key. Its lighting and settings are on the other pages.");
        return;
    }
    if (std::find(ids.begin(), ids.end(), g_selKey) == ids.end()) g_selKey = ids[0];
    muted("Keys you leave on \"Normal\" keep doing what they do now. Once you set one, Plume handles the keyboard's G-keys "
          "(the ones you didn't set do nothing).");
    ImGui::Dummy(ImVec2(0, 6 * s));
    for (int id : ids) {
        bool sel = g_selKey == id;
        ImGui::PushID(id);
        beginCard("##row", ImVec2(avail, 0), sel ? CARD_HI : CARD);
        ImVec2 rp = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##hdr", ImVec2(ImGui::GetContentRegionAvail().x, 40 * s));
        if (ImGui::IsItemClicked()) g_selKey = id;
        ImGui::PushFont(fSemi);
        std::string nm = keyName(id);
        DL()->AddRectFilled(rp + ImVec2(0, 4 * s), rp + ImVec2(34 * s, 36 * s), C(sel ? ACCENT : BADGE), 8 * s);
        std::string sh = id == KEY_MR ? "MR" : nm;
        ImVec2 ts = ImGui::CalcTextSize(sh.c_str());
        DL()->AddText(rp + ImVec2(17 * s, 20 * s) - ts / 2, C(sel ? ON_ACCENT : TEXT), sh.c_str());
        DL()->AddText(rp + ImVec2(48 * s, 1 * s), C(TEXT), nm.c_str());
        ImGui::PopFont();
        Binding cb = ks.get(id);
        ImGui::PushFont(fSmall);
        std::string sum = cb.act == Act::Default ? "Normal" : bindingSummary(cb, app::cfg);
        DL()->AddText(rp + ImVec2(48 * s, 22 * s), C(cb.act == Act::Default ? MUTED : ACCENT_TEXT), sum.c_str());
        ImGui::PopFont();
        if (sel) {
            ImGui::Dummy(ImVec2(0, 4 * s));
            simpleBindingEditor(p, ks.bind, id, "Normal (what the key does now)");
        }
        endCard();
        ImGui::PopID();
        ImGui::Dummy(ImVec2(0, 2 * s));
    }
}

static void pageKbLight() {
    const KeyboardModel* km = editKbdModel();
    profileHeader("Lighting", km && km->lightOnly() ? "Colours and effects for this device." : "Colours and effects for your keyboard.", false);
    kbdBanner();
    Profile& p = *app::profileById(g_editId);
    if (!km) return;
    KeyboardSettings& ks = editKbd(p);
    if (!km->light.any()) {
        muted("This device has no lighting Plume can change.");
        return;
    }
    float avail = ImGui::GetContentRegionAvail().x;
    ImGui::BeginChild("##kl", ImVec2(0, 0), 0, ImGuiWindowFlags_NoBackground);
    lightingEditor(km->light, ks.light, true);
    // per-key paint
    if (km->light.perKey && ks.light.touched()) {
        LightSettings& L = ks.light;
        beginCard("##paint", ImVec2(avail - 14 * s, 0));
        cardTitle(I_EDIT, "Paint keys", "Every key can have its own colour. Pick a colour, then click or drag over keys.");
        if (toggleRow("Paint keys one by one", nullptr, &L.perKeyOn)) g_dirty = true;
        if (L.perKeyOn) {
            ImGui::TextDisabled("Brush colour");
            swatches(&g_paint);
            ImGui::Dummy(ImVec2(0, 4 * s));
            ImVec2 o = ImGui::GetCursorScreenPos();
            ImVec2 sz(ImGui::GetContentRegionAvail().x, 250 * s);
            ImGui::InvisibleButton("##kbp", sz);
            bool hov = ImGui::IsItemHovered();
            static int s_hot = 0;
            std::vector<art::Key> keys;
            ImGui::PushFont(fSmall);
            art::keyboard(DL(), o, sz, km->family, km->gkeys, km->mkeys, km->mr, &L.keys, L.perKeyBase, s_hot, 0, s, &keys, g_paint);
            ImGui::PopFont();
            ImVec2 mp = ImGui::GetIO().MousePos;
            int hot = 0;
            for (auto& k : keys)
                if (k.light && mp.x >= k.a.x && mp.x <= k.b.x && mp.y >= k.a.y && mp.y <= k.b.y) hot = k.light;
            bool present = km->light.keyIds.empty() ||
                           std::find(km->light.keyIds.begin(), km->light.keyIds.end(), hot) != km->light.keyIds.end();
            s_hot = hov && present ? hot : 0;
            if (hov && hot && present) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (!L.keys.count(hot) || L.keys[hot] != g_paint)) {
                    L.keys[hot] = g_paint;
                    g_dirty = true;
                }
                if (ImGui::IsMouseDown(ImGuiMouseButton_Right) && L.keys.erase(hot)) g_dirty = true;
            }
            ImGui::Dummy(ImVec2(0, 4 * s));
            ImGui::TextDisabled("Keys you didn't paint");
            ImGui::SameLine();
            if (colorField("##base", &L.perKeyBase)) g_dirty = true;
            ImGui::SameLine(0, 20 * s);
            if (button(I_COLOR "  Paint all keys")) {
                L.perKeyBase = g_paint;
                L.keys.clear();
                g_dirty = true;
            }
            ImGui::SameLine();
            if (button(I_CANCEL "  Clear painted keys")) {
                L.keys.clear();
                g_dirty = true;
            }
            muted("Left-click paints, right-click removes a key's own colour.");
        }
        endCard();
    }
    ImGui::EndChild();
}

static void pageKbSettings() {
    profileHeader("Keyboard settings", "Game mode, F-keys and report rate for this profile.", false);
    kbdBanner();
    Profile& p = *app::profileById(g_editId);
    const KeyboardModel* km = editKbdModel();
    if (!km) return;
    KeyboardSettings& ks = editKbd(p);
    float avail = ImGui::GetContentRegionAvail().x;
    beginCard("##game", ImVec2(avail, 0));
    cardTitle(I_GAME, "Game mode");
    if (toggleRow("Turn off the Windows key",
                  "While this profile is active, the Windows key does nothing, so you can't open the Start menu by accident "
                  "in the middle of a game. Works with any keyboard.",
                  &ks.winLock))
        g_dirty = true;
    endCard();
    ImGui::Dummy(ImVec2(0, 8 * s));
    if (km->fnInvert) {
        beginCard("##fn", ImVec2(avail, 0));
        cardTitle(I_KEYBOARD, "Top row keys", "What the F1 to F12 keys do when you press them without Fn.");
        std::vector<std::string> items = {"Leave as it is", "F1 - F12", "Media keys"};
        int sel = ks.fnInvert < 0 ? 0 : ks.fnInvert == 1 ? 1 : 2;
        if (segmented("##fnseg", items, &sel)) {
            ks.fnInvert = sel == 0 ? -1 : sel == 1 ? 1 : 0;
            g_dirty = true;
        }
        endCard();
        ImGui::Dummy(ImVec2(0, 8 * s));
    }
    if (!km->rates.empty()) {
        beginCard("##rate", ImVec2(avail, 0));
        cardTitle(I_BOLT, "Report rate", "How often the keyboard reports to the PC.");
        std::vector<std::string> items = {"Leave as it is"};
        for (int r : km->rates) items.push_back(std::to_string(r) + " Hz");
        int sel = 0;
        for (size_t i = 0; i < km->rates.size(); ++i)
            if (km->rates[i] == ks.pollHz) sel = (int)i + 1;
        if (segmented("##rseg", items, &sel)) {
            ks.pollHz = sel == 0 ? 0 : km->rates[sel - 1];
            g_dirty = true;
        }
        endCard();
        ImGui::Dummy(ImVec2(0, 8 * s));
    }
    beginCard("##kinfo", ImVec2(avail, 0));
    cardTitle(I_INFO, "About this keyboard");
    const KeyboardStatus* st = kbdStatus();
    textColored(fBody, MUTED, "Connection: %s", st && st->connected ? st->via.c_str() : "not connected");
    if (km->hasBattery) {
        if (st && st->connected && st->battery >= 0) textColored(fBody, MUTED, "Battery: %d%%%s", st->battery, st->charging ? " (charging)" : "");
    } else {
        textColored(fBody, MUTED, "Battery: none (cable keyboard)");
    }
    textColored(fBody, MUTED, "G-keys: %d   M-keys: %d   MR: %s", km->gkeys, km->mkeys, km->mr ? "yes" : "no");
    textColored(fBody, MUTED, "Lighting: %s%s", km->light.feature ? "effects" : km->light.perKey ? "per key" : "none",
                km->light.perKey && km->light.feature ? " + per key" : "");
    endCard();
}

// ---------------------------------------------------------------- racing wheels
static const WheelModel* editWheelModel() { return app::cfg.wheel(g_editWheel); }
static WheelSettings& editWheelSet(Profile& p) { return app::cfg.wheelSettings(p, g_editWheel); }
static const WheelStatus* wheelStatus() {
    for (auto& w : g_wheelStatus)
        if (w.key == g_editWheel) return &w;
    return nullptr;
}

static void wheelBanner() {
    const WheelStatus* st = wheelStatus();
    float w = ImGui::GetContentRegionAvail().x;
    auto banner = [&](uint32_t col, const std::string& text, const char* button, int cmd) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - (button ? 260 * s : 30 * s));
        ImVec2 ts = ImGui::CalcTextSize(text.c_str(), nullptr, false, w - (button ? 260 * s : 30 * s));
        float h = std::max(44 * s, ts.y + 22 * s);
        DL()->AddRectFilled(p, p + ImVec2(w, h), C(col, 26), 10 * s);
        ImGui::SetCursorScreenPos(p + ImVec2(14 * s, (h - ts.y) / 2));
        ImGui::PushStyleColor(ImGuiCol_Text, V(col == MUTED ? TEXT : col));
        ImGui::TextWrapped("%s", text.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        if (button) {
            ImGui::SetCursorScreenPos(p + ImVec2(w - 240 * s, (h - 34 * s) / 2));
            if (accentButton(button, ImVec2(226 * s, 34 * s))) wheels::post(cmd);
        }
        ImGui::SetCursorScreenPos(p + ImVec2(0, h + 8 * s));
        ImGui::Dummy(ImVec2(0, 0));
    };
    if (!st || !st->connected) {
        banner(MUTED, I_INFO "   Wheel not connected. Changes are saved and applied when it connects.", nullptr, 0);
        return;
    }
    if (st->compat)
        banner(AMBER, "This wheel started in compatibility mode (it acts like an old Driving Force). Switch it to its full " + st->compatName +
                          " mode to get the full rotation range, centering and LEDs. It reconnects by itself.",
               I_REFRESH "  Switch to full mode", 2);
    if (!st->note.empty()) banner(MUTED, std::string(I_INFO "   ") + st->note, nullptr, 0);
}

static float steerDeg(const WheelLive& l, int range) {
    if (!l.ok) return 0;
    float x = (l.axes[0] - 32767.5f) / 32767.5f;
    return x * std::min(range, 1080) / 2.f;
}

static void pageWheel() {
    profileHeader("Wheel", "Rotation, centering spring, force and rev lights.", false);
    wheelBanner();
    Profile& p = *app::profileById(g_editId);
    const WheelModel* wm = editWheelModel();
    if (!wm) return;
    WheelSettings& ws = editWheelSet(p);
    WheelLive lv = wheels::live(g_editWheel);
    float avail = ImGui::GetContentRegionAvail().x;
    float leftW = std::min(340 * s, avail * 0.40f);
    float h = std::max(420 * s, ImGui::GetContentRegionAvail().y - 4 * s);
    beginCard("##wpic", ImVec2(leftW, h));
    cardTitle(I_CAR, wm->key.c_str());
    ImVec2 o = ImGui::GetCursorScreenPos();
    float R = std::min(leftW - 60 * s, h - 160 * s) / 2;
    int leds = wm->leds ? (ws.leds == 2 ? 5 : ws.leds == 1 ? (int)std::lround(std::fabs(steerDeg(lv, 900)) / 450.f * 5) : 0) : -1;
    art::wheel(DL(), o + ImVec2((leftW - 40 * s) / 2, R + 10 * s), R, wm->family, steerDeg(lv, ws.range), leds, s);
    ImGui::Dummy(ImVec2(0, R * 2 + 24 * s));
    if (lv.ok) textColored(fBody, MUTED, "Turn the wheel: the picture follows it.");
    endCard();
    ImGui::SameLine(0, 14 * s);
    ImGui::BeginChild("##wset", ImVec2(0, h), 0, ImGuiWindowFlags_NoBackground);
    float rw = ImGui::GetContentRegionAvail().x;
    beginCard("##range", ImVec2(rw, 0));
    cardTitle(I_CAR, "Rotation range", "How far the wheel turns from lock to lock. Most racing games like 900°, karts and arcade games less.");
    if (!wm->range) {
        muted("Plume can't change this wheel's range.");
    } else {
        std::vector<int> presets = {270, 540, 900};
        if (wm->maxRange > 900) presets.push_back(wm->maxRange);
        std::vector<std::string> items;
        int sel = -1;
        for (size_t i = 0; i < presets.size(); ++i) {
            items.push_back(std::to_string(presets[i]) + "\xC2\xB0");
            if (presets[i] == ws.range) sel = (int)i;
        }
        if (segmented("##rpre", items, &sel)) ws.range = presets[sel], g_dirty = true;
        ImGui::Dummy(ImVec2(0, 4 * s));
        ImGui::SetNextItemWidth(rw - 40 * s);
        if (ImGui::SliderInt("##rng", &ws.range, wm->minRange, wm->maxRange, "%d\xC2\xB0")) {
            ws.range = std::clamp((ws.range + 5) / 10 * 10, wm->minRange, wm->maxRange);
            g_dirty = true;
        }
    }
    endCard();
    ImGui::Dummy(ImVec2(0, 8 * s));
    if (wm->autocenter) {
        beginCard("##center", ImVec2(rw, 0));
        cardTitle(nullptr, "Centering spring", "Pulls the wheel back to the middle when no game controls it.");
        bool keep = ws.autocenter < 0;
        if (checkbox("Leave as it is", &keep)) ws.autocenter = keep ? -1 : 30, g_dirty = true;
        if (!keep) {
            ImGui::SetNextItemWidth(rw - 40 * s);
            if (ImGui::SliderInt("##ac", &ws.autocenter, 0, 100, ws.autocenter == 0 ? "Off" : "%d %%")) g_dirty = true;
        }
        endCard();
        ImGui::Dummy(ImVec2(0, 8 * s));
    }
    if (wm->gain) {
        beginCard("##gain", ImVec2(rw, 0));
        cardTitle(nullptr, "Force strength", "How strong all force feedback effects are.");
        ImGui::SetNextItemWidth(rw - 40 * s);
        if (ImGui::SliderInt("##gn", &ws.gain, 0, 100, "%d %%")) g_dirty = true;
        endCard();
        ImGui::Dummy(ImVec2(0, 8 * s));
    }
    if (wm->leds) {
        beginCard("##leds", ImVec2(rw, 0));
        cardTitle(nullptr, "Rev lights", "The LEDs on top of the wheel (games that support them take them over).");
        std::vector<std::string> items = {"Off", "Follow steering", "All on"};
        int sel = std::clamp(ws.leds, 0, 2);
        if (segmented("##ledseg", items, &sel)) ws.leds = sel, g_dirty = true;
        endCard();
        ImGui::Dummy(ImVec2(0, 8 * s));
    }
    muted("Force feedback in games comes from the game itself, through Logitech's wheel driver; Plume sets the wheel up, "
          "it doesn't replace that driver.");
    ImGui::EndChild();
}

static void pageWheelButtons() {
    profileHeader("Wheel buttons", "Make wheel buttons press keyboard keys or start macros.", false);
    wheelBanner();
    Profile& p = *app::profileById(g_editId);
    const WheelModel* wm = editWheelModel();
    if (!wm) return;
    WheelSettings& ws = editWheelSet(p);
    WheelLive lv = wheels::live(g_editWheel);
    int n = std::clamp(std::max(wm->buttons, lv.nButtons), 0, 32);
    if (n == 0) {
        muted("Connect the wheel once so Plume can see its buttons.");
        return;
    }
    muted("Press a button on the wheel to find it in the list. Games still see the button; Plume adds what you choose on top.");
    ImGui::Dummy(ImVec2(0, 6 * s));
    float avail = ImGui::GetContentRegionAvail().x;
    // live grid
    beginCard("##grid", ImVec2(avail, 0));
    cardTitle(I_TEST, "Buttons");
    float cell = 46 * s;
    int cols = std::max(1, (int)((avail - 40 * s) / (cell + 6 * s)));
    for (int i = 0; i < n; ++i) {
        if (i % cols) ImGui::SameLine(0, 6 * s);
        ImGui::PushID(i);
        ImVec2 q = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##b", ImVec2(cell, cell * 0.8f));
        int id = WHEEL_BTN_BASE + i;
        if (ImGui::IsItemClicked()) g_selWheelBtn = id;
        bool down = (lv.buttons >> i) & 1;
        bool bound = ws.get(id).act != Act::Default;
        if (down) g_selWheelBtn = id;
        DL()->AddRectFilled(q, q + ImVec2(cell, cell * 0.8f), C(down ? ACCENT : g_selWheelBtn == id ? BTN_HI : FRAME), 8 * s);
        if (bound) DL()->AddCircleFilled(q + ImVec2(cell - 7 * s, 7 * s), 3 * s, C(ACCENT2), 10);
        char t[8];
        snprintf(t, sizeof t, "%d", i + 1);
        ImGui::PushFont(fSemi);
        ImVec2 ts = ImGui::CalcTextSize(t);
        DL()->AddText(q + ImVec2(cell, cell * 0.8f) / 2 - ts / 2, C(down ? ON_ACCENT : TEXT), t);
        ImGui::PopFont();
        ImGui::PopID();
    }
    endCard();
    ImGui::Dummy(ImVec2(0, 8 * s));
    if (g_selWheelBtn < WHEEL_BTN_BASE || g_selWheelBtn >= WHEEL_BTN_BASE + n) g_selWheelBtn = WHEEL_BTN_BASE;
    beginCard("##bind", ImVec2(avail, 0));
    cardTitle(I_EDIT, keyName(g_selWheelBtn).c_str());
    ImGui::PushID(g_selWheelBtn);
    simpleBindingEditor(p, ws.bind, g_selWheelBtn, "Normal (only the game sees it)");
    ImGui::PopID();
    endCard();
}

static void pageWheelTest() {
    profileHeader("Test", "See the wheel, pedals and buttons live.", false);
    wheelBanner();
    const WheelModel* wm = editWheelModel();
    if (!wm) return;
    Profile& p = *app::profileById(g_editId);
    WheelSettings& ws = editWheelSet(p);
    WheelLive lv = wheels::live(g_editWheel);
    float avail = ImGui::GetContentRegionAvail().x;
    if (!lv.ok) {
        muted("Waiting for the wheel. If it's connected, Windows may not list it as a game controller yet; try unplugging it "
              "and plugging it back in.");
        return;
    }
    float h = 300 * s;
    beginCard("##tw", ImVec2(avail * 0.5f - 7 * s, h));
    cardTitle(I_CAR, "Steering");
    ImVec2 o = ImGui::GetCursorScreenPos();
    float R = std::min(avail * 0.5f - 80 * s, h - 110 * s) / 2;
    float deg = steerDeg(lv, ws.range);
    art::wheel(DL(), o + ImVec2((avail * 0.5f - 50 * s) / 2, R + 6 * s), R, wm->family, deg, -1, s);
    ImGui::Dummy(ImVec2(0, R * 2 + 14 * s));
    textColored(fSemi, TEXT, "%+.0f\xC2\xB0", deg);
    endCard();
    ImGui::SameLine(0, 14 * s);
    beginCard("##tp", ImVec2(0, h));
    cardTitle(nullptr, "Pedals");
    // pedals are the other axes (which one is which depends on the wheel); show up to three
    float lvls[3];
    int cnt = 0;
    for (int a = 1; a < 6 && cnt < 3; ++a) {
        if (a >= std::max(lv.nAxes, 3)) break;
        float v = lv.axes[a] / 65535.f;
        lvls[cnt++] = 1.f - v;  // pedals read high when released
    }
    if (cnt > 0) art::pedals(DL(), ImGui::GetCursorScreenPos(), ImVec2(ImGui::GetContentRegionAvail().x, h - 90 * s), lvls, cnt, s);
    endCard();
    ImGui::Dummy(ImVec2(0, 8 * s));
    beginCard("##axes", ImVec2(avail, 0));
    cardTitle(nullptr, "All axes");
    const char* an[6] = {"X (steering)", "Y", "Z", "R", "U", "V"};
    for (int a = 0; a < std::max(1, std::min(lv.nAxes, 6)); ++a) {
        float t = lv.axes[a] / 65535.f;
        ImGui::TextDisabled("%-14s", an[a]);
        ImGui::SameLine(120 * s);
        ImVec2 q = ImGui::GetCursorScreenPos();
        float bw = ImGui::GetContentRegionAvail().x - 70 * s;
        DL()->AddRectFilled(q + ImVec2(0, 5 * s), q + ImVec2(bw, 13 * s), C(FRAME), 4 * s);
        DL()->AddRectFilled(q + ImVec2(0, 5 * s), q + ImVec2(bw * t, 13 * s), C(ACCENT), 4 * s);
        ImGui::Dummy(ImVec2(bw, 18 * s));
        ImGui::SameLine();
        ImGui::TextDisabled("%d%%", (int)std::lround(t * 100));
    }
    if (lv.pov >= 0) textColored(fBody, MUTED, "D-pad: %d\xC2\xB0", lv.pov / 100);
    int pressed = 0;
    for (int i = 0; i < 32; ++i)
        if ((lv.buttons >> i) & 1) pressed = i + 1;
    if (pressed) textColored(fBody, ACCENT_TEXT, "Button %d is pressed", pressed);
    endCard();
}
