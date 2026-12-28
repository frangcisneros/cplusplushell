#pragma once
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <math.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>

namespace ui {

// ---------- Unified Design System Tokens (4px spatial grid, concentric radii) ----------
namespace ds {
    static constexpr float SP_XS = 4.0f;
    static constexpr float SP_SM = 8.0f;
    static constexpr float SP_MD = 12.0f;
    static constexpr float SP_LG = 16.0f;
    static constexpr float SP_XL = 20.0f;

    static constexpr float R_CARD = 10.0f;   // Outer floating panel radius
    static constexpr float R_ITEM = 6.0f;    // Row / button / hover pill (concentric inner)
    static constexpr float R_MEDIA = 6.0f;   // Popup cover art
    static constexpr float R_THUMB = 5.0f;   // Taskbar 32x32 cover art

    static constexpr float BORDER_W = 1.0f;
    static constexpr float RIM_DARK = 0.12f;
    static constexpr float RIM_LIGHT = 0.09f;
    static constexpr float DIVIDER_A = 0.09f;
    static constexpr float HOVER_DARK = 0.09f;
    static constexpr float HOVER_LIGHT = 0.06f;
    static constexpr float SEL_DARK = 0.11f;
    static constexpr float SEL_LIGHT = 0.07f;
    static constexpr float TRACK_A = 0.20f;
    static constexpr float GLASS_DARK = 0.76f;
    static constexpr float GLASS_LIGHT = 0.80f;
}

// ---------- Damped harmonic oscillator spring (60/120/144Hz smooth) ----------
struct Spring {
    float value = 0.0f;
    float target = 0.0f;
    float velocity = 0.0f;
    float stiffness = 360.0f;
    float damping = 30.0f;

    Spring() = default;
    Spring(float init, float k, float c) : value(init), target(init), stiffness(k), damping(c) {}

    void snap(float v) { value = target = v; velocity = 0.0f; }

    bool step(float dt_raw, float eps_v = 0.05f, float eps_vel = 0.05f) {
        float dt = std::clamp(dt_raw, 0.001f, 0.032f);
        float h = dt * 0.5f;
        for (int i = 0; i < 2; ++i) {
            float f = -stiffness * (value - target) - damping * velocity;
            velocity += f * h;
            value += velocity * h;
        }
        if (fabsf(value - target) < eps_v && fabsf(velocity) < eps_vel) {
            value = target;
            velocity = 0.0f;
            return false;
        }
        return true;
    }

    bool step_norm(float dt_raw) { return step(dt_raw, 0.002f, 0.005f); }
};

// ---------- Theme & Windows accent ----------
struct Theme {
    bool dark = true;
    float ar = 0.0f, ag = 0.47f, ab = 0.83f;

    void refresh() {
        DWORD val = 0, sz = 4;
        if (RegGetValueW(HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS) {
            dark = (val == 0);
        }
        val = 0; sz = 4;
        if (RegGetValueW(HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\DWM",
                L"AccentColor", RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS && val != 0) {
            ar = (val & 0xFF) / 255.0f;
            ag = ((val >> 8) & 0xFF) / 255.0f;
            ab = ((val >> 16) & 0xFF) / 255.0f;
        }
    }

    float fg() const { return dark ? 1.0f : 0.08f; }
    float sec_a() const { return dark ? 0.56f : 0.52f; }
};

// ---------- DWM / Windows 11 Acrylic & Corners ----------
inline void apply_acrylic(HWND hwnd, bool dark, uint8_t opacity) {
    struct AccentPolicy { int state; int flags; uint32_t color; int anim; };
    struct WCAData { int attr; void *data; size_t size; };
    HMODULE mod = GetModuleHandleW(L"user32.dll");
    if (!mod) return;
    using SetWCA = BOOL(WINAPI *)(HWND, WCAData *);
    auto fn = reinterpret_cast<SetWCA>(GetProcAddress(mod, "SetWindowCompositionAttribute"));
    if (!fn) return;
    uint32_t base = dark ? 0x111114u : 0xF5F5F7u;
    uint32_t b = base & 0xFF, g = (base >> 8) & 0xFF, r = (base >> 16) & 0xFF;
    uint32_t col = ((uint32_t)opacity << 24) | (b << 16) | (g << 8) | r;
    AccentPolicy p = { opacity == 0 ? 0 : 4, 2, opacity == 0 ? 0u : col, 0 };
    WCAData d = { 19, &p, sizeof(p) };
    fn(hwnd, &d);
}
inline void dark_frame(HWND h, bool dark) { int v = dark ? 1 : 0; DwmSetWindowAttribute(h, 20, &v, 4); }
inline void round_corners(HWND h, bool on) { int v = on ? 2 : 1; DwmSetWindowAttribute(h, 33, &v, 4); }
inline void border_none(HWND h) { int v = (int)0xFFFFFFFEu; DwmSetWindowAttribute(h, 34, &v, 4); }
inline void disable_dwm_transitions(HWND h) { int v = 1; DwmSetWindowAttribute(h, 3, &v, 4); }
inline void extend_glass(HWND h) { MARGINS m = { -1, -1, -1, -1 }; DwmExtendFrameIntoClientArea(h, &m); }

// ---------- Fullscreen game/app detection (both exclusive D3D & borderless) ----------
inline bool is_exclusive_d3d_fullscreen() {
    QUERY_USER_NOTIFICATION_STATE q = QUNS_ACCEPTS_NOTIFICATIONS;
    return SUCCEEDED(SHQueryUserNotificationState(&q)) && q == QUNS_RUNNING_D3D_FULL_SCREEN;
}

inline bool is_fullscreen_on(HWND target) {
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) return is_exclusive_d3d_fullscreen();

    wchar_t cls[64]{};
    GetClassNameW(fg, cls, 64);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
        wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
        wcscmp(cls, L"CppSpotlightWnd") == 0 || wcscmp(cls, L"CppVolumePillWnd") == 0 ||
        wcscmp(cls, L"CppMediaPillWnd") == 0) {
        return false;
    }

    HMONITOR fg_mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (target) {
        HMONITOR t_mon = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
        if (fg_mon != t_mon) return false;
    }

    if (is_exclusive_d3d_fullscreen()) return true;

    RECT r{};
    if (!GetWindowRect(fg, &r)) return false;
    MONITORINFO mi{ sizeof(mi) };
    if (!GetMonitorInfoW(fg_mon, &mi)) return false;
    const RECT &m = mi.rcMonitor;
    return r.left <= m.left + 2 && r.top <= m.top + 2 && r.right >= m.right - 2 && r.bottom >= m.bottom - 2;
}

// ---------- Shared Direct2D / DirectWrite / WIC Factory ----------
struct D2DEngine {
    ID2D1Factory *d2d = nullptr;
    IDWriteFactory *dw = nullptr;
    IWICImagingFactory *wic = nullptr;

    bool init() {
        if (d2d) return true;
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d))) return false;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown **>(&dw)))) return false;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
        return true;
    }

    ~D2DEngine() {
        if (wic) wic->Release();
        if (dw) dw->Release();
        if (d2d) d2d->Release();
    }
};

// ---------- Per-window Direct2D Surface ----------
struct Surface {
    D2DEngine *eng = nullptr;
    HWND hwnd = nullptr;
    int w = 1, h = 1;
    ID2D1HwndRenderTarget *rt = nullptr;
    ID2D1SolidColorBrush *brush = nullptr;
    std::unordered_map<uint64_t, IDWriteTextFormat *> fmts;
    std::unordered_map<std::wstring, ID2D1Bitmap *> icons;
    ID2D1Bitmap *art_bmp = nullptr;
    uint64_t art_key = 0;
    float dom_r = 0.40f, dom_g = 0.55f, dom_b = 0.90f;
    bool has_dom = false;

    bool open(D2DEngine *e, HWND hw, int width, int height) {
        eng = e; hwnd = hw; w = std::max(1, width); h = std::max(1, height);
        return recreate();
    }

    bool recreate() {
        close_rt();
        if (!eng || !eng->init() || !hwnd) return false;
        auto props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        auto hp = D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU((UINT32)w, (UINT32)h), D2D1_PRESENT_OPTIONS_NONE);
        if (FAILED(eng->d2d->CreateHwndRenderTarget(props, hp, &rt)) || !rt) {
            props.type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
            if (FAILED(eng->d2d->CreateHwndRenderTarget(props, hp, &rt)) || !rt) return false;
        }
        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush);
        return brush != nullptr;
    }

    void close_rt() {
        if (art_bmp) { art_bmp->Release(); art_bmp = nullptr; }
        art_key = 0;
        for (auto &kv : icons) if (kv.second) kv.second->Release();
        icons.clear();
        if (brush) { brush->Release(); brush = nullptr; }
        if (rt) { rt->Release(); rt = nullptr; }
    }

    ~Surface() {
        close_rt();
        for (auto &kv : fmts) if (kv.second) kv.second->Release();
    }

    void resize(int nw, int nh) {
        nw = std::max(1, nw); nh = std::max(1, nh);
        if (!rt) { w = nw; h = nh; recreate(); return; }
        if (nw == w && nh == h) return;
        w = nw; h = nh;
        if (FAILED(rt->Resize(D2D1::SizeU((UINT32)nw, (UINT32)nh)))) recreate();
    }

    bool begin() {
        if (!rt && !recreate()) return false;
        rt->BeginDraw();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        return true;
    }
    void end() {
        if (!rt) return;
        if (rt->EndDraw() == D2DERR_RECREATE_TARGET) recreate();
    }
    void clear(float r, float g, float b, float a) { if (rt) rt->Clear(D2D1::ColorF(r, g, b, a)); }
    void col(float r, float g, float b, float a) { brush->SetColor(D2D1::ColorF(r, g, b, a)); }

    void fill_round(float x, float y, float rw, float rh, float rad, float r, float g, float b, float a) {
        if (rw <= 0 || rh <= 0 || a <= 0.002f) return;
        col(r, g, b, a);
        if (rad <= 0.0f) rt->FillRectangle(D2D1::RectF(x, y, x + rw, y + rh), brush);
        else rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + rw, y + rh), rad, rad), brush);
    }
    void stroke_round(float x, float y, float rw, float rh, float rad, float sw, float r, float g, float b, float a) {
        if (rw <= 0 || rh <= 0 || a <= 0.002f) return;
        col(r, g, b, a);
        if (rad <= 0.0f) rt->DrawRectangle(D2D1::RectF(x, y, x + rw, y + rh), brush, sw);
        else rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + rw, y + rh), rad, rad), brush, sw);
    }
    void fill_circle(float cx, float cy, float rad, float r, float g, float b, float a) {
        if (rad <= 0 || a <= 0.002f) return;
        col(r, g, b, a);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), brush);
    }
    void stroke_circle(float cx, float cy, float rad, float sw, float r, float g, float b, float a) {
        if (rad <= 0 || a <= 0.002f) return;
        col(r, g, b, a);
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), brush, sw);
    }
    void line(float x0, float y0, float x1, float y1, float sw, float r, float g, float b, float a) {
        if (a <= 0.002f) return;
        col(r, g, b, a);
        rt->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), brush, sw);
    }

    void poly(const D2D1_POINT_2F *pts, size_t n, bool closed, bool fill, float sw, float r, float g, float b, float a) {
        if (!rt || n < 2 || a <= 0.002f) return;
        ID2D1PathGeometry *pg = nullptr;
        if (FAILED(eng->d2d->CreatePathGeometry(&pg)) || !pg) return;
        ID2D1GeometrySink *sink = nullptr;
        if (SUCCEEDED(pg->Open(&sink)) && sink) {
            sink->BeginFigure(pts[0], fill ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLines(pts + 1, (UINT32)(n - 1));
            sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
            sink->Close();
            sink->Release();
            col(r, g, b, a);
            if (fill) rt->FillGeometry(pg, brush); else rt->DrawGeometry(pg, brush, sw);
        }
        pg->Release();
    }

    void fill_tri(float ax, float ay, float bx, float by, float cx, float cy, float r, float g, float b, float a) {
        D2D1_POINT_2F pts[3] = { {ax, ay}, {bx, by}, {cx, cy} };
        poly(pts, 3, true, true, 1.0f, r, g, b, a);
    }

    IDWriteTextFormat *fmt_family(const wchar_t *family, float size, int weight, int align) {
        uint64_t fh = 1469598103934665603ULL;
        for (const wchar_t *p = family; *p; ++p) { fh ^= (uint64_t)*p; fh *= 1099511628211ULL; }
        uint64_t key = fh ^ (((uint64_t)(uint32_t)(size * 10.0f) << 32) | ((uint64_t)(uint32_t)weight << 4) | (uint64_t)(align & 3));
        auto it = fmts.find(key);
        if (it != fmts.end()) return it->second;
        IDWriteTextFormat *f = nullptr;
        if (FAILED(eng->dw->CreateTextFormat(family, nullptr, (DWRITE_FONT_WEIGHT)weight,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &f)) || !f) {
            return nullptr;
        }
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        f->SetTextAlignment(align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : (align == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING));
        IDWriteInlineObject *trim = nullptr;
        if (SUCCEEDED(eng->dw->CreateEllipsisTrimmingSign(f, &trim)) && trim) {
            DWRITE_TRIMMING tr = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            f->SetTrimming(&tr, trim);
            trim->Release();
        }
        fmts[key] = f;
        return f;
    }

    IDWriteTextFormat *fmt(float size, int weight, int align) {
        if (auto *f = fmt_family(L"Segoe UI Variable Text", size, weight, align)) return f;
        return fmt_family(L"Segoe UI", size, weight, align);
    }

    IDWriteTextFormat *fmt_display(float size, int weight, int align) {
        if (auto *f = fmt_family(L"Segoe UI Variable Display", size, weight, align)) return f;
        return fmt(size, weight, align);
    }

    IDWriteTextFormat *fmt_fluent(float size) {
        if (auto *f = fmt_family(L"Segoe Fluent Icons", size, 400, 1)) return f;
        return fmt_family(L"Segoe MDL2 Assets", size, 400, 1);
    }

    void text(const std::wstring &s, float x, float y, float rw, float rh, float size, int weight, int align, float r, float g, float b, float a) {
        if (s.empty() || rw <= 0 || rh <= 0 || a <= 0.002f) return;
        auto *f = fmt(size, weight, align);
        if (!f) return;
        col(r, g, b, a);
        rt->DrawText(s.c_str(), (UINT32)s.size(), f, D2D1::RectF(x, y, x + rw, y + rh), brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    void text_display(const std::wstring &s, float x, float y, float rw, float rh, float size, int weight, int align, float r, float g, float b, float a) {
        if (s.empty() || rw <= 0 || rh <= 0 || a <= 0.002f) return;
        auto *f = fmt_display(size, weight, align);
        if (!f) return;
        col(r, g, b, a);
        rt->DrawText(s.c_str(), (UINT32)s.size(), f, D2D1::RectF(x, y, x + rw, y + rh), brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    void text_tabular(const std::wstring &s, float x, float y, float rw, float rh, float size, int weight, int align, float r, float g, float b, float a) {
        if (s.empty() || rw <= 0 || rh <= 0 || a <= 0.002f) return;
        auto *f = fmt(size, weight, align);
        if (!f) return;
        IDWriteTextLayout *layout = nullptr;
        if (FAILED(eng->dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, rw, rh, &layout)) || !layout) return;
        IDWriteTypography *typo = nullptr;
        if (SUCCEEDED(eng->dw->CreateTypography(&typo)) && typo) {
            DWRITE_FONT_FEATURE feat = { DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1 };
            typo->AddFontFeature(feat);
            DWRITE_TEXT_RANGE rng = { 0, (UINT32)s.size() };
            layout->SetTypography(typo, rng);
            typo->Release();
        }
        col(r, g, b, a);
        rt->DrawTextLayout(D2D1::Point2F(x, y), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        layout->Release();
    }

    float measure_fmt(IDWriteTextFormat *f, const std::wstring &s) {
        if (s.empty() || !f) return 0.0f;
        IDWriteTextLayout *l = nullptr;
        if (FAILED(eng->dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 4000.0f, 100.0f, &l)) || !l) return 0.0f;
        DWRITE_TEXT_METRICS m = {};
        l->GetMetrics(&m);
        l->Release();
        return m.widthIncludingTrailingWhitespace;
    }

    float measure(const std::wstring &s, float size, int weight) {
        return measure_fmt(fmt(size, weight, 0), s);
    }

    float measure_display(const std::wstring &s, float size, int weight) {
        return measure_fmt(fmt_display(size, weight, 0), s);
    }

    bool glyph(wchar_t ch, float cx, float cy, float z, float r, float g, float b, float a, float rot_deg = 0.0f) {
        if (!rt || a <= 0.002f) return false;
        auto *f = fmt_fluent(z);
        if (!f) return false;
        col(r, g, b, a);
        if (rot_deg != 0.0f) {
            D2D1_MATRIX_3X2_F prev;
            rt->GetTransform(&prev);
            rt->SetTransform(D2D1::Matrix3x2F::Rotation(rot_deg, D2D1::Point2F(cx, cy)) * prev);
            rt->DrawText(&ch, 1, f, D2D1::RectF(cx - z, cy - z, cx + z, cy + z), brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
            rt->SetTransform(prev);
        } else {
            rt->DrawText(&ch, 1, f, D2D1::RectF(cx - z, cy - z, cx + z, cy + z), brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
        }
        return true;
    }

    bool draw_icon(const std::wstring &path, float x, float y, float sz, float a = 1.0f) {
        if (path.empty() || !rt || a <= 0.01f) return false;
        ID2D1Bitmap *bmp = nullptr;
        auto it = icons.find(path);
        if (it != icons.end()) {
            bmp = it->second;
        } else {
            SHFILEINFOW sfi = {};
            if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
                IWICBitmap *wb = nullptr;
                if (SUCCEEDED(eng->wic->CreateBitmapFromHICON(sfi.hIcon, &wb)) && wb) {
                    IWICFormatConverter *cv = nullptr;
                    if (SUCCEEDED(eng->wic->CreateFormatConverter(&cv)) && cv) {
                        if (SUCCEEDED(cv->Initialize(wb, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                            rt->CreateBitmapFromWicBitmap(cv, nullptr, &bmp);
                        }
                        cv->Release();
                    }
                    wb->Release();
                }
                DestroyIcon(sfi.hIcon);
            }
            icons[path] = bmp;
        }
        if (!bmp) return false;
        rt->DrawBitmap(bmp, D2D1::RectF(x, y, x + sz, y + sz), a, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        return true;
    }

    // Decodes encoded image bytes (PNG/JPEG/BMP from GSMTC thumbnail) into a crisp ID2D1Bitmap
    // and extracts the saturation-weighted dominant color (matching original Rust gfx.rs).
    void update_art(const std::vector<uint8_t> &bytes, uint64_t key) {
        if (!rt || key == art_key) return;
        if (art_bmp) { art_bmp->Release(); art_bmp = nullptr; }
        art_key = key;
        has_dom = false;
        if (bytes.empty()) return;
        IWICStream *stream = nullptr;
        if (FAILED(eng->wic->CreateStream(&stream)) || !stream) return;
        if (SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE *>(bytes.data()), (DWORD)bytes.size()))) {
            IWICBitmapDecoder *dec = nullptr;
            if (SUCCEEDED(eng->wic->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &dec)) && dec) {
                IWICBitmapFrameDecode *frame = nullptr;
                if (SUCCEEDED(dec->GetFrame(0, &frame)) && frame) {
                    IWICFormatConverter *cv = nullptr;
                    if (SUCCEEDED(eng->wic->CreateFormatConverter(&cv)) && cv) {
                        if (SUCCEEDED(cv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                            rt->CreateBitmapFromWicBitmap(cv, nullptr, &art_bmp);
                            // Extract dominant color from a 20x20 Fant-scaled copy.
                            IWICBitmapScaler *scaler = nullptr;
                            if (SUCCEEDED(eng->wic->CreateBitmapScaler(&scaler)) && scaler) {
                                if (SUCCEEDED(scaler->Initialize(cv, 20, 20, WICBitmapInterpolationModeFant))) {
                                    uint8_t px[20 * 20 * 4]{};
                                    WICRect rc = { 0, 0, 20, 20 };
                                    if (SUCCEEDED(scaler->CopyPixels(&rc, 80, sizeof(px), px))) {
                                        float sr = 0, sg = 0, sb = 0, n = 0;
                                        for (int i = 0; i < 20 * 20; ++i) {
                                            float b = px[i * 4 + 0], g = px[i * 4 + 1], r = px[i * 4 + 2];
                                            float mx = std::max({ r, g, b }), mn = std::min({ r, g, b });
                                            float sat = mx > 0.0f ? (mx - mn) / mx : 0.0f;
                                            float wt = 0.15f + sat * 2.0f;
                                            sr += r * wt; sg += g * wt; sb += b * wt; n += wt;
                                        }
                                        if (n > 0.0f) {
                                            float r = sr / n / 255.0f, g = sg / n / 255.0f, b = sb / n / 255.0f;
                                            float mx = std::max({ r, g, b }), mn = std::min({ r, g, b });
                                            if (mx > 0.0f) {
                                                float l = (mx + mn) * 0.5f, boost = 1.25f;
                                                r = std::clamp(l + (r - l) * boost, 0.0f, 1.0f);
                                                g = std::clamp(l + (g - l) * boost, 0.0f, 1.0f);
                                                b = std::clamp(l + (b - l) * boost, 0.0f, 1.0f);
                                            }
                                            float lum = 0.299f * r + 0.587f * g + 0.114f * b;
                                            if (lum < 0.35f) {
                                                r = std::min(1.0f, r * 1.4f + 0.08f);
                                                g = std::min(1.0f, g * 1.4f + 0.08f);
                                                b = std::min(1.0f, b * 1.4f + 0.08f);
                                            }
                                            dom_r = r; dom_g = g; dom_b = b; has_dom = true;
                                        }
                                    }
                                }
                                scaler->Release();
                            }
                        }
                        cv->Release();
                    }
                    frame->Release();
                }
                dec->Release();
            }
        }
        stream->Release();
    }

    // Contrast-safe dominant color adjusted for light/dark surfaces.
    void art_accent(bool dark, float fb_r, float fb_g, float fb_b, float &or_, float &og, float &ob) const {
        if (!has_dom) { or_ = fb_r; og = fb_g; ob = fb_b; return; }
        float r = dom_r, g = dom_g, b = dom_b;
        float lum = 0.299f * r + 0.587f * g + 0.114f * b;
        if (!dark && lum > 0.68f) { r *= 0.58f; g *= 0.58f; b *= 0.58f; }
        else if (dark && lum < 0.30f) {
            r = std::min(1.0f, r * 1.45f + 0.12f);
            g = std::min(1.0f, g * 1.45f + 0.12f);
            b = std::min(1.0f, b * 1.45f + 0.12f);
        }
        or_ = r; og = g; ob = b;
    }

    // Draws rounded album art using a clean D2D bitmap brush + center-crop cover fit.
    bool draw_art(float x, float y, float rw, float rh, float rad, float a = 1.0f) {
        if (!art_bmp || !rt || a <= 0.01f) return false;
        auto sz = art_bmp->GetSize();
        if (sz.width <= 0 || sz.height <= 0) return false;
        float sx = rw / sz.width, sy = rh / sz.height;
        float sc = std::max(sx, sy);
        float tx = x + (rw - sz.width * sc) * 0.5f;
        float ty = y + (rh - sz.height * sc) * 0.5f;
        ID2D1BitmapBrush *bb = nullptr;
        auto bp = D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        auto bsp = D2D1::BrushProperties(a, D2D1::Matrix3x2F::Scale(sc, sc) * D2D1::Matrix3x2F::Translation(tx, ty));
        if (SUCCEEDED(rt->CreateBitmapBrush(art_bmp, &bp, &bsp, &bb)) && bb) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + rw, y + rh), rad, rad), bb);
            bb->Release();
            return true;
        }
        return false;
    }

    // Draws blurred/subtle art veil behind media flyout.
    void draw_art_bg(float rw, float rh, float a) {
        if (!art_bmp || !rt || a <= 0.01f) return;
        draw_art(0, 0, rw, rh, 8.0f, a);
    }

    // ---------- Native Windows 11 Segoe Fluent Icons (with vector fallback) ----------
    void icon_search(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE721, cx, cy, z * 0.90f, r, g, b, a)) return;
        float rad = z * 0.36f;
        stroke_circle(cx - z * 0.06f, cy - z * 0.06f, rad, 1.8f, r, g, b, a);
        line(cx + rad * 0.62f, cy + rad * 0.62f, cx + z * 0.44f, cy + z * 0.44f, 1.9f, r, g, b, a);
    }
    void icon_shield(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xEA18, cx, cy, z * 1.0f, r, g, b, a)) return;
        float hw = z * 0.40f;
        D2D1_POINT_2F pts[6] = {
            { cx, cy - z * 0.44f }, { cx + hw, cy - z * 0.28f }, { cx + hw * 0.90f, cy + z * 0.08f },
            { cx, cy + z * 0.46f }, { cx - hw * 0.90f, cy + z * 0.08f }, { cx - hw, cy - z * 0.28f },
        };
        poly(pts, 6, true, true, 1.0f, r, g, b, a * 0.20f);
        poly(pts, 6, true, false, 1.45f, r, g, b, a);
    }
    void icon_gear(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE713, cx, cy, z * 0.96f, r, g, b, a)) return;
        float rad = z * 0.34f;
        stroke_circle(cx, cy, rad, 1.5f, r, g, b, a);
        fill_circle(cx, cy, z * 0.11f, r, g, b, a);
        for (int i = 0; i < 8; ++i) {
            float ang = i * 3.14159265f / 4.0f;
            line(cx + cosf(ang) * (rad + 0.8f), cy + sinf(ang) * (rad + 0.8f),
                 cx + cosf(ang) * (rad + 3.2f), cy + sinf(ang) * (rad + 3.2f), 1.6f, r, g, b, a);
        }
    }
    void icon_speaker(float cx, float cy, float z, float lvl, bool muted, float r, float g, float b, float a) {
        wchar_t ch = muted ? 0xE74F : (lvl < 0.02f ? 0xE992 : (lvl < 0.34f ? 0xE993 : (lvl < 0.67f ? 0xE994 : 0xE995)));
        if (glyph(ch, cx, cy, z * 0.98f, r, g, b, a)) return;
        float x = cx - z * 0.46f;
        fill_round(x, cy - z * 0.14f, z * 0.20f, z * 0.28f, 1.0f, r, g, b, a);
        D2D1_POINT_2F cone[4] = {
            { x + z * 0.16f, cy - z * 0.14f }, { x + z * 0.44f, cy - z * 0.38f },
            { x + z * 0.44f, cy + z * 0.38f }, { x + z * 0.16f, cy + z * 0.14f },
        };
        poly(cone, 4, true, true, 1.0f, r, g, b, a);
    }
    void icon_sun(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE706, cx, cy, z * 0.96f, r, g, b, a)) return;
        float rad = z * 0.22f;
        stroke_circle(cx, cy, rad, 1.5f, r, g, b, a);
        for (int i = 0; i < 8; ++i) {
            float ang = i * 3.14159265f / 4.0f;
            line(cx + cosf(ang) * (rad + 2.0f), cy + sinf(ang) * (rad + 2.0f),
                 cx + cosf(ang) * (rad + 4.1f), cy + sinf(ang) * (rad + 4.1f), 1.4f, r, g, b, a);
        }
    }
    void icon_chevron(float cx, float cy, float z, float rot_deg, float r, float g, float b, float a) {
        if (glyph(0xE70D, cx, cy, z, r, g, b, a, rot_deg)) return;
        float cr = z * 0.42f;
        line(cx - cr, cy - cr * 0.5f, cx, cy + cr * 0.5f, 1.5f, r, g, b, a);
        line(cx, cy + cr * 0.5f, cx + cr, cy - cr * 0.5f, 1.5f, r, g, b, a);
    }
    void icon_close(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE711, cx, cy, z, r, g, b, a)) return;
        float d = z * 0.4f;
        line(cx - d, cy - d, cx + d, cy + d, 1.4f, r, g, b, a);
        line(cx + d, cy - d, cx - d, cy + d, 1.4f, r, g, b, a);
    }
    void icon_music_note(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE8D6, cx, cy, z * 0.95f, r, g, b, a)) return;
        float nw = z * 0.14f, nh = z * 0.56f;
        float x = cx - z * 0.28f;
        fill_round(x + z * 0.16f, cy - nh * 0.62f, nw, nh, nw * 0.5f, r, g, b, a);
        fill_round(x + z * 0.56f, cy - nh * 0.62f, nw, nh, nw * 0.5f, r, g, b, a);
        fill_circle(x + z * 0.08f, cy + nh * 0.34f, z * 0.14f, r, g, b, a);
        fill_circle(x + z * 0.48f, cy + nh * 0.32f, z * 0.14f, r, g, b, a);
    }
    void icon_prev(float cx, float cy, float z, float r, float g, float b, float a) {
        if (!glyph(0xE892, cx, cy, z, r, g, b, a))
            fill_tri(cx + z * 0.35f, cy - z * 0.35f, cx - z * 0.35f, cy, cx + z * 0.35f, cy + z * 0.35f, r, g, b, a);
    }
    void icon_play(float cx, float cy, float z, float r, float g, float b, float a) {
        if (!glyph(0xE768, cx, cy, z, r, g, b, a))
            fill_tri(cx - z * 0.3f, cy - z * 0.4f, cx + z * 0.45f, cy, cx - z * 0.3f, cy + z * 0.4f, r, g, b, a);
    }
    void icon_pause(float cx, float cy, float z, float r, float g, float b, float a) {
        if (!glyph(0xE769, cx, cy, z, r, g, b, a)) {
            fill_round(cx - z * 0.3f, cy - z * 0.4f, z * 0.22f, z * 0.8f, 1.4f, r, g, b, a);
            fill_round(cx + z * 0.08f, cy - z * 0.4f, z * 0.22f, z * 0.8f, 1.4f, r, g, b, a);
        }
    }
    void icon_next(float cx, float cy, float z, float r, float g, float b, float a) {
        if (!glyph(0xE893, cx, cy, z, r, g, b, a))
            fill_tri(cx - z * 0.35f, cy - z * 0.35f, cx + z * 0.35f, cy, cx - z * 0.35f, cy + z * 0.35f, r, g, b, a);
    }
};

} // namespace ui
