#include "../common/d2d.hpp"
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audiopolicy.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>

static constexpr int VOL_W = 240;
static constexpr int VOL_COLLAPSED_H = 48;
static constexpr int VOL_ROW_H = 34;
static constexpr int MAX_SESS = 5;
static constexpr int MAX_MON = 4;
static constexpr ULONGLONG HIDE_MS = 1800;

struct SessionItem {
    ISimpleAudioVolume *vol = nullptr;
    float level = 1.0f;
    bool muted = false;
    std::wstring name, exe;
};
struct MonitorItem {
    HANDLE phys = nullptr;
    DWORD mn = 0, cur = 0, mx = 100;
    float ratio = 0.5f;
    std::wstring name;
};

static ui::D2DEngine g_eng;
static ui::Surface g_surf;
static ui::Theme g_theme;
static HWND g_hwnd = nullptr;
static HHOOK g_hook = nullptr;
static IAudioEndpointVolume *g_ep = nullptr;
static std::vector<SessionItem> g_sessions;
static std::vector<MonitorItem> g_monitors;
static float g_master = 0.5f;
static bool g_muted = false, g_visible = false, g_closing = false, g_expanded = false;
static bool g_drag_master = false;
static int g_drag_sess = -1, g_drag_mon = -1, g_hover_row = -1, g_hover_mon = -1;
static int g_base_x = 0, g_bottom_y = 0;
static ULONGLONG g_last_ms = 0, g_last_input_ms = 0, g_last_self_ms = 0;

struct VolCallback : IAudioEndpointVolumeCallback {
    LONG refs = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (riid == IID_IUnknown || riid == __uuidof(IAudioEndpointVolumeCallback)) { *ppv = this; AddRef(); return S_OK; }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { return InterlockedDecrement(&refs); }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA data) override {
        if (!data || !g_hwnd) return S_OK;
        // Ignore notifications triggered by our own UI sliders/key handler.
        if (GetTickCount64() - g_last_self_ms < 120) return S_OK;
        PostMessageW(g_hwnd, WM_USER + 43, 0, 0);
        return S_OK;
    }
};
static VolCallback g_vol_cb;

static ui::Spring g_open_p(0.0f, 360.0f, 30.0f);
static ui::Spring g_height((float)VOL_COLLAPSED_H, 320.0f, 28.0f);
static ui::Spring g_chev(0.0f, 420.0f, 34.0f);
static ui::Spring g_expand_fade(0.0f, 300.0f, 28.0f);
static ui::Spring g_master_vis(0.5f, 460.0f, 38.0f);

static void read_master() {
    if (!g_ep) return;
    float v = 0.5f; BOOL m = FALSE;
    g_ep->GetMasterVolumeLevelScalar(&v);
    g_ep->GetMute(&m);
    g_master = v; g_muted = (m != FALSE);
}
static void clear_sessions() {
    for (auto &s : g_sessions) if (s.vol) s.vol->Release();
    g_sessions.clear();
}
static void clear_monitors() {
    for (auto &m : g_monitors) if (m.phys) DestroyPhysicalMonitor(m.phys);
    g_monitors.clear();
}
static void refresh_sessions() {
    clear_sessions();
    IMMDeviceEnumerator *en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return;
    IMMDevice *dev = nullptr;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) && dev) {
        IAudioSessionManager2 *mgr = nullptr;
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void **)&mgr)) && mgr) {
            IAudioSessionEnumerator *se = nullptr;
            if (SUCCEEDED(mgr->GetSessionEnumerator(&se)) && se) {
                int cnt = 0; se->GetCount(&cnt);
                for (int i = 0; i < cnt && (int)g_sessions.size() < MAX_SESS; ++i) {
                    IAudioSessionControl *c = nullptr;
                    if (FAILED(se->GetSession(i, &c)) || !c) continue;
                    IAudioSessionControl2 *c2 = nullptr; DWORD pid = 0;
                    if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2))) && c2) { c2->GetProcessId(&pid); c2->Release(); }
                    ISimpleAudioVolume *sv = nullptr;
                    if (pid != 0 && SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&sv))) && sv) {
                        SessionItem it; it.vol = sv;
                        BOOL mu = FALSE; sv->GetMasterVolume(&it.level); sv->GetMute(&mu); it.muted = (mu != FALSE);
                        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                        if (hp) {
                            wchar_t p[MAX_PATH]{}; DWORD sz = MAX_PATH;
                            if (QueryFullProcessImageNameW(hp, 0, p, &sz)) it.exe = p;
                            CloseHandle(hp);
                        }
                        if (!it.exe.empty()) {
                            auto sl = it.exe.rfind(L'\\');
                            it.name = (sl != std::wstring::npos) ? it.exe.substr(sl + 1) : it.exe;
                            auto dot = it.name.rfind(L'.');
                            if (dot != std::wstring::npos) it.name.resize(dot);
                        } else it.name = L"App";
                        g_sessions.push_back(std::move(it));
                    }
                    c->Release();
                }
                se->Release();
            }
            mgr->Release();
        }
        dev->Release();
    }
    en->Release();
}
static std::vector<std::wstring> load_monitor_names() {
    std::vector<std::wstring> out;
    wchar_t ad[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH) == 0) return out;
    std::wstring path = std::wstring(ad) + L"\\FluentFlyout\\settings-native.json";
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return out;
    DWORD sz = GetFileSize(hf, nullptr);
    if (sz > 0 && sz < 256 * 1024) {
        std::string txt(sz, '\0');
        DWORD rd = 0; ReadFile(hf, txt.data(), sz, &rd, nullptr);
        auto pos = txt.find("\"monitor_names\"");
        if (pos != std::string::npos) {
            auto lb = txt.find('[', pos), rb = txt.find(']', lb == std::string::npos ? 0 : lb);
            if (lb != std::string::npos && rb != std::string::npos) {
                std::string arr = txt.substr(lb + 1, rb - lb - 1);
                size_t p = 0;
                while ((p = arr.find('"', p)) != std::string::npos) {
                    auto q = arr.find('"', p + 1);
                    if (q == std::string::npos) break;
                    std::string s = arr.substr(p + 1, q - p - 1);
                    int wn = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
                    std::wstring ws(wn, L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), ws.data(), wn);
                    out.push_back(ws);
                    p = q + 1;
                }
            }
        }
    }
    CloseHandle(hf);
    return out;
}

static std::vector<std::wstring> g_mon_names;

static BOOL CALLBACK mon_cb(HMONITOR hm, HDC, LPRECT, LPARAM) {
    if ((int)g_monitors.size() >= MAX_MON) return FALSE;
    DWORD n = 0;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(hm, &n) || n == 0) return TRUE;
    n = std::min<DWORD>(n, 2);
    PHYSICAL_MONITOR pm[2]{};
    if (GetPhysicalMonitorsFromHMONITOR(hm, n, pm)) {
        for (DWORD i = 0; i < n && (int)g_monitors.size() < MAX_MON; ++i) {
            DWORD mn = 0, cu = 0, mx = 0;
            if (GetMonitorBrightness(pm[i].hPhysicalMonitor, &mn, &cu, &mx) && mx > mn) {
                MonitorItem m;
                m.phys = pm[i].hPhysicalMonitor; m.mn = mn; m.cur = cu; m.mx = mx;
                m.ratio = (float)(cu - mn) / (float)(mx - mn);
                size_t idx = g_monitors.size();
                if (idx < g_mon_names.size() && !g_mon_names[idx].empty()) {
                    m.name = g_mon_names[idx];
                } else {
                    wchar_t b[32]; swprintf_s(b, L"Display %d", (int)idx + 1);
                    m.name = b;
                }
                g_monitors.push_back(std::move(m));
            } else DestroyPhysicalMonitor(pm[i].hPhysicalMonitor);
        }
    }
    return TRUE;
}
static void refresh_monitors() {
    clear_monitors();
    g_mon_names = load_monitor_names();
    EnumDisplayMonitors(nullptr, nullptr, mon_cb, 0);
}

static float target_h() {
    if (!g_expanded) return (float)VOL_COLLAPSED_H;
    int sc = (int)g_sessions.size(), mc = (int)g_monitors.size();
    int h = sc > 0 ? 84 + sc * VOL_ROW_H + 4 : 100;
    if (mc > 0) h += 32 + mc * VOL_ROW_H + 6;
    return (float)h;
}
static void draw_thumb(float cx, float cy, float a) {
    float o = g_theme.dark ? 0.27f : 1.0f, rng = g_theme.dark ? 1.0f : 0.0f;
    g_surf.fill_circle(cx, cy, 8.0f, o, o, o, a);
    g_surf.stroke_circle(cx, cy, 8.0f, 1.0f, rng, rng, rng, 0.14f * a);
    g_surf.fill_circle(cx, cy, 4.5f, g_theme.ar, g_theme.ag, g_theme.ab, a);
}

static void render_frame() {
    if (!g_visible) return;
    int h = std::max(VOL_COLLAPSED_H, (int)lroundf(g_height.value));
    float op = std::clamp(g_open_p.value, 0.0f, 1.0f);
    float ef = std::clamp(g_expand_fade.value, 0.0f, 1.0f);
    float mv = std::clamp(g_master_vis.value, 0.0f, 1.0f);
    int dy = (int)lroundf(28.0f * (1.0f - op));
    SetLayeredWindowAttributes(g_hwnd, 0, (BYTE)(op * 255.0f + 0.5f), LWA_ALPHA);
    SetWindowPos(g_hwnd, nullptr, g_base_x, g_bottom_y - h + dy, VOL_W, h, SWP_NOZORDER | SWP_NOACTIVATE);

    g_surf.resize(VOL_W, h);
    if (!g_surf.begin()) return;
    g_surf.clear(0, 0, 0, 0);

    if (g_theme.dark) g_surf.fill_round(0, 0, (float)VOL_W, (float)h, ui::ds::R_CARD, 18/255.f, 18/255.f, 20/255.f, ui::ds::GLASS_DARK);
    else g_surf.fill_round(0, 0, (float)VOL_W, (float)h, ui::ds::R_CARD, 248/255.f, 248/255.f, 250/255.f, ui::ds::GLASS_LIGHT);

    float fg = g_theme.fg();
    // Compact master row (strict 4px grid, aligned left edge x = 48 for ALL sliders!)
    g_surf.icon_speaker(22.0f, 24.0f, 17.0f, mv, g_muted, fg, fg, fg, 0.96f);
    float tx = 48.0f, tw = (float)(VOL_W - 126);
    g_surf.fill_round(tx, 22.0f, tw, 4.0f, 2.0f, fg, fg, fg, ui::ds::TRACK_A);
    g_surf.fill_round(tx, 22.0f, tw * mv, 4.0f, 2.0f, g_theme.ar, g_theme.ag, g_theme.ab, 1.0f);
    draw_thumb(tx + tw * mv, 24.0f, 1.0f);
    wchar_t pct[16]; swprintf_s(pct, L"%d", (int)lroundf(g_master * 100.0f));
    g_surf.text(pct, (float)(VOL_W - 68), 8.0f, 32.0f, 32.0f, 13.5f, 500, 1, fg, fg, fg, 0.96f);

    float dir = 1.0f - 2.0f * g_chev.value;
    float cx = VOL_W - 20.0f, cy = 24.0f, cr = 4.5f;
    g_surf.line(cx - cr, cy - cr * 0.5f * dir, cx, cy + cr * 0.5f * dir, 1.5f, fg, fg, fg, 0.88f);
    g_surf.line(cx, cy + cr * 0.5f * dir, cx + cr, cy - cr * 0.5f * dir, 1.5f, fg, fg, fg, 0.88f);

    // Mixer + brightness (compact spacing, real monitor names!)
    if (ef > 0.02f && h > 54) {
        g_surf.line(ui::ds::SP_MD, 50.0f, VOL_W - ui::ds::SP_MD, 50.0f, ui::ds::BORDER_W, fg, fg, fg, ui::ds::DIVIDER_A * ef);
        if (h > 64) {
            std::wstring hdr = (g_hover_row >= 0 && g_hover_row < (int)g_sessions.size()) ? g_sessions[g_hover_row].name : L"Volume Mixer";
            g_surf.text(hdr, ui::ds::SP_LG, 55.0f, VOL_W - 32.0f, 22.0f, 12.5f, 600, 0,
                g_hover_row >= 0 ? g_theme.ar : fg, g_hover_row >= 0 ? g_theme.ag : fg, g_hover_row >= 0 ? g_theme.ab : fg, ef);
        }
        float stx = 48.0f, stw = (float)(VOL_W - 100);
        for (int i = 0; i < (int)g_sessions.size(); ++i) {
            float ry = (float)(82 + i * VOL_ROW_H); if (ry > h - 6) break;
            auto &s = g_sessions[i];
            if (g_hover_row == i) g_surf.fill_round(ui::ds::SP_SM, ry + 1.0f, VOL_W - 16.0f, 32.0f, ui::ds::R_ITEM, fg, fg, fg, (g_theme.dark ? ui::ds::HOVER_DARK : ui::ds::HOVER_LIGHT) * ef);
            g_surf.draw_icon(s.exe, 13.0f, ry + 7.0f, 20.0f, (s.muted ? 0.45f : 1.0f) * ef);
            g_surf.fill_round(stx, ry + 15.0f, stw, 4.0f, 2.0f, fg, fg, fg, ui::ds::TRACK_A * ef);
            g_surf.fill_round(stx, ry + 15.0f, stw * s.level, 4.0f, 2.0f, g_theme.ar, g_theme.ag, g_theme.ab, ef);
            draw_thumb(stx + stw * s.level, ry + 17.0f, ef);
            wchar_t sp[16]; swprintf_s(sp, L"%d", (int)lroundf(s.level * 100.0f));
            g_surf.text(sp, (float)(VOL_W - 44), ry + 7.0f, 32.0f, 20.0f, 11.5f, 400, 1, fg, fg, fg, 0.85f * ef);
        }
        int base = g_sessions.empty() ? 100 : 88 + (int)g_sessions.size() * VOL_ROW_H;
        if (!g_monitors.empty() && base < h - 8) {
            g_surf.line(ui::ds::SP_MD, (float)base, VOL_W - ui::ds::SP_MD, (float)base, ui::ds::BORDER_W, fg, fg, fg, ui::ds::DIVIDER_A * ef);
            std::wstring bh = (g_hover_mon >= 0 && g_hover_mon < (int)g_monitors.size()) ? g_monitors[g_hover_mon].name : L"Brightness";
            g_surf.text(bh, ui::ds::SP_LG, (float)(base + 5), VOL_W - 32.0f, 22.0f, 12.5f, 600, 0,
                g_hover_mon >= 0 ? g_theme.ar : fg, g_hover_mon >= 0 ? g_theme.ag : fg, g_hover_mon >= 0 ? g_theme.ab : fg, ef);
            for (int i = 0; i < (int)g_monitors.size(); ++i) {
                float ry = (float)(base + 32 + i * VOL_ROW_H); if (ry > h - 6) break;
                auto &m = g_monitors[i];
                if (g_hover_mon == i) g_surf.fill_round(ui::ds::SP_SM, ry + 1.0f, VOL_W - 16.0f, 32.0f, ui::ds::R_ITEM, fg, fg, fg, (g_theme.dark ? ui::ds::HOVER_DARK : ui::ds::HOVER_LIGHT) * ef);
                g_surf.icon_sun(23.0f, ry + 17.0f, 16.0f, fg, fg, fg, 0.88f * ef);
                g_surf.fill_round(stx, ry + 15.0f, stw, 4.0f, 2.0f, fg, fg, fg, ui::ds::TRACK_A * ef);
                g_surf.fill_round(stx, ry + 15.0f, stw * m.ratio, 4.0f, 2.0f, g_theme.ar, g_theme.ag, g_theme.ab, ef);
                draw_thumb(stx + stw * m.ratio, ry + 17.0f, ef);
                wchar_t mp[16]; swprintf_s(mp, L"%d", (int)lroundf(m.ratio * 100.0f));
                g_surf.text(mp, (float)(VOL_W - 44), ry + 7.0f, 32.0f, 20.0f, 11.5f, 400, 1, fg, fg, fg, 0.85f * ef);
            }
        }
    }

    g_surf.stroke_round(0.5f, 0.5f, VOL_W - 1.0f, h - 1.0f, ui::ds::R_CARD, ui::ds::BORDER_W, fg, fg, fg, g_theme.dark ? ui::ds::RIM_DARK : ui::ds::RIM_LIGHT);
    g_surf.end();
}

static void open_vol(bool expand_too) {
    g_theme.refresh();
    RECT wa{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_base_x = wa.left + (wa.right - wa.left - VOL_W) / 2;
    g_bottom_y = wa.bottom - 16;
    if (!g_visible) {
        ui::dark_frame(g_hwnd, g_theme.dark);
        ui::apply_acrylic(g_hwnd, g_theme.dark, g_theme.dark ? 180 : 210);
        g_surf.open(&g_eng, g_hwnd, VOL_W, VOL_COLLAPSED_H);
        g_open_p.snap(0.0f); g_open_p.target = 1.0f;
        g_height.snap((float)VOL_COLLAPSED_H);
        g_chev.snap(0.0f); g_expand_fade.snap(0.0f);
        g_master_vis.snap(g_master);
        g_expanded = false;
        g_visible = true; g_closing = false;
        SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);
        SetWindowPos(g_hwnd, HWND_TOPMOST, g_base_x, g_bottom_y - VOL_COLLAPSED_H + 28, VOL_W, VOL_COLLAPSED_H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else if (g_closing) {
        g_closing = false; g_open_p.target = 1.0f;
    }
    if (expand_too) {
        g_expanded = !g_expanded;
        if (g_expanded) { refresh_sessions(); refresh_monitors(); }
        g_chev.target = g_expanded ? 1.0f : 0.0f;
        g_expand_fade.target = g_expanded ? 1.0f : 0.0f;
    }
    g_last_input_ms = g_last_ms = GetTickCount64();
    SetTimer(g_hwnd, 1, 6, nullptr);
}

static LRESULT CALLBACK hook_proc(int code, WPARAM wp, LPARAM lp) {
    if (code >= 0) {
        auto *kb = (KBDLLHOOKSTRUCT *)lp;
        // Accept both physical and driver-injected volume keys (FN keys / wireless headsets / Bluetooth).
        if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
            if (kb->vkCode == VK_VOLUME_UP || kb->vkCode == VK_VOLUME_DOWN || kb->vkCode == VK_VOLUME_MUTE) {
                PostMessageW(g_hwnd, WM_USER + 40, kb->vkCode, 0);
                // Swallow volume keys so Windows' overlapping native OSD never appears!
                return 1;
            }
            if (kb->vkCode == 'V' && (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_MENU) & 0x8000)) {
                PostMessageW(g_hwnd, WM_USER + 42, 0, 0);
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_USER + 40: {
        read_master();
        g_last_self_ms = GetTickCount64();
        if (wp == VK_VOLUME_UP) {
            g_master = std::clamp(g_master + 0.02f, 0.0f, 1.0f); g_muted = false;
            if (g_ep) { g_ep->SetMute(FALSE, nullptr); g_ep->SetMasterVolumeLevelScalar(g_master, nullptr); }
        } else if (wp == VK_VOLUME_DOWN) {
            g_master = std::clamp(g_master - 0.02f, 0.0f, 1.0f);
            if (g_ep) g_ep->SetMasterVolumeLevelScalar(g_master, nullptr);
        } else if (wp == VK_VOLUME_MUTE) {
            g_muted = !g_muted; if (g_ep) g_ep->SetMute(g_muted ? TRUE : FALSE, nullptr);
        }
        open_vol(false);
        return 0;
    }
    case WM_USER + 42: read_master(); open_vol(true); return 0;
    case WM_USER + 43: read_master(); open_vol(false); return 0;
    case WM_TIMER: {
        ULONGLONG now = GetTickCount64();
        float dt = (now - g_last_ms) / 1000.0f; g_last_ms = now;
        POINT pt; GetCursorPos(&pt); RECT rc{};
        bool over = GetWindowRect(hwnd, &rc) && PtInRect(&rc, pt);
        if (!g_closing && (over || g_drag_master || g_drag_sess >= 0 || g_drag_mon >= 0)) g_last_input_ms = now;
        else if (!g_closing && now - g_last_input_ms > HIDE_MS) { g_closing = true; g_open_p.target = 0.0f; }

        g_height.target = target_h();
        bool m = g_open_p.step_norm(dt);
        m |= g_height.step(dt);
        m |= g_chev.step_norm(dt);
        m |= g_expand_fade.step_norm(dt);
        if (g_drag_master) g_master_vis.snap(g_master);
        else { g_master_vis.target = g_master; m |= g_master_vis.step_norm(dt); }

        if (g_closing && !m && g_open_p.value <= 0.005f) {
            g_visible = g_closing = g_expanded = false;
            ShowWindow(hwnd, SW_HIDE);
            clear_monitors();
            g_surf.close_rt();
            KillTimer(hwnd, 1);
            return 0;
        }
        render_frame();
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        g_last_input_ms = GetTickCount64();
        if (x >= 4 && x <= 42 && y >= 7 && y <= 43) {
            g_muted = !g_muted; if (g_ep) g_ep->SetMute(g_muted ? TRUE : FALSE, nullptr);
        } else if (x >= VOL_W - 40 && x <= VOL_W - 4 && y >= 7 && y <= 43) {
            open_vol(true);
        } else if (x >= 44 && x <= VOL_W - 72 && y >= 6 && y <= 42) {
            g_drag_master = true; SetCapture(hwnd);
            g_master = std::clamp((x - 48.0f) / (VOL_W - 126.0f), 0.0f, 1.0f);
            if (g_ep) g_ep->SetMasterVolumeLevelScalar(g_master, nullptr);
        } else if (g_expanded) {
            for (int i = 0; i < (int)g_sessions.size(); ++i) {
                int ry = 82 + i * VOL_ROW_H;
                if (y >= ry && y < ry + VOL_ROW_H) {
                    if (x >= 8 && x <= 40) {
                        g_sessions[i].muted = !g_sessions[i].muted;
                        g_sessions[i].vol->SetMute(g_sessions[i].muted ? TRUE : FALSE, nullptr);
                    } else if (x >= 44 && x <= VOL_W - 48) {
                        g_drag_sess = i; SetCapture(hwnd);
                        float r = std::clamp((x - 48.0f) / (VOL_W - 100.0f), 0.0f, 1.0f);
                        g_sessions[i].level = r; g_sessions[i].vol->SetMasterVolume(r, nullptr);
                    }
                    break;
                }
            }
            int base = g_sessions.empty() ? 100 : 88 + (int)g_sessions.size() * VOL_ROW_H;
            for (int i = 0; i < (int)g_monitors.size(); ++i) {
                int ry = base + 32 + i * VOL_ROW_H;
                if (y >= ry && y < ry + VOL_ROW_H && x >= 44 && x <= VOL_W - 48) {
                    g_drag_mon = i; SetCapture(hwnd);
                    auto &m = g_monitors[i];
                    m.ratio = std::clamp((x - 48.0f) / (VOL_W - 100.0f), 0.0f, 1.0f);
                    m.cur = m.mn + (DWORD)lroundf(m.ratio * (m.mx - m.mn));
                    SetMonitorBrightness(m.phys, m.cur);
                    break;
                }
            }
        }
        render_frame();
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_drag_master || g_drag_sess >= 0 || g_drag_mon >= 0) ReleaseCapture();
        g_drag_master = false; g_drag_sess = g_drag_mon = -1;
        g_last_input_ms = GetTickCount64();
        return 0;
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (g_drag_master) {
            g_last_self_ms = GetTickCount64();
            g_master = std::clamp((x - 48.0f) / (VOL_W - 126.0f), 0.0f, 1.0f);
            if (g_ep) g_ep->SetMasterVolumeLevelScalar(g_master, nullptr);
            g_last_input_ms = g_last_self_ms;
        } else if (g_drag_sess >= 0 && g_drag_sess < (int)g_sessions.size()) {
            float r = std::clamp((x - 48.0f) / (VOL_W - 100.0f), 0.0f, 1.0f);
            g_sessions[g_drag_sess].level = r; g_sessions[g_drag_sess].vol->SetMasterVolume(r, nullptr);
            g_last_input_ms = GetTickCount64();
        } else if (g_drag_mon >= 0 && g_drag_mon < (int)g_monitors.size()) {
            auto &m = g_monitors[g_drag_mon];
            m.ratio = std::clamp((x - 48.0f) / (VOL_W - 100.0f), 0.0f, 1.0f);
            m.cur = m.mn + (DWORD)lroundf(m.ratio * (m.mx - m.mn));
            SetMonitorBrightness(m.phys, m.cur);
            g_last_input_ms = GetTickCount64();
        } else if (g_expanded) {
            int nhr = -1, nhm = -1;
            for (int i = 0; i < (int)g_sessions.size(); ++i) {
                int ry = 82 + i * VOL_ROW_H;
                if (y >= ry && y < ry + VOL_ROW_H) { nhr = i; break; }
            }
            int base = g_sessions.empty() ? 100 : 88 + (int)g_sessions.size() * VOL_ROW_H;
            for (int i = 0; i < (int)g_monitors.size(); ++i) {
                int ry = base + 32 + i * VOL_ROW_H;
                if (y >= ry && y < ry + VOL_ROW_H) { nhm = i; break; }
            }
            g_hover_row = nhr; g_hover_mon = nhm;
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        g_master = std::clamp(g_master + (d > 0 ? 0.02f : -0.02f), 0.0f, 1.0f);
        if (g_ep) g_ep->SetMasterVolumeLevelScalar(g_master, nullptr);
        g_last_input_ms = GetTickCount64();
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR, int) {
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\CppVolumePillSingleInstance");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    timeBeginPeriod(1);
    g_theme.refresh();
    g_eng.init();

    IMMDeviceEnumerator *en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) && en) {
        IMMDevice *dev = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) && dev) {
            dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void **)&g_ep);
            dev->Release();
        }
        en->Release();
    }
    if (g_ep) g_ep->RegisterControlChangeNotify(&g_vol_cb);
    read_master();

    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"CppVolumePillWnd";
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        L"CppVolumePillWnd", L"Volume", WS_POPUP, -32000, -32000, VOL_W, VOL_COLLAPSED_H, nullptr, nullptr, hi, nullptr);
    ui::dark_frame(g_hwnd, g_theme.dark);
    ui::round_corners(g_hwnd, true);
    ui::disable_dwm_transitions(g_hwnd);
    ui::apply_acrylic(g_hwnd, g_theme.dark, g_theme.dark ? 180 : 210);
    SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);

    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, hook_proc, hi, 0);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    clear_sessions(); clear_monitors();
    if (g_ep) { g_ep->UnregisterControlChangeNotify(&g_vol_cb); g_ep->Release(); }
    if (g_hook) UnhookWindowsHookEx(g_hook);
    timeEndPeriod(1);
    return 0;
}
