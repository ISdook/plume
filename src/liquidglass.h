// Liquid Glass: a DirectX 11 pass that turns a rounded rectangle of the main window into an optical glass surface.
//
// Each shape is drawn by an ImGui draw-list callback at its place in the draw order, so it sees everything drawn
// underneath it (cards under a menu, the labels a sliding drop passes over). For each shape the pass copies the back
// buffer region it covers into a cached texture, then one pixel shader:
//   1. evaluates the rounded-rectangle signed distance field (anti-aliased, concentric corners),
//   2. bends the backdrop along the curved edge (and magnifies it a little inside a drop),
//   3. blurs and saturates it ("clarity" turns the blur down for clear drops),
//   4. tints it with the theme's smoked glass, then adds a thin bright line right at the edge, strongest where it
//      faces the light (upper left) with a softer bounce on the opposite side, and a slight lift along the rim,
//   5. lays a soft shadow around it, for glass that floats over content.
//
// Nothing here runs on its own: shapes are only drawn on frames the window draws anyway (Plume draws on change).
// GPU objects are created with the device and released with it (device loss, window close), and the copy texture
// is recreated only when the back buffer changes size.
#pragma once
#include <cstdint>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;
struct ImDrawList;
struct ImDrawCmd;

namespace lg {

struct Shape {
    // filled by the UI when the shape is added
    float radius = 12;         // corner radius (px)
    float bezel = 10;          // width of the curved rim that bends light (px)
    float blur = 14;           // backdrop blur radius (px); scaled down by clarity
    float refract = 6;         // how far the rim pulls the backdrop (px)
    float saturate = 1.6f;     // backdrop colour boost
    float clarity = 0;         // 0 frosted .. 1 clear (droplets, pills)
    uint32_t tint = 0;         // smoked glass colour 0xRRGGBB
    float tintA = 0.5f;        // its opacity over the refracted backdrop (in the flat interior, where text sits)
    float rimTint = 0.35f;     // the tint's opacity on the curved rim, as a fraction of tintA: the rim stays clear,
                               // so the light it bends shows in colour while the interior keeps text readable
    float specTop = 0.66f;     // the edge line where it faces the light (upper left)
    float specBottom = 0.42f;  // and its bounce on the opposite side (lower right)
    float rim = 0.09f;         // the edge line all the way round
    float line = 1.1f;         // how wide the edge line is (px)
    float lift = 0.045f;       // how much lighter the curved edge is than the flat inside
    float zoom = 1;            // magnifies what is under it (drops)
    float shadow = 0;          // soft shadow around it (0..1) and how far it reaches (px)
    float shadowR = 13;
    float floorA = 0;          // see-through window only: the pane is never clearer than this, so words on it stay readable
    uint32_t accent = 0;       // accent tint for the edge reflection
    float accentRim = 0;       // its strength
    float pointerX = 0, pointerY = 0, pointerA = 0;  // pointer sheen (screen px, 0..1); 0 = none
    bool glow = false;         // not glass: a soft round light of `tint` at `tintA`, dithered (no visible bands),
                               // filling the circle inside the rectangle (the canvas' ambient glow)
    bool halo = false;         // not glass: a thin light hugging the rounded rectangle's edge (OLED), `haloOut` px
    float haloOut = 14, haloIn = 6;  // wide outside it and `haloIn` px inside, so the glass rim above can bend it
    // set by add(): where the two marker triangles that carry the shape's on-screen corners and fade live
    int markerVtx = -1;
    bool fullRect = false;     // no marker: use rect below (foreground ghosts)
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, fade = 1;
};

// GPU objects for this device (compiles the shaders). False if the shaders can't be built: the UI then draws its
// layered ImGui glass instead.
bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx);
void shutdown();                 // releases every GPU object (safe to call twice)
bool ready();                    // init succeeded and a back buffer is set
// The swap chain's back buffer (kept with one reference) and its size. nullptr releases it before ResizeBuffers.
void setBackbuffer(ID3D11Texture2D* bb);

// The window is see-through this frame (the back buffer is premultiplied alpha and may be partly clear): panes then
// carry the alpha of what is under them. clearReady() says the shaders for that were built.
void setSeeThrough(bool on);
bool clearReady();
void beginFrame();               // forget last frame's shapes
// Adds a shape to the frame and returns its index for the callback's user data.
int add(const Shape& s);
int count();
Shape* get(int i);
// The ImGui draw callback (ImDrawCallback): draws shape (intptr_t)cmd->UserCallbackData.
void drawCallback(const ImDrawList* list, const ImDrawCmd* cmd);

// shader source, exposed so tests can check it is self-contained
const char* shaderSource();

}  // namespace lg
