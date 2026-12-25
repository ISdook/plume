#include "liquidglass.h"
#include "imgui.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace lg {
namespace {

ID3D11Device* g_dev = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
ID3D11VertexShader* g_vs = nullptr;
ID3D11PixelShader* g_ps = nullptr;
ID3D11PixelShader* g_psClear = nullptr;      // the same glass for a see-through window
ID3D11BlendState* g_blendClear = nullptr;
bool g_see = false;
ID3D11Buffer* g_cb = nullptr;
ID3D11SamplerState* g_samp = nullptr;
ID3D11BlendState* g_blend = nullptr;
ID3D11RasterizerState* g_rs = nullptr;
ID3D11DepthStencilState* g_ds = nullptr;
ID3D11Texture2D* g_bb = nullptr;        // the back buffer (one reference)
ID3D11Texture2D* g_copy = nullptr;      // backdrop copy, same size and format as the back buffer
ID3D11ShaderResourceView* g_copySrv = nullptr;
UINT g_w = 0, g_h = 0;
DXGI_FORMAT g_fmt = DXGI_FORMAT_UNKNOWN;
std::vector<Shape> g_shapes;

template <class T> void rel(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

struct alignas(16) Consts {
    float rect[4];     // x0 y0 x1 y1 (px)
    float screen[4];   // w h 1/w 1/h
    float shape[4];    // radius bezel blur refract
    float tint[4];     // rgb a
    float light[4];    // specTop specBottom rim saturate
    float pointer[4];  // x y strength radius
    float accent[4];   // rgb strength
    float box[4];      // copied region (px): x0 y0 x1 y1, samples are clamped inside it
    float misc[4];     // fade clarity dispersion glow
    float extra[4];    // rimTint line lift zoom
    float shade[4];    // shadow, its reach, 0 0
};
static_assert(sizeof(Consts) % 16 == 0, "constant buffer size");

const char* kSrc = R"HLSL(
cbuffer C : register(b0) {
    float4 rect; float4 screen; float4 shape; float4 tint; float4 light;
    float4 pointer; float4 accent; float4 box; float4 misc; float4 extra; float4 shade;
};
Texture2D backdrop : register(t0);
SamplerState samp : register(s0);
struct V2P { float4 pos : SV_POSITION; float2 px : TEXCOORD0; };

V2P vsMain(uint id : SV_VertexID) {
    float2 c = float2(id & 1, id >> 1);
    float grow = misc.w > 1.5 ? shape.y + 1.0 : 1.0 + (shade.x > 0.0 ? shade.y * 3.5 : 0.0);  // halos and shadows reach out
    float2 p = lerp(rect.xy - grow, rect.zw + grow, c);
    V2P o;
    o.px = p;
    o.pos = float4(p.x * screen.z * 2.0 - 1.0, 1.0 - p.y * screen.w * 2.0, 0, 1);
    return o;
}

float sdRound(float2 p) {
    float2 c = (rect.xy + rect.zw) * 0.5, hs = (rect.zw - rect.xy) * 0.5;
    float r = min(shape.x, min(hs.x, hs.y));
    float2 q = abs(p - c) - hs + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
float4 fetch(float2 p) {
    p = clamp(p, box.xy + 0.5, box.zw - 0.5);
    return backdrop.SampleLevel(samp, p * screen.zw, 0);
}

// the pane's colour and coverage; `part` gets (inside the shape, its shadow, the alpha of the pane itself)
float4 pane(V2P i, out float3 part) {
    part = float3(0, 0, 0);
    float2 p = i.px;
    if (misc.w > 1.5) {
        // edge halo (OLED): light only right at the rounded edge, falling off fast on both sides, dithered
        float dh = sdRound(p);
        float w = dh > 0.0 ? shape.y : shape.z;
        float f = dh / max(w, 0.5);
        float a = tint.a * exp(-2.6 * f * f) * misc.x;
        float n = frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
        a += (n - 0.5) / 255.0;
        if (a <= 0.0) discard;
        return float4(tint.rgb, saturate(a));
    }
    if (misc.w > 0.5) {
        // ambient glow: a smooth gaussian-like falloff, dithered by half a step so a faint glow shows no bands
        float2 c = (rect.xy + rect.zw) * 0.5;
        float r = max((rect.z - rect.x) * 0.5, 1.0);
        float f = saturate(length(p - c) / r);
        float a = tint.a * exp(-3.2 * f * f) * (1.0 - f * f) * misc.x;
        float n = frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));  // interleaved gradient noise
        a += (n - 0.5) / 255.0;
        if (a <= 0.0) discard;
        return float4(tint.rgb, saturate(a));
    }
    float d = sdRound(p);
    float cov = saturate(0.5 - d);
    // the shadow it throws on what is behind it, a little below
    float sh = 0.0;
    if (shade.x > 0.0) sh = shade.x * exp(-max(sdRound(p - float2(0, shade.y * 0.46)), 0.0) / shade.y) * (1.0 - cov);
    if (cov <= 0.0) {
        float n0 = frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
        float a0 = sh * misc.x + (n0 - 0.5) / 255.0;
        if (a0 <= 0.002) discard;
        part = float3(0, saturate(a0), 0);
        return float4(0, 0, 0, saturate(a0));
    }
    // outward normal of the rounded rectangle (gradient of the distance field)
    float2 n = float2(sdRound(p + float2(0.7, 0)) - sdRound(p - float2(0.7, 0)),
                      sdRound(p + float2(0, 0.7)) - sdRound(p - float2(0, 0.7)));
    n /= max(length(n), 1e-4);
    float bezel = max(shape.y, 1.0);
    float t = saturate(1.0 + d / bezel);                 // 1 at the edge, 0 inside the flat interior
    float lens = 1.0 - sqrt(saturate(1.0 - t * t));      // circular profile: steep only near the edge
    float2 c0 = (rect.xy + rect.zw) * 0.5;
    float2 q = c0 + (p - c0) / max(extra.w, 0.5);         // a drop magnifies what is under it
    float2 off = -n * shape.w * lens;                    // and its edge squeezes the inside outwards, like a lens
    float clarity = misc.y;
    float br = shape.z * (1.0 - clarity);

    // frosted interior: a 16-tap golden-angle disc, plus the centre
    float4 acc = fetch(q + off);
    float wsum = 1.0;
    if (br > 0.5) {
        float turn = frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))) * 6.2831853;  // no visible rings
        [unroll] for (int k = 1; k <= 16; ++k) {
            float fk = (float)k;
            float a = fk * 2.39996323 + turn;
            float rr = br * sqrt(fk / 16.0);
            float w = 1.0 - 0.5 * (fk / 16.0);
            acc += fetch(q + off + float2(cos(a), sin(a)) * rr) * w;
            wsum += w;
        }
    }
    float3 col = acc.rgb / wsum;
    float under = acc.a / wsum;                          // 1 unless the window is see-through
    // vibrancy: saturate what shows through, then smoke it with the theme's tint
    float l = dot(col, float3(0.2126, 0.7152, 0.0722));
    col = max(l + (col - l) * light.w, 0.0);
    // see-through only (0 otherwise): a dark backing under the pane, so words on it stay readable over any desktop
    float dark = shade.z * lerp(1.0, 0.75, t * t * t);
    col = col * (1.0 - dark) + float3(0.040, 0.055, 0.095) * dark;
    under += (1.0 - under) * dark;
    float smoke = tint.a * lerp(1.0, extra.x, t * t * t);    // the curved edge stays clearer
    col = lerp(col, tint.rgb, smoke);

    // light: one thin line hugging the edge, bright where it faces the upper left, softer on the far side
    float2 L = normalize(float2(-0.55, -0.83));
    float facing = dot(n, L);
    float wd = max(extra.y, 0.5);
    float e = (d + wd) / wd;
    float edge = exp(-e * e);
    float up = saturate(facing), lo = saturate(-facing);
    col += edge * (light.z + light.x * up * up + light.y * lo * lo * lo);
    col += t * t * t * extra.z;
    col += accent.rgb * accent.w * edge;                 // a trace of the accent in the edge (selected things)
    // pointer sheen: a soft bloom that follows the cursor over interactive glass
    if (pointer.z > 0.0) {
        float2 dp = p - pointer.xy;
        col += pointer.z * 0.10 * exp(-dot(dp, dp) / max(2.0 * pointer.w * pointer.w, 1.0));
    }
    float al = cov + sh;
    float3 lit = saturate(col);
    part = float3(cov, sh, max(under + (1.0 - under) * smoke, max(lit.r, max(lit.g, lit.b))));
    return float4(lit * (cov / max(al, 1e-4)), al * misc.x);
}

float4 psMain(V2P i) : SV_TARGET {
    float3 part;
    return pane(i, part);
}

// See-through window: the back buffer is premultiplied alpha, and a pane replaces what it covers, alpha included
// (dual-source blending: premultiplied colour in c, how much of the pixel it takes in k).
struct Clear { float4 c : SV_TARGET0; float4 k : SV_TARGET1; };
Clear psClear(V2P i) {
    float3 part;
    float4 o = pane(i, part);
    Clear r;
    if (misc.w > 0.5 || part.x <= 0.0) {                 // lights and shadows just lie over it
        r.c = float4(o.rgb * o.a, o.a);
        r.k = o.aaaa;
        return r;
    }
    float al = max(part.x + part.y, 1e-4);
    float3 lit = o.rgb * (al / part.x);
    r.c = float4(lit * part.x, part.z * part.x + part.y) * misc.x;
    r.k = (al * misc.x).xxxx;
    return r;
}
)HLSL";

ID3DBlob* compile(const char* entry, const char* target) {
    ID3DBlob *code = nullptr, *err = nullptr;
    HRESULT hr = D3DCompile(kSrc, strlen(kSrc), "liquidglass", nullptr, nullptr, entry, target,
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (err) err->Release();
    if (FAILED(hr)) {
        rel(code);
        return nullptr;
    }
    return code;
}

void releaseCopy() {
    rel(g_copySrv);
    rel(g_copy);
}

}  // namespace

const char* shaderSource() { return kSrc; }

bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    shutdown();
    if (!dev || !ctx) return false;
    ID3DBlob* vs = compile("vsMain", "vs_4_0");
    ID3DBlob* ps = vs ? compile("psMain", "ps_4_0") : nullptr;
    bool ok = vs && ps;
    if (ok) ok = SUCCEEDED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vs));
    if (ok) ok = SUCCEEDED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_ps));
    rel(vs);
    rel(ps);
    if (ok) {  // optional: without these the window just can't be see-through
        ID3DBlob* pc = compile("psClear", "ps_4_0");
        if (pc) dev->CreatePixelShader(pc->GetBufferPointer(), pc->GetBufferSize(), nullptr, &g_psClear);
        rel(pc);
        D3D11_BLEND_DESC bd{};
        auto& rt = bd.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlend = rt.DestBlendAlpha = D3D11_BLEND_INV_SRC1_ALPHA;
        rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        dev->CreateBlendState(&bd, &g_blendClear);
    }
    if (ok) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(Consts);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        ok = SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &g_cb));
    }
    if (ok) {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        ok = SUCCEEDED(dev->CreateSamplerState(&sd, &g_samp));
    }
    if (ok) {
        D3D11_BLEND_DESC bd{};
        auto& rt = bd.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        ok = SUCCEEDED(dev->CreateBlendState(&bd, &g_blend));
    }
    if (ok) {
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.ScissorEnable = TRUE;
        rd.DepthClipEnable = TRUE;
        ok = SUCCEEDED(dev->CreateRasterizerState(&rd, &g_rs));
    }
    if (ok) {
        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthEnable = FALSE;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        dd.StencilEnable = FALSE;
        ok = SUCCEEDED(dev->CreateDepthStencilState(&dd, &g_ds));
    }
    if (!ok) {
        shutdown();
        return false;
    }
    g_dev = dev;
    g_dev->AddRef();
    g_ctx = ctx;
    g_ctx->AddRef();
    return true;
}

void shutdown() {
    g_shapes.clear();
    releaseCopy();
    rel(g_bb);
    rel(g_ds);
    rel(g_rs);
    rel(g_blend);
    rel(g_blendClear);
    rel(g_psClear);
    rel(g_samp);
    rel(g_cb);
    rel(g_ps);
    rel(g_vs);
    rel(g_ctx);
    rel(g_dev);
    g_w = g_h = 0;
    g_fmt = DXGI_FORMAT_UNKNOWN;
}

bool ready() { return g_dev && g_ps && g_bb; }
bool clearReady() { return ready() && g_psClear && g_blendClear; }
void setSeeThrough(bool on) { g_see = on; }

void setBackbuffer(ID3D11Texture2D* bb) {
    if (bb == g_bb) return;
    rel(g_bb);
    if (!bb || !g_dev) {
        releaseCopy();
        g_w = g_h = 0;
        return;
    }
    D3D11_TEXTURE2D_DESC d{};
    bb->GetDesc(&d);
    if (d.SampleDesc.Count != 1) return;  // a multisampled back buffer can't be copied this way: no glass pass
    g_bb = bb;
    g_bb->AddRef();
    if (g_copy && d.Width == g_w && d.Height == g_h && d.Format == g_fmt) return;
    releaseCopy();
    D3D11_TEXTURE2D_DESC cd{};
    cd.Width = d.Width;
    cd.Height = d.Height;
    cd.MipLevels = 1;
    cd.ArraySize = 1;
    cd.Format = d.Format;
    cd.SampleDesc.Count = 1;
    cd.Usage = D3D11_USAGE_DEFAULT;
    cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g_dev->CreateTexture2D(&cd, nullptr, &g_copy)) || FAILED(g_dev->CreateShaderResourceView(g_copy, nullptr, &g_copySrv))) {
        releaseCopy();
        rel(g_bb);
        return;
    }
    g_w = d.Width, g_h = d.Height, g_fmt = d.Format;
}

void beginFrame() { g_shapes.clear(); }
int add(const Shape& s) {
    g_shapes.push_back(s);
    return (int)g_shapes.size() - 1;
}
int count() { return (int)g_shapes.size(); }
Shape* get(int i) { return i >= 0 && i < (int)g_shapes.size() ? &g_shapes[i] : nullptr; }

void drawCallback(const ImDrawList* list, const ImDrawCmd* cmd) {
    if (!ready() || !g_copy || !cmd) return;
    Shape* sp = get((int)(intptr_t)cmd->UserCallbackData);
    if (!sp) return;
    Shape s = *sp;
    // the shape's corners and fade as they are now, after every motion transform touched the marker vertices
    if (!s.fullRect && list && s.markerVtx >= 0 && s.markerVtx + 3 < list->VtxBuffer.Size) {
        const ImDrawVert& a = list->VtxBuffer[s.markerVtx];
        const ImDrawVert& b = list->VtxBuffer[s.markerVtx + 3];
        s.x0 = a.pos.x, s.y0 = a.pos.y, s.x1 = b.pos.x, s.y1 = b.pos.y;
        s.fade = ((a.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.f;
    }
    if (s.fade <= 0.004f || s.x1 - s.x0 < 1 || s.y1 - s.y0 < 1) return;
    if (s.glow || s.halo) s.blur = s.refract = 0, s.clarity = 1;

    // scissor: the command's clip rect, on the back buffer
    float cx0 = std::max(0.f, cmd->ClipRect.x), cy0 = std::max(0.f, cmd->ClipRect.y);
    float cx1 = std::min((float)g_w, cmd->ClipRect.z), cy1 = std::min((float)g_h, cmd->ClipRect.w);
    if (cx1 <= cx0 || cy1 <= cy0) return;
    float reach = s.halo ? s.haloOut + 1 : 1 + (s.shadow > 0 ? s.shadowR * 3.5f : 0);
    if (s.x1 + reach <= cx0 || s.x0 - reach >= cx1 || s.y1 + reach <= cy0 || s.y0 - reach >= cy1) return;  // scrolled out of view

    // copy the backdrop this shape can sample: its rectangle plus everything the rim and blur reach
    float m = s.refract * 1.2f + s.blur * (1.f - s.clarity) + 4.f;
    D3D11_BOX box;
    box.left = (UINT)std::clamp((int)std::floor(s.x0 - m), 0, (int)g_w);
    box.top = (UINT)std::clamp((int)std::floor(s.y0 - m), 0, (int)g_h);
    box.right = (UINT)std::clamp((int)std::ceil(s.x1 + m), 0, (int)g_w);
    box.bottom = (UINT)std::clamp((int)std::ceil(s.y1 + m), 0, (int)g_h);
    box.front = 0, box.back = 1;
    if (box.right <= box.left || box.bottom <= box.top) return;
    if (!s.glow && !s.halo) g_ctx->CopySubresourceRegion(g_copy, 0, box.left, box.top, 0, g_bb, 0, &box);  // lights need no backdrop

    Consts c{};
    auto rgb = [](uint32_t v, float* o) {
        o[0] = ((v >> 16) & 255) / 255.f, o[1] = ((v >> 8) & 255) / 255.f, o[2] = (v & 255) / 255.f;
    };
    c.rect[0] = s.x0, c.rect[1] = s.y0, c.rect[2] = s.x1, c.rect[3] = s.y1;
    c.screen[0] = (float)g_w, c.screen[1] = (float)g_h, c.screen[2] = 1.f / g_w, c.screen[3] = 1.f / g_h;
    c.shape[0] = s.radius, c.shape[1] = s.bezel, c.shape[2] = s.blur, c.shape[3] = s.refract;
    rgb(s.tint, c.tint), c.tint[3] = s.tintA;
    c.light[0] = s.specTop, c.light[1] = s.specBottom, c.light[2] = s.rim, c.light[3] = s.saturate;
    c.pointer[0] = s.pointerX, c.pointer[1] = s.pointerY, c.pointer[2] = s.pointerA;
    c.pointer[3] = std::max(18.f, std::min(s.x1 - s.x0, s.y1 - s.y0) * 0.9f);
    rgb(s.accent, c.accent), c.accent[3] = s.accentRim;
    c.box[0] = (float)box.left, c.box[1] = (float)box.top, c.box[2] = (float)box.right, c.box[3] = (float)box.bottom;
    c.misc[0] = std::clamp(s.fade, 0.f, 1.f), c.misc[1] = std::clamp(s.clarity, 0.f, 1.f), c.misc[2] = 0, c.misc[3] = s.halo ? 2.f : s.glow ? 1.f : 0.f;
    if (s.halo) c.shape[1] = s.haloOut, c.shape[2] = s.haloIn;
    c.extra[0] = std::clamp(s.rimTint, 0.f, 1.f), c.extra[1] = s.line, c.extra[2] = s.lift, c.extra[3] = s.zoom;
    c.shade[0] = s.glow || s.halo ? 0.f : s.shadow, c.shade[1] = std::max(1.f, s.shadowR);
    bool see = g_see && g_psClear && g_blendClear;
    c.shade[2] = see ? std::clamp(s.floorA, 0.f, 1.f) : 0.f;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(g_ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    memcpy(ms.pData, &c, sizeof c);
    g_ctx->Unmap(g_cb, 0);

    D3D11_VIEWPORT vp{};
    vp.Width = (float)g_w, vp.Height = (float)g_h, vp.MaxDepth = 1.f;
    g_ctx->RSSetViewports(1, &vp);
    D3D11_RECT sr = {(LONG)cx0, (LONG)cy0, (LONG)cx1, (LONG)cy1};
    g_ctx->RSSetScissorRects(1, &sr);
    g_ctx->RSSetState(g_rs);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    g_ctx->VSSetShader(g_vs, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetShader(see ? g_psClear : g_ps, nullptr, 0);
    g_ctx->PSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetShaderResources(0, 1, &g_copySrv);
    g_ctx->PSSetSamplers(0, 1, &g_samp);
    const float bf[4] = {0, 0, 0, 0};
    g_ctx->OMSetBlendState(see ? g_blendClear : g_blend, bf, 0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(g_ds, 0);
    g_ctx->Draw(4, 0);
    // unbind the copy so the next shape can write it; ImGui's own state comes back with ResetRenderState
    ID3D11ShaderResourceView* none = nullptr;
    g_ctx->PSSetShaderResources(0, 1, &none);
}

}  // namespace lg
