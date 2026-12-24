#include "backdrop.h"
#include "theme.h"
#include <windows.h>
#include <wincodec.h>
#include <atomic>
#include <mutex>
#include <string>

namespace backdrop {
namespace {

std::mutex g_mx;
std::shared_ptr<const Image> g_img;
std::wstring g_key;  // what g_img was made from
uint32_t g_gen = 0;
std::atomic<int> g_source{Wallpaper};
std::atomic<bool> g_check{true};

// file and last change, or empty when there is no such file
std::wstring stamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    return path + L"|" + std::to_wstring(a.ftLastWriteTime.dwHighDateTime) + L"." + std::to_wstring(a.ftLastWriteTime.dwLowDateTime);
}
std::wstring wallpaperPath() {
#ifdef PLUME_STRESS
    if (const wchar_t* e = _wgetenv(L"PLUME_WALL")) return e;  // demo pictures: there is no desktop to ask
#endif
    wchar_t p[MAX_PATH] = L"";
    if (!SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, p, 0) || !p[0]) return {};  // a plain colour
    if (!stamp(p).empty()) return p;
    // the picture itself was moved or deleted: Windows keeps the copy it shows
    wchar_t t[MAX_PATH] = L"";
    DWORD n = ExpandEnvironmentStringsW(L"%APPDATA%\\Microsoft\\Windows\\Themes\\TranscodedWallpaper", t, MAX_PATH);
    return n && n <= MAX_PATH ? t : L"";
}
bool load(const std::wstring& path, Image& im) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IWICImagingFactory* f = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICBitmapScaler* sc = nullptr;
    IWICFormatConverter* cv = nullptr;
    UINT w = 0, h = 0;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
              SUCCEEDED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
              SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(fr->GetSize(&w, &h)) && w > 0 && h > 0;
    if (ok) {
        im.w = kWidth, im.h = std::clamp((int)((double)h * kWidth / w + 0.5), 16, kWidth * 4);
        im.px.resize((size_t)im.w * im.h);
        ok = SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(fr, im.w, im.h, WICBitmapInterpolationModeFant)) &&
             SUCCEEDED(f->CreateFormatConverter(&cv)) &&
             SUCCEEDED(cv->Initialize(sc, GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
             SUCCEEDED(cv->CopyPixels(nullptr, im.w * 4, (UINT)(im.px.size() * 4), (BYTE*)im.px.data()));
    }
    for (IUnknown* u : {(IUnknown*)cv, (IUnknown*)sc, (IUnknown*)fr, (IUnknown*)dec, (IUnknown*)f})
        if (u) u->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}

}  // namespace

void setSource(int source) {
    g_source = source == Colours ? Colours : Wallpaper;
    g_check = true;
}
#ifdef PLUME_STRESS
Image demoRaw() {
    Image im;
    return load(wallpaperPath(), im) ? im : Image{};
}
#endif
void recheck() { g_check = true; }

std::shared_ptr<const Image> get(uint32_t* gen) {
    std::lock_guard<std::mutex> lk(g_mx);
    uint32_t accent = theme::vivid(theme::current().accent);
    std::wstring colourKey = L"colours|" + std::to_wstring(accent);
    if (!g_img || g_check.exchange(false) || (g_key.compare(0, 8, L"colours|") == 0 && g_key != colourKey)) {
        std::wstring path = g_source == Wallpaper ? wallpaperPath() : L"", key = stamp(path);
        if (key.empty()) key = colourKey;
        if (!g_img || key != g_key) {
            auto im = std::make_shared<Image>();
            bool pic = key != colourKey && load(path, *im);
            if (pic) blur(*im, 5);
            else *im = colours(kWidth, kWidth * 10 / 16, accent, theme::rotateHue);  // (also for a picture that can't be read)
            tone(*im);
            g_img = im, g_key = key, ++g_gen;
        }
    }
    if (gen) *gen = g_gen;
    return g_img;
}

}  // namespace backdrop
