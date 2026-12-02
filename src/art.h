// Plume's own drawings of mice, keyboards and racing wheels (drawn with Dear ImGui, no images).
// They show the shape of each device family and where its buttons are; they are not product photos.
#pragma once
#include "imgui.h"
#include "devicedb.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace art {

// colours that follow the app theme (accent highlights, labels next to the drawings)
void setTheme(uint32_t accent, uint32_t muted, uint32_t dim, bool light);

struct Spot {
    int id;      // button id (config.h)
    ImVec2 pos;  // centre of the button on screen
    ImVec2 a, b; // hit box
    bool round;  // drawn as a circle
};

// A mouse seen from above. `have` = button ids that exist on this mouse. `sel` / `hot` are highlighted.
// Fills `spots` with the clickable buttons. Returns the button under the cursor (or -1).
int mouse(ImDrawList* dl, ImVec2 p0, ImVec2 size, const std::string& family, const std::vector<int>& have, int sel,
          float s, std::vector<Spot>* spots = nullptr, bool interactive = true, std::vector<ImVec2>* outlineOut = nullptr);
// x of the outline's left (or right) edge at height y
float edgeX(const std::vector<ImVec2>& outline, float y, bool left);

struct Key {
    int light;          // Logitech key light id (per-key lighting), 0 = none
    int gkey;           // 1.. for G-keys, 100+n for M-keys, 200 for MR
    std::string label;
    ImVec2 a, b;        // on screen
};
// A keyboard seen from above. colors (optional): light id -> 0xRRGGBB to show per-key lighting.
void keyboard(ImDrawList* dl, ImVec2 p0, ImVec2 size, const std::string& family, int gkeys, int mkeys, bool mr,
              const std::map<int, uint32_t>* colors, uint32_t base, int hotLight, int selGkey, float s,
              std::vector<Key>* keys = nullptr, uint32_t glow = 0);

// A racing wheel. steer: -1 (full left) .. 1 (full right). leds: rev lights lit (0..5, -1 = none drawn)
void wheel(ImDrawList* dl, ImVec2 center, float radius, const std::string& family, float steerDeg, int leds, float s);
// pedals with fill levels 0..1 (count 2 or 3)
void pedals(ImDrawList* dl, ImVec2 p0, ImVec2 size, const float* levels, int count, float s);

// small picture for the device cards on the home screen
void thumb(ImDrawList* dl, ImVec2 p0, ImVec2 size, DevKind kind, const std::string& family, float s);

}  // namespace art
