#include "lighting.h"
#include <algorithm>
#include <map>

using hidpp::Packet;

namespace lighting {

constexpr uint16_t F_ONBOARD_PROFILES = 0x8100;

LightCaps read(hidpp::Device& d) {
    LightCaps c;
    Packet r;
    if (d.featureIndex(F_RGB_EFFECTS)) {
        // getInfo(0xFF, 0xFF, 0): [?, ?, zone count, ...]
        if (d.call(F_RGB_EFFECTS, 0, {0xFF, 0xFF, 0x00}, &r) && r.size() > 6) {
            c.feature = F_RGB_EFFECTS;
            int count = std::min<int>(r[6], 8);
            for (int z = 0; z < count; ++z) {
                Packet zi;
                if (!d.call(F_RGB_EFFECTS, 0, {(uint8_t)z, 0xFF, 0x00}, &zi) || zi.size() < 9) continue;
                LightZone zone;
                zone.index = z;
                zone.location = (zi[6] << 8) | zi[7];
                int n = std::min<int>(zi[8], 16);
                for (int e = 0; e < n; ++e) {
                    Packet ei;
                    if (d.call(F_RGB_EFFECTS, 0, {(uint8_t)z, (uint8_t)e, 0x00}, &ei) && ei.size() > 7)
                        zone.effects.push_back((ei[6] << 8) | ei[7]);
                    else
                        zone.effects.push_back(-1);
                }
                c.zones.push_back(zone);
            }
        }
    } else if (d.featureIndex(F_COLOR_LED_EFFECTS)) {
        if (d.call(F_COLOR_LED_EFFECTS, 0, {}, &r) && r.size() > 4) {
            c.feature = F_COLOR_LED_EFFECTS;
            int count = std::min<int>(r[4], 8);
            for (int z = 0; z < count; ++z) {
                Packet zi;
                if (!d.call(F_COLOR_LED_EFFECTS, 1, {(uint8_t)z, 0xFF, 0x00}, &zi) || zi.size() < 8) continue;
                LightZone zone;
                zone.index = z;
                zone.location = (zi[5] << 8) | zi[6];
                int n = std::min<int>(zi[7], 16);
                for (int e = 0; e < n; ++e) {
                    Packet ei;
                    if (d.call(F_COLOR_LED_EFFECTS, 2, {(uint8_t)z, (uint8_t)e, 0x00}, &ei) && ei.size() > 7)
                        zone.effects.push_back((ei[6] << 8) | ei[7]);
                    else
                        zone.effects.push_back(-1);
                }
                c.zones.push_back(zone);
            }
        }
    }
    if (d.featureIndex(F_PER_KEY_LIGHTING_V2)) {
        // zone presence, 112 bits per page (LSB first)
        for (uint8_t page = 0; page < 2; ++page) {
            if (!d.call(F_PER_KEY_LIGHTING_V2, 0, {0x00, page, 0x00}, &r) || r.size() < 20) break;
            for (int i = 0; i < 112; ++i)
                if (r[6 + i / 8] & (1 << (i % 8))) c.keyIds.push_back(page * 112 + i);
        }
        c.perKey = !c.keyIds.empty();
    }
    if (d.featureIndex(F_BRIGHTNESS) && d.call(F_BRIGHTNESS, 0, {}, &r) && r.size() > 9) {
        c.brightnessMax = (r[4] << 8) | r[5];
        c.brightnessMin = (r[8] << 8) | r[9];
        if (c.brightnessMax <= c.brightnessMin) c.brightnessMax = 0;
    }
    return c;
}

std::vector<uint8_t> effectParams(int fx, const LightSetting& s) {
    std::vector<uint8_t> p(10, 0);
    uint8_t r = (uint8_t)(s.color >> 16), g = (uint8_t)(s.color >> 8), b = (uint8_t)s.color;
    int period = std::clamp(s.periodMs, 500, 20000);
    int inten = std::clamp(s.intensity, 1, 100);
    switch (fx) {
        case FX_STATIC:  // colour @0, ramp @3 (0 = default)
            p[0] = r, p[1] = g, p[2] = b;
            break;
        case FX_PULSE:  // colour @0, speed @3
            p[0] = r, p[1] = g, p[2] = b;
            p[3] = (uint8_t)std::clamp(255 - period / 80, 1, 255);
            break;
        case FX_CYCLE:  // period @5, intensity @7
            p[5] = (uint8_t)(period >> 8), p[6] = (uint8_t)period;
            p[7] = (uint8_t)inten;
            break;
        case FX_WAVE:  // period @6, direction @9 (1 = left to right)
            p[6] = (uint8_t)(period >> 8), p[7] = (uint8_t)period;
            p[9] = 1;
            break;
        case FX_BREATHE:  // colour @0, period @3, form @5, intensity @6
            p[0] = r, p[1] = g, p[2] = b;
            p[3] = (uint8_t)(period >> 8), p[4] = (uint8_t)period;
            p[6] = (uint8_t)inten;
            break;
        case FX_RIPPLE:  // colour @0, period @4
            p[0] = r, p[1] = g, p[2] = b;
            p[4] = (uint8_t)(period >> 8), p[5] = (uint8_t)period;
            break;
        default: break;
    }
    return p;
}

static bool claim(hidpp::Device& d, const LightCaps& caps, State& st) {
    if (st.claimed) return true;
    if (caps.feature == F_RGB_EFFECTS || (caps.perKey && d.featureIndex(F_RGB_EFFECTS))) {
        // newer devices only hand the LEDs over while onboard profiles are off
        if (d.featureIndex(F_ONBOARD_PROFILES)) {
            Packet r;
            bool onboard = !d.call(F_ONBOARD_PROFILES, 2, {}, &r) || r.size() < 5 || r[4] != 0x02;
            if (onboard && d.call(F_ONBOARD_PROFILES, 1, {0x02})) st.hostSet = true;
        }
        st.claimed = d.call(F_RGB_EFFECTS, 5, {0x01, 0x03, 0x04});  // SetSWControl(mode 3, firmware still handles idle)
    } else if (caps.feature == F_COLOR_LED_EFFECTS) {
        st.claimed = d.call(F_COLOR_LED_EFFECTS, 8, {0x01});
    } else {
        st.claimed = true;  // per-key only / brightness only: nothing to claim
    }
    st.perKeySent = false;
    return st.claimed;
}

void release(hidpp::Device& d, const LightCaps& caps, State& st) {
    if (st.claimed) {
        if (caps.feature == F_RGB_EFFECTS || (caps.perKey && d.featureIndex(F_RGB_EFFECTS)))
            d.call(F_RGB_EFFECTS, 5, {0x01, 0x00, 0x00}, nullptr, 300);
        else if (caps.feature == F_COLOR_LED_EFFECTS)
            d.call(F_COLOR_LED_EFFECTS, 8, {0x00}, nullptr, 300);
    }
    if (st.hostSet) d.call(F_ONBOARD_PROFILES, 1, {0x01}, nullptr, 300);
    st = State{};
}

static void sendPerKey(hidpp::Device& d, const LightCaps& caps, const LightSettings& s) {
    uint32_t base = s.perKeyBase;
    // everything in the base colour (ranges of present keys), then the painted keys by colour
    std::vector<int> ids = caps.keyIds;
    std::sort(ids.begin(), ids.end());
    std::vector<std::pair<int, int>> ranges;
    for (int id : ids) {
        if (id < 1 || id > 255) continue;
        if (!ranges.empty() && ranges.back().second == id - 1) ranges.back().second = id;
        else ranges.push_back({id, id});
    }
    for (size_t i = 0; i < ranges.size(); i += 3) {
        std::vector<uint8_t> a;
        for (size_t k = i; k < ranges.size() && k < i + 3; ++k) {
            a.push_back((uint8_t)ranges[k].first);
            a.push_back((uint8_t)ranges[k].second);
            a.push_back((uint8_t)(base >> 16));
            a.push_back((uint8_t)(base >> 8));
            a.push_back((uint8_t)base);
        }
        d.callv(F_PER_KEY_LIGHTING_V2, 5, a);
    }
    std::map<uint32_t, std::vector<uint8_t>> byColor;
    for (auto& kv : s.keys)
        if (kv.second != base && kv.first > 0 && kv.first < 256) byColor[kv.second].push_back((uint8_t)kv.first);
    for (auto& kv : byColor) {
        for (size_t i = 0; i < kv.second.size(); i += 13) {
            std::vector<uint8_t> a = {(uint8_t)(kv.first >> 16), (uint8_t)(kv.first >> 8), (uint8_t)kv.first};
            for (size_t k = i; k < kv.second.size() && k < i + 13; ++k) a.push_back(kv.second[k]);
            d.callv(F_PER_KEY_LIGHTING_V2, 6, a);
        }
    }
    d.call(F_PER_KEY_LIGHTING_V2, 7, {0x00, 0, 0, 0, 0});  // frameEnd: show it
}

static std::string signature(const LightSettings& s) {
    std::string k;
    for (auto& z : s.zones)
        k += std::to_string(z.first) + ":" + std::to_string(z.second.effect) + "," + std::to_string(z.second.color) + "," +
             std::to_string(z.second.periodMs) + "," + std::to_string(z.second.intensity) + ";";
    k += s.perKeyOn ? "P" + std::to_string(s.perKeyBase) : "-";
    if (s.perKeyOn)
        for (auto& kv : s.keys) k += "," + std::to_string(kv.first) + "=" + std::to_string(kv.second);
    k += "|b" + std::to_string(s.brightness);
    return k;
}

void apply(hidpp::Device& d, const LightCaps& caps, const LightSettings& s, State& st) {
    std::string sig = signature(s);
    if (st.claimed && sig == st.lastSent) return;
    if (caps.brightnessMax && s.brightness >= 0) {
        int v = caps.brightnessMin + (caps.brightnessMax - caps.brightnessMin) * std::clamp(s.brightness, 0, 100) / 100;
        d.call(F_BRIGHTNESS, 2, {(uint8_t)(v >> 8), (uint8_t)v});
    }
    bool wantEffects = false;
    for (auto& kv : s.zones)
        if (kv.second.effect >= 0) wantEffects = true;
    bool wantPerKey = s.perKeyOn && caps.perKey;
    if (!wantEffects && !wantPerKey) {
        if (st.claimed) release(d, caps, st);
        st.lastSent.clear();
        return;
    }
    if (!claim(d, caps, st)) return;
    for (auto& z : caps.zones) {
        auto it = s.zones.find(z.index);
        LightSetting ls;
        int fx = -1;
        if (it != s.zones.end() && it->second.effect >= 0) ls = it->second, fx = ls.effect;
        if (wantPerKey && z.location == 1) {  // per-key paint sits on top of a fixed colour
            fx = FX_STATIC;
            ls.color = s.perKeyBase;
        }
        if (fx < 0) continue;
        int idx = -1;
        for (size_t e = 0; e < z.effects.size(); ++e)
            if (z.effects[e] == fx) idx = (int)e;
        if (idx < 0) continue;  // this zone can't do that effect
        std::vector<uint8_t> a = {(uint8_t)z.index, (uint8_t)idx};
        auto p = effectParams(fx, ls);
        a.insert(a.end(), p.begin(), p.end());
        a.push_back(caps.feature == F_RGB_EFFECTS ? 0x01 : 0x00);  // RAM only, never the onboard memory
        d.callv((uint16_t)caps.feature, caps.feature == F_RGB_EFFECTS ? 1 : 3, a);
    }
    if (wantPerKey) {
        sendPerKey(d, caps, s);
        if (!st.perKeySent) {  // the first frame after taking control can get lost
            sendPerKey(d, caps, s);
            st.perKeySent = true;
        }
    }
    st.lastSent = sig;
}

}  // namespace lighting
