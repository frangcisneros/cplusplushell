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
#include <shobjidl.h>
#include <commoncontrols.h>
#include <mmsystem.h>
#include <math.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include "settings.hpp"

namespace ui {

inline float card_radius() { return cfg::get().card_radius(); }
inline float item_radius() { return cfg::get().item_radius(); }
inline float thumb_radius() { return cfg::get().thumb_radius(); }

// ---------- Unified Design System Tokens (4px spatial grid, concentric radii) ----------
namespace ds {
    static constexpr float SP_XS = 4.0f;
    static constexpr float SP_SM = 8.0f;
    static constexpr float SP_MD = 12.0f;
    static constexpr float SP_LG = 16.0f;
    static constexpr float SP_XL = 20.0f;

    static constexpr float R_CARD = 8.0f;    // Matches Win11 DWMWCP_ROUND (8px) 1:1 — zero corner artifacts
    static constexpr float R_ITEM = 6.0f;    // Row / button / hover pill (concentric inner)
    static constexpr float R_MEDIA = 6.0f;   // Popup cover art
    static constexpr float R_THUMB = 5.0f;   // Taskbar 32x32 cover art

    static constexpr float BORDER_W = 1.0f;
    static constexpr float RIM_DARK = 0.13f;
    static constexpr float RIM_LIGHT = 0.12f;
    static constexpr float DIVIDER_A = 0.09f;
    static constexpr float HOVER_DARK = 0.09f;
    static constexpr float HOVER_LIGHT = 0.055f;
    static constexpr float SEL_DARK = 0.12f;
    static constexpr float SEL_LIGHT = 0.065f;
    static constexpr float TRACK_A = 0.20f;
    static constexpr float GLASS_DARK = 0.99f;  // obsidian-flat
    static constexpr float GLASS_LIGHT = 0.99f; // paper-flat
}

// ---------- High-resolution monotonic clock & monitor refresh timing ----------
inline double now_sec() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)freq.QuadPart;
}

inline UINT refresh_interval_ms() {
    DWM_TIMING_INFO ti{};
    ti.cbSize = sizeof(ti);
    if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &ti)) &&
        ti.rateRefresh.uiNumerator > 0 && ti.rateRefresh.uiDenominator > 0) {
        double hz = (double)ti.rateRefresh.uiNumerator / (double)ti.rateRefresh.uiDenominator;
        if (hz >= 30.0 && hz <= 500.0) {
            return (UINT)std::clamp((int)lround(1000.0 / hz), 4, 16);
        }
    }
    return 8;
}

// ---------- Fluent 2 cubic-bezier easing (exact Windows 11 native curves) ----------
inline float cubic_bezier(float t, float p1x, float p1y, float p2x, float p2y) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    // Newton-Raphson solve for curve parameter u where Bx(u) == t.
    float u = t;
    for (int i = 0; i < 6; ++i) {
        float iu = 1.0f - u;
        float x = 3.0f * iu * iu * u * p1x + 3.0f * iu * u * u * p2x + u * u * u - t;
        float dx = 3.0f * iu * iu * p1x + 6.0f * iu * u * (p2x - p1x) + 3.0f * u * u * (1.0f - p2x);
        if (fabsf(dx) < 1e-5f) break;
        u = std::clamp(u - x / dx, 0.0f, 1.0f);
    }
    float iu = 1.0f - u;
    return 3.0f * iu * iu * u * p1y + 3.0f * iu * u * u * p2y + u * u * u;
}

// Smooth motion easing curves (ported from fursonek/smooth: quick start, long soft landing; late fade-out).
inline float ease_fluent_in(float t) { return cubic_bezier(t, 0.16f, 1.0f, 0.3f, 1.0f); }
inline float ease_fluent_out(float t) { return cubic_bezier(t, 0.4f, 0.0f, 0.85f, 1.0f); }

// Smooth open/close transition driver.
struct FluentTransition {
    bool opening = false;
    bool active = false;
    float progress = 0.0f;   // 0 = hidden, 1 = fully shown
    float start_p = 0.0f;
    double start_t = 0.0;
    double open_dur = 0.22;
    double close_dur = 0.16;

    void snap(float v) {
        progress = std::clamp(v, 0.0f, 1.0f);
        start_p = progress;
        active = false;
        opening = (progress >= 0.5f);
    }
    void open(double now) {
        if (active && opening) return;
        if (!active && progress >= 0.999f) return;
        start_p = progress;
        start_t = now;
        opening = true;
        active = true;
    }
    void close(double now) {
        if (active && !opening) return;
        if (!active && progress <= 0.001f) return;
        start_p = progress;
        start_t = now;
        opening = false;
        active = true;
    }
    bool step(double now) {
        if (!active) return false;
        double dur = opening ? open_dur : close_dur;
        float raw = std::clamp((float)((now - start_t) / dur), 0.0f, 1.0f);
        if (opening) {
            float e = ease_fluent_in(raw);
            progress = start_p + (1.0f - start_p) * e;
        } else {
            float e = ease_fluent_out(raw);
            progress = start_p * (1.0f - e);
        }
        if (raw >= 1.0f) {
            progress = opening ? 1.0f : 0.0f;
            active = false;
            return false;
        }
        return true;
    }
};

// ---------- Closed-form damped harmonic oscillator spring (frame-rate independent) ----------
struct Spring {
    float value = 0.0f;
    float target = 0.0f;
    float velocity = 0.0f;
    float stiffness = 360.0f;
    float damping = 38.0f; // Default critically damped (zero overshoot)

    Spring() = default;
    Spring(float init, float k, float c) : value(init), target(init), stiffness(k), damping(c) {}

    // Factory for a critically damped spring (zeta = 1.0) settling cleanly without overshoot.
    static Spring critical(float init, float omega) {
        return Spring(init, omega * omega, 2.0f * omega);
    }
    // Smooth motion tokens (ported from fursonek/smooth crates/motion/src/lib.rs).
    static Spring omega_zeta(float init, float omega, float zeta) {
        return Spring(init, omega * omega, 2.0f * zeta * omega);
    }
    static Spring follow(float init)   { return omega_zeta(init, 22.0f, 0.82f); }
    static Spring emerge(float init)   { return omega_zeta(init, 24.0f, 0.78f); }
    static Spring sink(float init)     { return omega_zeta(init, 18.0f, 1.00f); }
    static Spring bounce(float init)   { return omega_zeta(init, 25.0f, 0.42f); }
    static Spring verse(float init)    { return omega_zeta(init, 11.0f, 0.85f); }
    static Spring feedback(float init) { return omega_zeta(init, 32.0f, 1.00f); }

    void snap(float v) { value = target = v; velocity = 0.0f; }

    bool step(float dt_raw, float eps_v = 0.05f, float eps_vel = 0.05f) {
        float dt = std::clamp(dt_raw, 0.0005f, 0.050f);
        float a = value - target;
        float v0 = velocity;
        if (fabsf(a) < eps_v && fabsf(v0) < eps_vel) {
            value = target;
            velocity = 0.0f;
            return false;
        }
        float w = sqrtf(std::max(1.0f, stiffness));
        float z = damping / (2.0f * w);
        float nx = target, nv = 0.0f;
        if (fabsf(z - 1.0f) < 0.02f) {
            // Critically damped closed form: (a + b*t) * e^(-w*t)
            float b = v0 + w * a;
            float e = expf(-w * dt);
            nx = target + (a + b * dt) * e;
            nv = (b - w * (a + b * dt)) * e;
        } else if (z < 1.0f) {
            // Underdamped closed form
            float sigma = z * w;
            float wd = w * sqrtf(1.0f - z * z);
            float b = (v0 + sigma * a) / wd;
            float e = expf(-sigma * dt);
            float c = cosf(wd * dt), s = sinf(wd * dt);
            nx = target + e * (a * c + b * s);
            nv = e * ((b * wd - sigma * a) * c - (a * wd + sigma * b) * s);
        } else {
            // Overdamped closed form (rationalized for numerical stability)
            float root = sqrtf(z * z - 1.0f);
            float r_fast = -w * (z + root);
            float r_slow = -w / (z + root);
            float denom = r_slow - r_fast;
            float c_slow = (v0 - r_fast * a) / denom;
            float c_fast = a - c_slow;
            float es = expf(r_slow * dt), ef = expf(r_fast * dt);
            nx = target + c_slow * es + c_fast * ef;
            nv = c_slow * r_slow * es + c_fast * r_fast * ef;
        }
        if (!isfinite(nx) || !isfinite(nv) || (fabsf(nx - target) < eps_v && fabsf(nv) < eps_vel)) {
            value = target;
            velocity = 0.0f;
            return false;
        }
        value = nx;
        velocity = nv;
        return true;
    }

    bool step_norm(float dt_raw) { return step(dt_raw, 0.0015f, 0.004f); }
};

// ---------- Shared persisted album-art accent (%APPDATA%\PlasmaAudioPill\accent.txt) ----------
inline std::wstring shared_accent_path() {
    wchar_t ad[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH) == 0) return {};
    std::wstring dir = std::wstring(ad) + L"\\PlasmaAudioPill";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\accent.txt";
}

inline void save_shared_accent(float r, float g, float b) {
    static int s_last_rgb = -1;
    auto q = [](float v) { return std::clamp((int)lroundf(v * 255.0f), 0, 255); };
    int ir = q(r), ig = q(g), ib = q(b);
    int packed = (ir << 16) | (ig << 8) | ib;
    if (packed == s_last_rgb) return;
    std::wstring path = shared_accent_path();
    if (path.empty()) return;
    char buf[16];
    int len = sprintf_s(buf, "#%02X%02X%02X\n", ir, ig, ib);
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(hf, buf, (DWORD)len, &wr, nullptr);
        CloseHandle(hf);
        s_last_rgb = packed;
    }
}

inline bool load_shared_accent(float &out_r, float &out_g, float &out_b) {
    static FILETIME s_ft{};
    static bool s_have = false;
    static float s_r = 0.0f, s_g = 0.47f, s_b = 0.83f;
    std::wstring path = shared_accent_path();
    if (path.empty()) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    if (!s_have || fad.ftLastWriteTime.dwLowDateTime != s_ft.dwLowDateTime || fad.ftLastWriteTime.dwHighDateTime != s_ft.dwHighDateTime) {
        HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf == INVALID_HANDLE_VALUE) return false;
        char buf[32]{};
        DWORD rd = 0;
        ReadFile(hf, buf, sizeof(buf) - 1, &rd, nullptr);
        CloseHandle(hf);
        unsigned ir = 0, ig = 0, ib = 0;
        if (sscanf_s(buf, "#%02x%02x%02x", &ir, &ig, &ib) == 3 || sscanf_s(buf, "#%02X%02X%02X", &ir, &ig, &ib) == 3) {
            s_r = ir / 255.0f; s_g = ig / 255.0f; s_b = ib / 255.0f;
            s_ft = fad.ftLastWriteTime;
            s_have = true;
        }
    }
    if (!s_have) return false;
    out_r = s_r; out_g = s_g; out_b = s_b;
    return true;
}

// ---------- Contrast-aware accent adjuster (perceptual HSL lightness targeting WCAG contrast) ----------
inline void ensure_accent_contrast(bool dark, float &r, float &g, float &b) {
    r = std::clamp(r, 0.0f, 1.0f);
    g = std::clamp(g, 0.0f, 1.0f);
    b = std::clamp(b, 0.0f, 1.0f);
    float mx = std::max({ r, g, b }), mn = std::min({ r, g, b });
    float d = mx - mn;
    float h = 0.0f, s = 0.0f, l = (mx + mn) * 0.5f;
    if (d > 1e-4f) {
        s = (l > 0.5f) ? (d / (2.0f - mx - mn)) : (d / (mx + mn));
        if (mx == r) h = fmodf((g - b) / d + (g < b ? 6.0f : 0.0f), 6.0f);
        else if (mx == g) h = (b - r) / d + 2.0f;
        else h = (r - g) / d + 4.0f;
        h /= 6.0f;
    }
    if (dark) {
        // Dark surface (#141519): gently lift only genuinely dark hues (keep crimson RED, not pink!)
        if (l < 0.48f) l = 0.44f + l * 0.28f;
        l = std::clamp(l, 0.44f, 0.72f);
        if (s > 0.08f) s = std::clamp(s * 1.15f, 0.35f, 0.92f);
    } else {
        // Light surface (#FFFFFF): gently deepen overly bright/pastel hues while preserving identity
        if (l > 0.48f) l = 0.30f + (1.0f - l) * 0.32f;
        l = std::clamp(l, 0.28f, 0.50f);
        if (s > 0.08f) s = std::clamp(s * 1.18f, 0.38f, 0.92f);
    }
    if (s <= 1e-4f) { r = g = b = l; return; }
    auto hue2rgb = [](float p, float q, float t) {
        if (t < 0.0f) t += 1.0f;
        if (t > 1.0f) t -= 1.0f;
        if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
        if (t < 1.0f / 2.0f) return q;
        if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
        return p;
    };
    float q = (l < 0.5f) ? (l * (1.0f + s)) : (l + s - l * s);
    float p = 2.0f * l - q;
    r = hue2rgb(p, q, h + 1.0f / 3.0f);
    g = hue2rgb(p, q, h);
    b = hue2rgb(p, q, h - 1.0f / 3.0f);
}

// ---------- Theme & dynamic album-art accent (fallback: Windows accent) ----------
struct Theme {
    bool dark = true;
    bool taskbar_dark = true;
    float ar = 0.0f, ag = 0.47f, ab = 0.83f;
    float win_ar = 0.0f, win_ag = 0.47f, win_ab = 0.83f;

    void refresh() {
        const auto &sc = cfg::get();
        DWORD val = 0, sz = 4;
        if (RegGetValueW(HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS) {
            dark = (val == 0);
        }
        val = 0; sz = 4;
        if (RegGetValueW(HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS) {
            taskbar_dark = (val == 0);
        } else {
            taskbar_dark = dark;
        }
        if (sc.theme_mode == "dark") { dark = true; }
        else if (sc.theme_mode == "light") { dark = false; }

        val = 0; sz = 4;
        if (RegGetValueW(HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\DWM",
                L"AccentColor", RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS && val != 0) {
            win_ar = (val & 0xFF) / 255.0f;
            win_ag = ((val >> 8) & 0xFF) / 255.0f;
            win_ab = ((val >> 16) & 0xFF) / 255.0f;
            ar = win_ar; ag = win_ag; ab = win_ab;
        }
        if (sc.accent_mode == "custom") {
            float cr = 0, cg = 0, cb = 0;
            if (sc.parse_accent_hex(cr, cg, cb)) { ensure_accent_contrast(dark, cr, cg, cb); ar = cr; ag = cg; ab = cb; }
        } else if (sc.accent_mode == "album-shared") {
            // Override with last extracted album-art accent color (shared across all modules!)
            float sr = 0, sg = 0, sb = 0;
            if (load_shared_accent(sr, sg, sb)) {
                ensure_accent_contrast(dark, sr, sg, sb);
                ar = sr; ag = sg; ab = sb;
            }
        }
    }

    float fg() const { return dark ? 1.0f : 0.08f; }
    float sec_a() const { return dark ? 0.60f : 0.54f; }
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
inline void apply_window_shape(HWND h, int w, int ht) {
    const auto &sc = cfg::get();
    if (sc.corners == "win11-8") {
        round_corners(h, true);
        SetWindowRgn(h, nullptr, TRUE);
    } else {
        round_corners(h, false);
        int diam = (int)lroundf(sc.card_radius() * 2.0f);
        HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, ht + 1, diam, diam);
        SetWindowRgn(h, rgn, TRUE);
    }
}
inline void apply_window_style(HWND h, bool dark, int w, int ht) {
    const auto &sc = cfg::get();
    dark_frame(h, dark);
    apply_acrylic(h, dark, sc.acrylic_alpha());
    if (w > 0 && ht > 0) apply_window_shape(h, w, ht);
    else round_corners(h, sc.corners == "win11-8");
}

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

    void shutdown() {
        if (wic) { wic->Release(); wic = nullptr; }
        if (dw) { dw->Release(); dw = nullptr; }
        if (d2d) { d2d->Release(); d2d = nullptr; }
    }

    ~D2DEngine() { shutdown(); }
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
    ID2D1Bitmap *prev_art_bmp = nullptr;
    ID2D1Bitmap *art_thumb_bmp = nullptr;
    ID2D1Bitmap *prev_art_thumb_bmp = nullptr;
    float art_fade = 1.0f;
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
        if (prev_art_bmp) { prev_art_bmp->Release(); prev_art_bmp = nullptr; }
        if (art_bmp) { art_bmp->Release(); art_bmp = nullptr; }
        if (prev_art_thumb_bmp) { prev_art_thumb_bmp->Release(); prev_art_thumb_bmp = nullptr; }
        if (art_thumb_bmp) { art_thumb_bmp->Release(); art_thumb_bmp = nullptr; }
        art_key = 0;
        art_fade = 1.0f;
        for (auto &kv : icons) if (kv.second) kv.second->Release();
        icons.clear();
        if (brush) { brush->Release(); brush = nullptr; }
        if (rt) { rt->Release(); rt = nullptr; }
    }

    void reset_all() {
        close_rt();
        for (auto &kv : fmts) if (kv.second) kv.second->Release();
        fmts.clear();
        hwnd = nullptr;
    }

    ~Surface() {
        reset_all();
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
    void fill_round_grad_v(float x, float y, float rw, float rh, float rad,
                           float r0, float g0, float b0, float a0,
                           float r1, float g1, float b1, float a1) {
        if (!rt || rw <= 0 || rh <= 0) return;
        D2D1_GRADIENT_STOP stops[2] = {
            { 0.0f, D2D1::ColorF(r0, g0, b0, a0) },
            { 1.0f, D2D1::ColorF(r1, g1, b1, a1) }
        };
        ID2D1GradientStopCollection *sc = nullptr;
        if (FAILED(rt->CreateGradientStopCollection(stops, 2, &sc)) || !sc) return;
        ID2D1LinearGradientBrush *lb = nullptr;
        if (SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x, y + rh)),
                sc, &lb)) && lb) {
            if (rad <= 0.0f) rt->FillRectangle(D2D1::RectF(x, y, x + rw, y + rh), lb);
            else rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + rw, y + rh), rad, rad), lb);
            lb->Release();
        }
        sc->Release();
    }
    // Configurable panel material (default: obsidian-flat matching user selection + Win11 8px corners).
    void glass_panel(float x, float y, float rw, float rh, float rad, bool dark) {
        if (!rt || rw <= 0 || rh <= 0) return;
        const auto &sc = cfg::get();
        float a = sc.panel_alpha(dark);
        if (dark) fill_round(x, y, rw, rh, rad, 0x14/255.f, 0x15/255.f, 0x19/255.f, a);
        else      fill_round(x, y, rw, rh, rad, 1.0f, 1.0f, 1.0f, a);
        if (sc.material != "obsidian-flat") {
            float fg = dark ? 1.0f : 0.0f;
            fill_round_grad_v(x, y, rw, rh, rad, fg, fg, fg, dark ? 0.06f : 0.14f, fg, fg, fg, 0.0f);
        }
    }
    void glass_rim(float x, float y, float rw, float rh, float rad, bool dark) {
        if (!rt || rw <= 0 || rh <= 0) return;
        float fg = dark ? 1.0f : 0.0f;
        stroke_round(x + 0.5f, y + 0.5f, rw - 1.0f, rh - 1.0f, rad, ds::BORDER_W, fg, fg, fg, dark ? ds::RIM_DARK : ds::RIM_LIGHT);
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

    // Multi-line word-wrapped text with crisp tight line spacing & ellipsis on overflow.
    void text_wrap(const std::wstring &s, float x, float y, float rw, float rh, float size, int weight, int align, float line_h, float r, float g, float b, float a) {
        if (s.empty() || rw <= 0 || rh <= 0 || a <= 0.002f || !rt) return;
        auto *f = fmt(size, weight, align);
        if (!f) return;
        IDWriteTextLayout *layout = nullptr;
        if (FAILED(eng->dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, rw, rh, &layout)) || !layout) return;
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, line_h, line_h * 0.80f);
        layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        layout->SetTextAlignment(align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : (align == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING));
        IDWriteInlineObject *trim = nullptr;
        if (SUCCEEDED(eng->dw->CreateEllipsisTrimmingSign(f, &trim)) && trim) {
            DWRITE_TRIMMING tr = { DWRITE_TRIMMING_GRANULARITY_WORD, 0, 0 };
            layout->SetTrimming(&tr, trim);
            trim->Release();
        }
        col(r, g, b, a);
        rt->DrawTextLayout(D2D1::Point2F(floorf(x), floorf(y)), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        layout->Release();
    }

    void text_display(const std::wstring &s, float x, float y, float rw, float rh, float size, int weight, int align, float r, float g, float b, float a) {
        if (s.empty() || rw <= 0 || rh <= 0 || a <= 0.002f) return;
        auto *f = fmt_display(size, weight, align);
        if (!f) return;
        col(r, g, b, a);
        rt->DrawText(s.c_str(), (UINT32)s.size(), f, D2D1::RectF(x, y, x + rw, y + rh), brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    // Draws text with matched characters (64-bit mask) highlighted in bold + accent color.
    void text_highlight(const std::wstring &s, uint64_t hl_mask, float x, float y, float rw, float rh,
                        float size, int weight, int align,
                        float r, float g, float b, float a,
                        float hr, float hg, float hb, float ha) {
        if (s.empty() || rw <= 0 || rh <= 0 || a <= 0.002f) return;
        if (hl_mask == 0) { text(s, x, y, rw, rh, size, weight, align, r, g, b, a); return; }
        auto *f = fmt(size, weight, align);
        if (!f) return;
        IDWriteTextLayout *layout = nullptr;
        if (FAILED(eng->dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, rw, rh, &layout)) || !layout) return;
        ID2D1SolidColorBrush *hbrush = nullptr;
        rt->CreateSolidColorBrush(D2D1::ColorF(hr, hg, hb, ha), &hbrush);
        UINT32 n = std::min<UINT32>((UINT32)s.size(), 64u);
        UINT32 i = 0;
        while (i < n) {
            if (((hl_mask >> i) & 1ULL) == 0) { ++i; continue; }
            UINT32 st = i;
            while (i < n && ((hl_mask >> i) & 1ULL) != 0) ++i;
            DWRITE_TEXT_RANGE rng = { st, i - st };
            layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, rng);
            if (hbrush) layout->SetDrawingEffect(hbrush, rng);
        }
        col(r, g, b, a);
        rt->DrawTextLayout(D2D1::Point2F(x, y), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        if (hbrush) hbrush->Release();
        layout->Release();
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

    static bool resolve_lnk_icon(const std::wstring &lnk, std::wstring &out_path, int &out_idx) {
        out_path.clear(); out_idx = 0;
        IShellLinkW *sl = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl))) || !sl) return false;
        IPersistFile *pf = nullptr;
        bool ok = false;
        if (SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf))) && pf) {
            if (SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) {
                wchar_t icon_loc[MAX_PATH]{};
                int idx = 0;
                if (SUCCEEDED(sl->GetIconLocation(icon_loc, MAX_PATH, &idx)) && icon_loc[0]) {
                    wchar_t exp[MAX_PATH]{};
                    ExpandEnvironmentStringsW(icon_loc, exp, MAX_PATH);
                    out_path = exp; out_idx = idx; ok = true;
                } else {
                    wchar_t tgt[MAX_PATH]{};
                    if (SUCCEEDED(sl->GetPath(tgt, MAX_PATH, nullptr, SLGP_UNCPRIORITY)) && tgt[0]) {
                        wchar_t exp[MAX_PATH]{};
                        ExpandEnvironmentStringsW(tgt, exp, MAX_PATH);
                        out_path = exp; out_idx = 0; ok = true;
                    }
                }
            }
            pf->Release();
        }
        sl->Release();
        return ok;
    }

    ID2D1Bitmap *bitmap_from_hicon(HICON hIcon) {
        ID2D1Bitmap *bmp = nullptr;
        if (!hIcon) return nullptr;
        IWICBitmap *wb = nullptr;
        if (SUCCEEDED(eng->wic->CreateBitmapFromHICON(hIcon, &wb)) && wb) {
            IWICFormatConverter *cv = nullptr;
            if (SUCCEEDED(eng->wic->CreateFormatConverter(&cv)) && cv) {
                if (SUCCEEDED(cv->Initialize(wb, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                    rt->CreateBitmapFromWicBitmap(cv, nullptr, &bmp);
                }
                cv->Release();
            }
            wb->Release();
        }
        return bmp;
    }

    ID2D1Bitmap *bitmap_from_hbitmap(HBITMAP hbm) {
        ID2D1Bitmap *bmp = nullptr;
        if (!hbm) return nullptr;
        IWICBitmap *wb = nullptr;
        if (SUCCEEDED(eng->wic->CreateBitmapFromHBITMAP(hbm, nullptr, WICBitmapUsePremultipliedAlpha, &wb)) && wb) {
            IWICFormatConverter *cv = nullptr;
            if (SUCCEEDED(eng->wic->CreateFormatConverter(&cv)) && cv) {
                if (SUCCEEDED(cv->Initialize(wb, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                    rt->CreateBitmapFromWicBitmap(cv, nullptr, &bmp);
                }
                cv->Release();
            }
            wb->Release();
        }
        return bmp;
    }

    bool draw_icon(const std::wstring &path, float x, float y, float sz, float a = 1.0f) {
        if (path.empty() || !rt || a <= 0.01f) return false;
        ID2D1Bitmap *bmp = nullptr;
        auto it = icons.find(path);
        if (it != icons.end()) {
            bmp = it->second;
        } else {
            // 1. Packaged UWP / Store app: shell:AppsFolder\<AUMID> (no shortcut arrow).
            if (path.rfind(L"shell:", 0) == 0) {
                IShellItemImageFactory *fac = nullptr;
                if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&fac))) && fac) {
                    HBITMAP hbm = nullptr;
                    SIZE req = { 64, 64 };
                    if (SUCCEEDED(fac->GetImage(req, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hbm)) && hbm) {
                        bmp = bitmap_from_hbitmap(hbm);
                        DeleteObject(hbm);
                    }
                    fac->Release();
                }
            } else {
                // 2. For .lnk shortcuts, resolve target/icon location so Explorer never stamps the shortcut arrow badge.
                std::wstring target = path;
                int icon_idx = 0;
                bool is_lnk = (path.size() > 4 && _wcsicmp(path.c_str() + path.size() - 4, L".lnk") == 0);
                if (is_lnk) {
                    std::wstring resolved;
                    if (resolve_lnk_icon(path, resolved, icon_idx) && !resolved.empty()) {
                        target = resolved;
                    }
                }
                HICON hIcon = nullptr;
                if (is_lnk && icon_idx != 0) {
                    ExtractIconExW(target.c_str(), icon_idx, &hIcon, nullptr, 1);
                }
                if (!hIcon) {
                    // Use SHGetImageList (ILD_TRANSPARENT) to bypass shell link overlay badges completely.
                    SHFILEINFOW sfi = {};
                    if (SHGetFileInfoW(target.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | SHGFI_LARGEICON)) {
                        IImageList *iml = nullptr;
                        if (SUCCEEDED(SHGetImageList(SHIL_LARGE, IID_PPV_ARGS(&iml))) && iml) {
                            iml->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &hIcon);
                            iml->Release();
                        }
                    }
                }
                if (!hIcon && !is_lnk) {
                    SHFILEINFOW sfi = {};
                    if (SHGetFileInfoW(target.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON)) {
                        hIcon = sfi.hIcon;
                    }
                }
                if (!hIcon && is_lnk) {
                    // Last resort: extract from resolved exe/ico directly.
                    ExtractIconExW(target.c_str(), icon_idx, &hIcon, nullptr, 1);
                }
                if (hIcon) {
                    bmp = bitmap_from_hicon(hIcon);
                    DestroyIcon(hIcon);
                }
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
        if (prev_art_bmp) { prev_art_bmp->Release(); prev_art_bmp = nullptr; }
        if (prev_art_thumb_bmp) { prev_art_thumb_bmp->Release(); prev_art_thumb_bmp = nullptr; }
        prev_art_bmp = art_bmp;
        prev_art_thumb_bmp = art_thumb_bmp;
        art_bmp = nullptr;
        art_thumb_bmp = nullptr;
        art_fade = (prev_art_bmp || prev_art_thumb_bmp) ? 0.0f : 1.0f;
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
                            UINT iw = 0, ih = 0;
                            cv->GetSize(&iw, &ih);
                            // High-quality Fant area-filtered popup cover (avoids bilinear aliasing on 640x640 -> 84x84!)
                            if (iw > 360 || ih > 360) {
                                UINT tw = iw >= ih ? 360 : std::max<UINT>(1, iw * 360 / ih);
                                UINT th = ih >= iw ? 360 : std::max<UINT>(1, ih * 360 / iw);
                                IWICBitmapScaler *sc_pop = nullptr;
                                if (SUCCEEDED(eng->wic->CreateBitmapScaler(&sc_pop)) && sc_pop) {
                                    if (SUCCEEDED(sc_pop->Initialize(cv, tw, th, WICBitmapInterpolationModeFant)))
                                        rt->CreateBitmapFromWicBitmap(sc_pop, nullptr, &art_bmp);
                                    sc_pop->Release();
                                }
                            }
                            if (!art_bmp) rt->CreateBitmapFromWicBitmap(cv, nullptr, &art_bmp);

                            // High-quality Fant area-filtered 48x48 taskbar thumbnail (razor-sharp, zero jagged downscaling!)
                            IWICBitmapScaler *sc_th = nullptr;
                            if (SUCCEEDED(eng->wic->CreateBitmapScaler(&sc_th)) && sc_th) {
                                UINT th_w = (iw >= ih && ih > 0) ? std::max<UINT>(48, iw * 48 / ih) : 48;
                                UINT th_h = (ih > iw && iw > 0) ? std::max<UINT>(48, ih * 48 / iw) : 48;
                                if (SUCCEEDED(sc_th->Initialize(cv, th_w, th_h, WICBitmapInterpolationModeFant)))
                                    rt->CreateBitmapFromWicBitmap(sc_th, nullptr, &art_thumb_bmp);
                                sc_th->Release();
                            }

                            // Extract dominant color from a 20x20 fast-scaled copy (avoids hitch on track skip).
                            IWICBitmapScaler *scaler = nullptr;
                            if (SUCCEEDED(eng->wic->CreateBitmapScaler(&scaler)) && scaler) {
                                if (SUCCEEDED(scaler->Initialize(cv, 20, 20, WICBitmapInterpolationModeNearestNeighbor))) {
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

    // Contrast-safe dominant color adjusted via HSL lightness for light/dark surfaces.
    void art_accent(bool dark, float fb_r, float fb_g, float fb_b, float &or_, float &og, float &ob) const {
        if (!has_dom) { or_ = fb_r; og = fb_g; ob = fb_b; return; }
        float r = dom_r, g = dom_g, b = dom_b;
        ensure_accent_contrast(dark, r, g, b);
        or_ = r; og = g; ob = b;
    }

    // Advances album-art crossfade (returns true while animating).
    bool step_art_fade(float dt) {
        if (art_fade >= 0.999f) {
            if (prev_art_bmp) { prev_art_bmp->Release(); prev_art_bmp = nullptr; }
            if (prev_art_thumb_bmp) { prev_art_thumb_bmp->Release(); prev_art_thumb_bmp = nullptr; }
            art_fade = 1.0f;
            return false;
        }
        art_fade = std::min(1.0f, art_fade + std::clamp(dt, 0.001f, 0.050f) * 5.0f);
        if (art_fade >= 0.999f) {
            if (prev_art_bmp) { prev_art_bmp->Release(); prev_art_bmp = nullptr; }
            if (prev_art_thumb_bmp) { prev_art_thumb_bmp->Release(); prev_art_thumb_bmp = nullptr; }
            art_fade = 1.0f;
            return false;
        }
        return true;
    }

    // Draws rounded album art using a clean D2D bitmap brush + center-crop cover fit.
    bool draw_art_bmp(ID2D1Bitmap *bmp, float x, float y, float rw, float rh, float rad, float a = 1.0f) {
        if (!bmp || !rt || a <= 0.01f) return false;
        auto sz = bmp->GetSize();
        if (sz.width <= 0 || sz.height <= 0) return false;
        float sx = rw / sz.width, sy = rh / sz.height;
        float sc = std::max(sx, sy);
        float tx = x + (rw - sz.width * sc) * 0.5f;
        float ty = y + (rh - sz.height * sc) * 0.5f;
        ID2D1BitmapBrush *bb = nullptr;
        auto bp = D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        auto bsp = D2D1::BrushProperties(a, D2D1::Matrix3x2F::Scale(sc, sc) * D2D1::Matrix3x2F::Translation(tx, ty));
        if (SUCCEEDED(rt->CreateBitmapBrush(bmp, &bp, &bsp, &bb)) && bb) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + rw, y + rh), rad, rad), bb);
            bb->Release();
            return true;
        }
        return false;
    }
    bool draw_art(float x, float y, float rw, float rh, float rad, float a = 1.0f) {
        bool use_thumb = (rw <= 48.0f && rh <= 48.0f);
        ID2D1Bitmap *cur = (use_thumb && art_thumb_bmp) ? art_thumb_bmp : art_bmp;
        ID2D1Bitmap *prv = (use_thumb && prev_art_thumb_bmp) ? prev_art_thumb_bmp : prev_art_bmp;
        if (!cur && !prv) return false;
        bool drew = false;
        if (prv && art_fade < 0.999f) {
            drew |= draw_art_bmp(prv, x, y, rw, rh, rad, a * (1.0f - art_fade));
        }
        if (cur) {
            drew |= draw_art_bmp(cur, x, y, rw, rh, rad, a * (prv ? art_fade : 1.0f));
        }
        return drew;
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
    void icon_shuffle(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE8B1, cx, cy, z, r, g, b, a)) return;
        line(cx - z * 0.38f, cy - z * 0.24f, cx + z * 0.38f, cy + z * 0.24f, 1.4f, r, g, b, a);
        line(cx - z * 0.38f, cy + z * 0.24f, cx + z * 0.38f, cy - z * 0.24f, 1.4f, r, g, b, a);
    }
    void icon_repeat(float cx, float cy, float z, int mode, float r, float g, float b, float a) {
        // mode: 0=off, 1=all, 2=one
        wchar_t ch = (mode == 2) ? 0xE8ED : 0xE8EE;
        if (glyph(ch, cx, cy, z, r, g, b, a)) return;
        stroke_circle(cx, cy, z * 0.32f, 1.4f, r, g, b, a);
    }
    void icon_heart(float cx, float cy, float z, bool filled, float r, float g, float b, float a) {
        wchar_t ch = filled ? 0xEB52 : 0xEB51;
        if (glyph(ch, cx, cy, z, r, g, b, a)) return;
        if (filled) fill_circle(cx, cy, z * 0.30f, r, g, b, a);
        else stroke_circle(cx, cy, z * 0.30f, 1.4f, r, g, b, a);
    }
    void icon_trash(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE74D, cx, cy, z, r, g, b, a)) return;
        stroke_round(cx - z * 0.26f, cy - z * 0.26f, z * 0.52f, z * 0.56f, 1.5f, 1.3f, r, g, b, a);
    }
    void icon_camera(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE722, cx, cy, z, r, g, b, a)) return;
        stroke_round(cx - z * 0.36f, cy - z * 0.24f, z * 0.72f, z * 0.48f, 2.0f, 1.3f, r, g, b, a);
        stroke_circle(cx, cy, z * 0.14f, 1.2f, r, g, b, a);
    }
    void icon_power(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE7E8, cx, cy, z * 0.96f, r, g, b, a)) return;
        stroke_circle(cx, cy + z * 0.04f, z * 0.34f, 1.5f, r, g, b, a);
        line(cx, cy - z * 0.42f, cx, cy - z * 0.04f, 1.6f, r, g, b, a);
    }
    void icon_sleep(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE708, cx, cy, z * 0.96f, r, g, b, a)) return;
        stroke_circle(cx, cy, z * 0.34f, 1.5f, r, g, b, a);
    }
    void icon_restart(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE777, cx, cy, z * 0.96f, r, g, b, a)) return;
        if (glyph(0xE72C, cx, cy, z * 0.96f, r, g, b, a)) return;
        stroke_circle(cx, cy, z * 0.34f, 1.5f, r, g, b, a);
    }
    void icon_lock(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE72E, cx, cy, z * 0.96f, r, g, b, a)) return;
        fill_round(cx - z * 0.28f, cy - z * 0.04f, z * 0.56f, z * 0.42f, 2.0f, r, g, b, a);
    }
    void icon_lock_state(float cx, float cy, float z, bool locked, float r, float g, float b, float a) {
        if (glyph(locked ? 0xE72E : 0xE785, cx, cy, z * 0.96f, r, g, b, a)) return;
        fill_round(cx - z * 0.28f, cy - z * 0.04f, z * 0.56f, z * 0.42f, 2.0f, r, g, b, a);
    }
    void icon_check(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE73E, cx, cy, z * 0.96f, r, g, b, a)) return;
        D2D1_POINT_2F pts[3] = { { cx - z * 0.32f, cy + z * 0.02f }, { cx - z * 0.08f, cy + z * 0.28f }, { cx + z * 0.36f, cy - z * 0.24f } };
        poly(pts, 3, false, false, 1.8f, r, g, b, a);
    }
    void icon_output_device(float cx, float cy, float z, int kind, float r, float g, float b, float a) {
        // kind: 0=speaker, 1=bluetooth, 2=headphones/usb
        wchar_t ch = kind == 1 ? 0xE702 : (kind == 2 ? 0xE7F6 : 0xE7F5);
        if (glyph(ch, cx, cy, z * 0.92f, r, g, b, a)) return;
        icon_speaker(cx, cy, z, 0.7f, false, r, g, b, a);
    }
    void icon_file(float cx, float cy, float z, bool folder, float r, float g, float b, float a) {
        if (glyph(folder ? 0xE8B7 : 0xE8A5, cx, cy, z * 0.92f, r, g, b, a)) return;
        fill_round(cx - z * 0.3f, cy - z * 0.35f, z * 0.6f, z * 0.7f, 2.0f, r, g, b, a * 0.3f);
    }
    void icon_switch(float cx, float cy, float z, float r, float g, float b, float a) {
        if (glyph(0xE8AB, cx, cy, z * 0.92f, r, g, b, a)) return;
        line(cx - z * 0.35f, cy, cx + z * 0.35f, cy, 1.5f, r, g, b, a);
    }
    void icon_link(float cx, float cy, float z, bool connected, float r, float g, float b, float a) {
        if (glyph(connected ? 0xE71B : 0xE702, cx, cy, z * 0.92f, r, g, b, a)) return;
        stroke_circle(cx, cy, z * 0.3f, 1.5f, r, g, b, a);
    }

    // Styled media transport icon supporting fluent | filled | outline | pill-play
    // kind: 1=shuffle, 2=prev, 3=play/pause, 4=next, 5=repeat, 6=like
    void draw_media_icon(int kind, const std::string &style, float cx, float cy, float z,
                         float r, float g, float b, float a,
                         bool playing, int repeat_mode, bool liked,
                         float ac_r, float ac_g, float ac_b, bool dark_bg) {
        bool is_filled = (style == "filled");
        bool is_outline = (style == "outline");
        bool is_pill_play = (style == "pill-play");

        if (kind == 3 && is_pill_play) {
            float rad = std::max(7.0f, z * 0.76f);
            fill_circle(cx, cy, rad, r, g, b, 0.96f);
            float ir = dark_bg ? 0.08f : 0.98f;
            float sz = z * 0.68f;
            if (playing) {
                float bw = std::max(1.8f, sz * 0.24f);
                fill_round(cx - sz * 0.28f, cy - sz * 0.36f, bw, sz * 0.72f, 1.0f, ir, ir, ir, 0.98f);
                fill_round(cx + sz * 0.06f, cy - sz * 0.36f, bw, sz * 0.72f, 1.0f, ir, ir, ir, 0.98f);
            } else {
                fill_tri(cx - sz * 0.24f, cy - sz * 0.38f, cx + sz * 0.42f, cy, cx - sz * 0.24f, cy + sz * 0.38f, ir, ir, ir, 0.98f);
            }
            return;
        }

        if (kind == 2 && (is_filled || is_outline)) {
            float h = z * 0.38f, w = z * 0.34f;
            float bar_x = cx - w - 1.2f;
            line(bar_x, cy - h, bar_x, cy + h, is_filled ? 1.8f : 1.35f, r, g, b, a);
            D2D1_POINT_2F pts[3] = { { cx + w, cy - h }, { bar_x + 1.5f, cy }, { cx + w, cy + h } };
            poly(pts, 3, true, is_filled, 1.35f, r, g, b, a);
            return;
        }
        if (kind == 4 && (is_filled || is_outline)) {
            float h = z * 0.38f, w = z * 0.34f;
            float bar_x = cx + w + 1.2f;
            line(bar_x, cy - h, bar_x, cy + h, is_filled ? 1.8f : 1.35f, r, g, b, a);
            D2D1_POINT_2F pts[3] = { { cx - w, cy - h }, { bar_x - 1.5f, cy }, { cx - w, cy + h } };
            poly(pts, 3, true, is_filled, 1.35f, r, g, b, a);
            return;
        }
        if (kind == 3 && (is_filled || is_outline)) {
            if (playing) {
                float bw = is_filled ? std::max(2.2f, z * 0.24f) : std::max(1.6f, z * 0.16f);
                float bh = z * 0.78f;
                fill_round(cx - z * 0.28f, cy - bh * 0.5f, bw, bh, 1.0f, r, g, b, a);
                fill_round(cx + z * 0.08f, cy - bh * 0.5f, bw, bh, 1.0f, r, g, b, a);
            } else {
                float h = z * 0.42f;
                D2D1_POINT_2F pts[3] = { { cx - z * 0.28f, cy - h }, { cx + z * 0.42f, cy }, { cx - z * 0.28f, cy + h } };
                poly(pts, 3, true, is_filled, 1.4f, r, g, b, a);
            }
            return;
        }

        (void)ac_r; (void)ac_g; (void)ac_b;
        if (kind == 1) icon_shuffle(cx, cy, z, r, g, b, a);
        else if (kind == 2) icon_prev(cx, cy, z, r, g, b, a);
        else if (kind == 3) { if (playing) icon_pause(cx, cy, z, r, g, b, a); else icon_play(cx, cy, z, r, g, b, a); }
        else if (kind == 4) icon_next(cx, cy, z, r, g, b, a);
        else if (kind == 5) icon_repeat(cx, cy, z, repeat_mode, r, g, b, a);
        else if (kind == 6) icon_heart(cx, cy, z, liked, r, g, b, a);
    }

    // World-class 8-style Direct2D Audio Visualizer (Mirror | Monstercat | Wave | Dots | Blocks LED | Spine | Ring | Spectrum)
    void draw_visualizer(const std::string &style, const float *vals, const float *peaks, int src_n, int nb,
                         float x, float y, float w, float h, float bar_w_in, bool show_peaks,
                         float r, float g, float b, float a) {
        if (!rt || !vals || src_n <= 0 || nb <= 0 || w < 8.0f || h < 8.0f || a <= 0.005f) return;
        nb = std::clamp(nb, 4, 24);
        auto sample_v = [&](int i) -> float {
            int bi = std::clamp((i * src_n) / nb, 0, src_n - 1);
            return std::clamp(vals[bi], 0.0f, 1.0f);
        };
        auto sample_p = [&](int i) -> float {
            if (!peaks) return sample_v(i);
            int bi = std::clamp((i * src_n) / nb, 0, src_n - 1);
            return std::clamp(peaks[bi], 0.0f, 1.0f);
        };

        float pad_v = 3.0f;
        float max_h = std::max(8.0f, h - pad_v * 2.0f);
        float cy = y + h * 0.5f;
        float bot = y + h - pad_v;

        // 1. RING (VisBubble circular radial spectrum)
        if (style == "ring") {
            float cx = x + w * 0.5f;
            float base_r = std::min(w, h) * 0.24f;
            float ray_max = std::min(w, h) * 0.24f;
            stroke_circle(cx, cy, base_r, 1.3f, r, g, b, a * 0.45f);
            int rays = std::clamp(nb * 2, 12, 28);
            for (int i = 0; i < rays; ++i) {
                float ang = (float)i * (6.2831853f / (float)rays) - 1.5707963f;
                int si = (i < rays / 2) ? (i * nb / (rays / 2)) : ((rays - 1 - i) * nb / (rays / 2));
                float v = sample_v(std::clamp(si, 0, nb - 1));
                float r0 = base_r + 1.0f;
                float r1 = r0 + 1.8f + v * ray_max;
                line(cx + cosf(ang) * r0, cy + sinf(ang) * r0, cx + cosf(ang) * r1, cy + sinf(ang) * r1,
                     std::clamp(bar_w_in * 0.65f, 1.4f, 3.0f), r, g, b, a * (0.45f + 0.55f * v));
            }
            return;
        }

        // 2. WAVE (Cavasik smooth filled area waveform)
        if (style == "wave") {
            std::vector<D2D1_POINT_2F> top_pts;
            top_pts.reserve((size_t)nb + 2);
            for (int i = 0; i < nb; ++i) {
                float px = x + (nb > 1 ? (w * (float)i / (float)(nb - 1)) : (w * 0.5f));
                float py = bot - (2.0f + sample_v(i) * (max_h - 2.0f));
                top_pts.push_back({ px, py });
            }
            std::vector<D2D1_POINT_2F> area = top_pts;
            area.push_back({ x + w, bot });
            area.push_back({ x, bot });
            poly(area.data(), area.size(), true, true, 1.0f, r, g, b, a * 0.34f);
            poly(top_pts.data(), top_pts.size(), false, false, std::clamp(bar_w_in * 0.65f, 1.5f, 3.2f), r, g, b, a);
            return;
        }

        // 3. SPINE (Cavasik symmetrical dual-mirror diamond/envelope waveform)
        if (style == "spine") {
            std::vector<D2D1_POINT_2F> env;
            env.reserve((size_t)nb * 2);
            for (int i = 0; i < nb; ++i) {
                float px = x + (nb > 1 ? (w * (float)i / (float)(nb - 1)) : (w * 0.5f));
                float amp = 1.5f + sample_v(i) * (max_h * 0.48f);
                env.push_back({ px, cy - amp });
            }
            for (int i = nb - 1; i >= 0; --i) {
                float px = x + (nb > 1 ? (w * (float)i / (float)(nb - 1)) : (w * 0.5f));
                float amp = 1.5f + sample_v(i) * (max_h * 0.48f);
                env.push_back({ px, cy + amp });
            }
            poly(env.data(), env.size(), true, true, 1.0f, r, g, b, a * 0.42f);
            poly(env.data(), env.size(), true, false, 1.3f, r, g, b, a * 0.95f);
            line(x, cy, x + w, cy, 1.0f, r, g, b, a * 0.55f);
            return;
        }

        // Bar-column shared geometry
        float bw = std::clamp(bar_w_in, 1.8f, std::max(2.0f, w / (float)nb - 1.0f));
        float gap = (nb > 1) ? std::clamp((w - nb * bw) / (float)(nb - 1), 1.0f, 5.0f) : 0.0f;
        float tot = nb * bw + (nb - 1) * gap;
        float sx = x + (w - tot) * 0.5f;

        // 4. DOTS (Cava floating glowing dots + subtle reflection)
        if (style == "dots") {
            float rad = std::clamp(bw * 0.62f, 1.5f, 3.6f);
            for (int i = 0; i < nb; ++i) {
                float v = sample_v(i);
                float cx = sx + i * (bw + gap) + bw * 0.5f;
                float py = bot - rad - v * (max_h - rad * 2.0f);
                fill_circle(cx, py, rad, r, g, b, a);
                if (v > 0.12f) fill_circle(cx, bot - rad, rad * 0.65f, r, g, b, a * 0.28f);
                if (show_peaks) {
                    float p = sample_p(i);
                    float pky = bot - rad - p * (max_h - rad * 2.0f);
                    if (p > v + 0.06f) fill_circle(cx, pky, rad * 0.55f, r, g, b, a * 0.55f);
                }
            }
            return;
        }

        // 5. BLOCKS (Winamp / Retro LED segmented EQ blocks)
        if (style == "blocks") {
            float seg_h = 2.6f, seg_gap = 1.6f;
            int max_segs = std::max(3, (int)floorf((max_h + seg_gap) / (seg_h + seg_gap)));
            for (int i = 0; i < nb; ++i) {
                float v = sample_v(i);
                int lit = std::max(1, (int)lroundf(v * max_segs));
                float bx = sx + i * (bw + gap);
                for (int s = 0; s < lit; ++s) {
                    float sy = bot - (s + 1) * seg_h - s * seg_gap;
                    float frac = (float)s / (float)std::max(1, max_segs - 1);
                    fill_round(bx, sy, bw, seg_h, 0.8f, r, g, b, a * (0.55f + 0.45f * frac));
                }
                if (show_peaks) {
                    int pk = std::clamp((int)lroundf(sample_p(i) * max_segs), 1, max_segs);
                    if (pk > lit) {
                        float sy = bot - pk * seg_h - (pk - 1) * seg_gap;
                        fill_round(bx, sy, bw, seg_h * 0.85f, 0.8f, 1.0f, 1.0f, 1.0f, a * 0.85f);
                    }
                }
            }
            return;
        }

        // 6. MONSTERCAT (Iconic bottom-up bars + gravity-falling peak hold caps)
        if (style == "monstercat") {
            for (int i = 0; i < nb; ++i) {
                float v = sample_v(i);
                float bh = 2.5f + v * (max_h - 4.0f);
                float bx = sx + i * (bw + gap);
                fill_round(bx, bot - bh, bw, bh, std::min(1.5f, bw * 0.4f), r, g, b, a);
                if (show_peaks) {
                    float p = sample_p(i);
                    float ph = 2.5f + p * (max_h - 4.0f);
                    float cap_y = std::max(y + pad_v, bot - ph - 2.6f);
                    fill_round(bx, cap_y, bw, 1.8f, 0.8f, r, g, b, a * 0.85f);
                }
            }
            return;
        }

        // 7. SPECTRUM (vis_taskbar center-outward bass-in-middle mirrored bars)
        if (style == "spectrum") {
            float mid_i = (nb - 1) * 0.5f;
            for (int i = 0; i < nb; ++i) {
                float dist = fabsf((float)i - mid_i) / std::max(1.0f, mid_i);
                int bi = std::clamp((int)lroundf(dist * (nb - 1)), 0, nb - 1);
                float v = sample_v(bi);
                float bh = 2.5f + v * (max_h - 2.5f);
                float bx = sx + i * (bw + gap);
                fill_round(bx, bot - bh, bw, bh, bw * 0.45f, r, g, b, a * (0.65f + 0.35f * (1.0f - dist * 0.5f)));
            }
            return;
        }

        // 8. MIRROR (Default Plasma symmetrical center-aligned capsules)
        for (int i = 0; i < nb; ++i) {
            float v = sample_v(i);
            float bh = 3.0f + v * (max_h - 3.0f);
            float bx = sx + i * (bw + gap);
            fill_round(bx, cy - bh * 0.5f, bw, bh, bw * 0.5f, r, g, b, a);
        }
    }
};

// ---------- Local IPC snapshot for live Media Pill preview in Settings (strictly local %APPDATA%) ----------
struct NowPlayingInfo {
    bool available = false;
    bool playing = false;
    int64_t pos_ms = 0;
    int64_t dur_ms = 0;
    uint64_t cover_key = 0;
    std::wstring title;
    std::wstring artist;
    std::wstring lyric;
};

inline std::wstring now_playing_path() {
    std::wstring d = cfg::dir_path();
    return d.empty() ? L"" : (d + L"\\now_playing.txt");
}
inline std::wstring now_cover_path() {
    std::wstring d = cfg::dir_path();
    return d.empty() ? L"" : (d + L"\\now_cover.bin");
}

inline void save_now_playing(bool available, bool playing, int64_t pos_ms, int64_t dur_ms,
                             uint64_t cover_key, const std::wstring &title, const std::wstring &artist,
                             const std::wstring &lyric, const std::vector<uint8_t> &cover_bytes) {
    static uint64_t s_last_cover_key = 0;
    static ULONGLONG s_last_write_ms = 0;
    static bool s_last_avail = false, s_last_play = false;
    static std::wstring s_last_title, s_last_lyr;

    ULONGLONG now = GetTickCount64();
    bool state_changed = (available != s_last_avail) || (playing != s_last_play) ||
                         (title != s_last_title) || (lyric != s_last_lyr) || (cover_key != s_last_cover_key);
    if (!state_changed && (now - s_last_write_ms) < 900) return;

    s_last_write_ms = now;
    s_last_avail = available; s_last_play = playing; s_last_title = title; s_last_lyr = lyric;

    auto to_u8 = [](const std::wstring &w) {
        if (w.empty()) return std::string{};
        int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
        std::string s(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
        for (char &c : s) if (c == '\r' || c == '\n') c = ' ';
        return s;
    };

    if (cover_key != s_last_cover_key) {
        s_last_cover_key = cover_key;
        std::wstring cp = now_cover_path();
        if (!cp.empty()) {
            if (cover_bytes.empty()) {
                DeleteFileW(cp.c_str());
            } else {
                std::wstring tmp = cp + L".tmp";
                HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hf != INVALID_HANDLE_VALUE) {
                    DWORD wr = 0;
                    BOOL ok = WriteFile(hf, cover_bytes.data(), (DWORD)cover_bytes.size(), &wr, nullptr);
                    CloseHandle(hf);
                    if (ok) MoveFileExW(tmp.c_str(), cp.c_str(), MOVEFILE_REPLACE_EXISTING);
                    else DeleteFileW(tmp.c_str());
                }
            }
        }
    }

    std::wstring np = now_playing_path();
    if (np.empty()) return;
    char hdr[160];
    sprintf_s(hdr, "%d\n%d\n%lld\n%lld\n%llu\n", available ? 1 : 0, playing ? 1 : 0,
              (long long)pos_ms, (long long)dur_ms, (unsigned long long)cover_key);
    std::string body = std::string(hdr) + to_u8(title) + "\n" + to_u8(artist) + "\n" + to_u8(lyric) + "\n";
    std::wstring tmp = np + L".tmp";
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        BOOL ok = WriteFile(hf, body.data(), (DWORD)body.size(), &wr, nullptr);
        CloseHandle(hf);
        if (ok) MoveFileExW(tmp.c_str(), np.c_str(), MOVEFILE_REPLACE_EXISTING);
        else DeleteFileW(tmp.c_str());
    }
}

inline bool load_now_playing(NowPlayingInfo &out, std::vector<uint8_t> *cover_out = nullptr) {
    out = NowPlayingInfo{};
    std::wstring np = now_playing_path();
    if (np.empty()) return false;
    HANDLE hf = CreateFileW(np.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    std::string buf;
    if (GetFileSizeEx(hf, &sz) && sz.QuadPart > 0 && sz.QuadPart < 65536) {
        buf.resize((size_t)sz.QuadPart);
        DWORD rd = 0;
        if (ReadFile(hf, buf.data(), (DWORD)buf.size(), &rd, nullptr)) buf.resize(rd);
        else buf.clear();
    }
    CloseHandle(hf);
    if (buf.empty()) return false;

    auto from_u8 = [](const std::string &s) {
        if (s.empty()) return std::wstring{};
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
        return w;
    };

    std::vector<std::string> lines;
    size_t st = 0;
    while (st <= buf.size()) {
        size_t nl = buf.find('\n', st);
        if (nl == std::string::npos) { lines.push_back(buf.substr(st)); break; }
        std::string l = buf.substr(st, nl - st);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(std::move(l));
        st = nl + 1;
    }
    if (lines.size() < 7) return false;
    try {
        out.available = (std::stoi(lines[0]) != 0);
        out.playing = (std::stoi(lines[1]) != 0);
        out.pos_ms = std::stoll(lines[2]);
        out.dur_ms = std::stoll(lines[3]);
        out.cover_key = std::stoull(lines[4]);
    } catch (...) { return false; }
    out.title = from_u8(lines[5]);
    out.artist = from_u8(lines[6]);
    if (lines.size() >= 8) out.lyric = from_u8(lines[7]);

    if (cover_out) {
        cover_out->clear();
        if (out.available && out.cover_key != 0) {
            std::wstring cp = now_cover_path();
            HANDLE cf = CreateFileW(cp.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (cf != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER csz{};
                if (GetFileSizeEx(cf, &csz) && csz.QuadPart > 0 && csz.QuadPart < 4 * 1024 * 1024) {
                    cover_out->resize((size_t)csz.QuadPart);
                    DWORD rd = 0;
                    if (!ReadFile(cf, cover_out->data(), (DWORD)cover_out->size(), &rd, nullptr)) cover_out->clear();
                    else cover_out->resize(rd);
                }
                CloseHandle(cf);
            }
        }
    }
    return true;
}

} // namespace ui
