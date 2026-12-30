#include "../common/d2d.hpp"
#include "../common/modules.hpp"
#include "../common/themes.hpp"
#include "../common/updater.hpp"
#include <cwctype>
#include <functional>
#include <thread>
#include <atomic>
#include <mutex>

#ifndef CPH_VERSION
#define CPH_VERSION "1.0.0"
#endif

namespace {

static constexpr int DEFAULT_WIN_W = 1180;
static constexpr int DEFAULT_WIN_H = 780;
static constexpr int MIN_WIN_W = 880;
static constexpr int MIN_WIN_H = 600;
static constexpr int SIDEBAR_W = 224;
static constexpr int TOPBAR_H = 62;
static constexpr int PAD_X = 28;
static constexpr UINT WM_THEMES_FETCHED = WM_USER + 91;
static constexpr UINT WM_UPD_CHECK_DONE = WM_USER + 92;
static constexpr UINT WM_UPD_PROGRESS = WM_USER + 93;
static constexpr UINT WM_UPD_INSTALL_DONE = WM_USER + 94;
static constexpr const wchar_t *kRepoIssuesUrl = L"https://github.com/frangcisneros/cplusplushell/issues/new";

static int g_win_w = DEFAULT_WIN_W;
static int g_win_h = DEFAULT_WIN_H;
static bool g_is_max = false;
static int g_preview_tb_mode = 0; // 0=Auto, 1=Oscura, 2=Clara
static bool g_upd_manual_req = false;
static std::wstring g_upd_install_err;

// ---------- Iconic Cumbia Sample Songs for Theme & Studio Previews ----------
struct SampleSong {
    const wchar_t *title;
    const wchar_t *artist;
    const wchar_t *lyric;
    const wchar_t *badge;
    int64_t pos_ms;
    int64_t dur_ms;
    const char *c1; // Dominant album cover color (also drives "Color de portada" live!)
    const char *c2; // Secondary gradient color
};

static const SampleSong kSampleSongs[] = {
    { L"Bailan Rochas y Chetas",     L"Nene Malo",       L"Bailan las rochas y las chetas...",  L"NM",  84000, 192000, "#F43F5E", "#7C3AED" },
    { L"Mi Nena Facebook",           L"Los Nota Lokos",  L"Mi nena Facebook me vuelve loco...", L"NL",  97000, 178000, "#38BDF8", "#2563EB" },
    { L"Duraznito",                  L"Pibes Chorros",   L"Se fue para el baile con amigas...", L"PC",  54000, 185000, "#FB923C", "#DC2626" },
    { L"Hoy Volv\u00ed a Verte",     L"El Retutu",       L"Hoy volv\u00ed a verte y me tembl\u00f3...", L"ER", 108000, 202000, "#34D399", "#059669" },
    { L"Amigos con Derecho",         L"Nene Malo",       L"Somos amigos con derecho a roce...", L"NM",  72000, 169000, "#EC4899", "#9333EA" },
    { L"Sola",                       L"Los Nota Lokos",  L"Ella se queda sola en la pista...",  L"NL",  65000, 198000, "#A78BFA", "#4F46E5" },
    { L"Llegamos los Pibes Chorros", L"Pibes Chorros",   L"Queremos las manos de todos...",     L"PC",  42000, 164000, "#FACC15", "#EA580C" },
    { L"Si No Te Hubieras Ido",      L"El Retutu",       L"No hay nada m\u00e1s dif\u00edcil...", L"ER", 121000, 220000, "#2DD4BF", "#0284C7" },
    { L"Como Me Gusta la Noche",     L"Nene Malo",       L"C\u00f3mo me gusta la noche...",     L"NM",  79000, 181000, "#FB7185", "#BE123C" },
    { L"Es Un Secreto",              L"Los Nota Lokos",  L"Es un secreto de tu mirada...",      L"NL",  91000, 195000, "#60A5FA", "#7C3AED" },
    { L"Andrea",                     L"Pibes Chorros",   L"Andrea vos sos tan linda...",        L"PC",  68000, 175000, "#F59E0B", "#B91C1C" },
    { L"El Que No Hace Palmas",      L"El Retutu",       L"El que no hace palmas se queda...",  L"ER",  58000, 158000, "#22C55E", "#0D9488" },
    { L"Chetos y Cumbieros",         L"Nene Malo",       L"En la esquina suena la cumbia...",   L"NM", 104000, 189000, "#E879F9", "#6D28D9" },
    { L"Noche Loca",                 L"Los Nota Lokos",  L"Esta noche loca no termina...",      L"NL",  87000, 190000, "#06B6D4", "#3B82F6" },
    { L"La Colorada",                L"Pibes Chorros",   L"La colorada me rob\u00f3 el alma...", L"PC",  75000, 172000, "#EF4444", "#991B1B" },
    { L"Mabel",                      L"Pibes Chorros",   L"Mabel no te vayas del barrio...",    L"PC", 112000, 194000, "#F97316", "#A21CAF" },
};
static constexpr int kSampleCount = (int)(sizeof(kSampleSongs) / sizeof(kSampleSongs[0]));

struct Opt { std::string val; const wchar_t *label; };
enum class CtrlKind { Toggle, Choice, IntRange, FloatRange, ColorPreset };

struct SettingItem {
    int sec = 0;
    const wchar_t *title = L"";
    const wchar_t *desc = L"";
    const wchar_t *keywords = L"";
    CtrlKind kind = CtrlKind::Toggle;
    bool affects_theme = false;
    std::function<bool()> get_b;
    std::function<void(bool)> set_b;
    std::function<std::string()> get_s;
    std::function<void(const std::string &)> set_s;
    std::vector<Opt> opts;
    std::function<int()> get_i;
    std::function<void(int)> set_i;
    int imin = 0, imax = 100, istep = 1;
    const wchar_t *unit = L"";
    std::function<float()> get_f;
    std::function<void(float)> set_f;
    float fmin = 0.0f, fmax = 1.0f;
};

struct SectionInfo {
    const wchar_t *name;
    wchar_t glyph;
    const wchar_t *sub;
};

static const SectionInfo kSections[] = {
    { L"Media Pill",        0xE8D6, L"Estudio visual todo-en-uno y galer\u00eda A\u2013Z de temas AudioBand / Plasma" },
    { L"Apariencia",        0xE790, L"Material global, esquinas, tema visual y animaciones de la suite" },
    { L"Volumen & OSD",     0xE995, L"Barra maestra, mixer por app y avisos F8 / teclas Lock" },
    { L"Spotlight",         0xE721, L"Lanzador con tecla Win, carpetas r\u00e1pidas y Everything" },
    { L"Cuotas IA",         0xE9D2, L"OpenCode Go, Antigravity, historial y alertas en bandeja" },
    { L"Taskbar (Tweak)",   0xE7F4, L"Alternativa opcional a Windhawk (Explorer XAML TAP)" },
    { L"Bugs e Ideas",      0xE939, L"Report\u00e1 errores o ideas en GitHub \u00b7 0% rastreo ni datos personales" },
};
static constexpr int kSecCount = (int)(sizeof(kSections) / sizeof(kSections[0]));

struct RowLayout {
    int item_idx = 0;
    float y = 0.0f;
    float h = 64.0f;
    bool is_hdr = false;
    int hdr_sec = 0;
};

struct HitZone {
    RECT rc{};
    std::function<void()> on_click;
    int drag_item = -1; // >=0 for FloatRange slider dragging
    int hover_tag = 0;
};

static ui::D2DEngine g_eng;
static ui::Surface g_surf;
static ui::Theme g_theme;
static HWND g_hwnd = nullptr;
static cfg::Settings g_cfg;
static std::vector<SettingItem> g_items;
static std::vector<RowLayout> g_rows;
static std::vector<int> g_search_themes;
static std::vector<int> g_filtered_themes;
static std::vector<HitZone> g_hits;
static std::vector<themes::ThemePreset> g_themes;
static std::mutex g_comm_mtx;
static std::vector<themes::ThemePreset> g_comm_pending;
static std::atomic<bool> g_comm_fetching{false};
static std::atomic<bool> g_comm_ok{false};

// Navigation & Bento Studio state
static int g_sec = 0;
static int g_media_mode = 0;    // 0=Personalizar (Bento Studio), 1=Temas (A-Z)
static int g_theme_cat = 0;     // 0=Todos, 1=AudioBand, 2=Spotify, 3=Minimal, 4=Plasma, 5=Mios
static int g_order_sel = 2;     // Selected icon slot in button order strip (0..5)
static int g_color_target = 0;  // 0=Global, 1=Textos, 2=Iconos, 3=Activos, 4=Barra, 5=Pista, 6=Caja, 7=Onda, 8=Letras
static uint32_t g_sample_seed = 0;
static int g_studio_song = 0;
static std::wstring g_search;
static bool g_search_focus = false;
static float g_scroll = 0.0f, g_scroll_max = 0.0f;
static ui::Spring g_scroll_vis = ui::Spring::critical(0.0f, 24.0f);
static ui::Spring g_nav_y = ui::Spring::follow((float)(TOPBAR_H + 14));
static int g_hover_sec = -1;
static int g_hover_row = -1;
static int g_hover_btn = 0;
static int g_hover_tag = 0;
static int g_drag_item = -1;
static RECT g_drag_rc{};
static ULONGLONG g_saved_ms = 0;
static bool g_custom_status_msg = false;
static std::wstring g_status_note;
static double g_last_t = 0.0;
static UINT g_frame_ms = 16;

static std::wstring to_lower_w(const std::wstring &s) {
    std::wstring o = s;
    for (auto &c : o) c = (wchar_t)towlower(c);
    return o;
}

static bool is_module_section(int sec) { return sec == 0 || sec == 2 || sec == 3 || sec == 4; }
static bool is_section_enabled(int sec) {
    if (sec == 0) return g_cfg.mod_media_enabled;
    if (sec == 2) return g_cfg.mod_volume_enabled;
    if (sec == 3) return g_cfg.mod_spotlight_enabled;
    if (sec == 4) return g_cfg.mod_cuotas_enabled;
    return true;
}
static void toggle_section_enabled(int sec) {
    if (sec == 0) g_cfg.mod_media_enabled = !g_cfg.mod_media_enabled;
    else if (sec == 2) g_cfg.mod_volume_enabled = !g_cfg.mod_volume_enabled;
    else if (sec == 3) g_cfg.mod_spotlight_enabled = !g_cfg.mod_spotlight_enabled;
    else if (sec == 4) g_cfg.mod_cuotas_enabled = !g_cfg.mod_cuotas_enabled;
}

static bool matches_search(const SettingItem &it, const std::wstring &ql) {
    if (ql.empty()) return true;
    auto has = [&](const wchar_t *s) { return s && to_lower_w(s).find(ql) != std::wstring::npos; };
    return has(it.title) || has(it.desc) || has(it.keywords) || has(kSections[it.sec].name);
}
static bool matches_theme_search(const themes::ThemePreset &t, const std::wstring &ql) {
    if (ql.empty()) return true;
    auto has = [&](const std::wstring &s) { return to_lower_w(s).find(ql) != std::wstring::npos; };
    return has(t.name) || has(t.desc) || has(t.tags) || has(t.author) ||
           to_lower_w(themes::w_from_u8(t.id)).find(ql) != std::wstring::npos;
}

static std::wstring tweaks_exe_path() {
    wchar_t buf[MAX_PATH]{}; GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf); auto sl = p.rfind(L'\\'); if (sl != std::wstring::npos) p.resize(sl);
    return p + L"\\taskbar-tweaks.exe";
}
static bool tweaks_available() { return GetFileAttributesW(tweaks_exe_path().c_str()) != INVALID_FILE_ATTRIBUTES; }

static void show_toast(const std::wstring &msg) {
    g_status_note = msg; g_custom_status_msg = true; g_saved_ms = GetTickCount64();
    if (g_hwnd) SetTimer(g_hwnd, 1, g_frame_ms, nullptr);
}
static void apply_settings_frame() {
    if (!g_hwnd) return;
    if (IsZoomed(g_hwnd)) {
        ui::dark_frame(g_hwnd, g_theme.dark);
        ui::apply_acrylic(g_hwnd, g_theme.dark, cfg::get().acrylic_alpha());
        ui::round_corners(g_hwnd, false);
        SetWindowRgn(g_hwnd, nullptr, TRUE);
    } else {
        ui::apply_window_style(g_hwnd, g_theme.dark, g_win_w, g_win_h);
    }
}

static void save_live(const wchar_t *note = nullptr) {
    g_cfg.clamp(); cfg::save(g_cfg, true); g_theme.refresh();
    apply_settings_frame();
    g_saved_ms = GetTickCount64();
    if (note) { g_status_note = note; g_custom_status_msg = true; }
    else { g_status_note.clear(); g_custom_status_msg = false; }
}
static void mutate_media(const std::function<void()> &fn) {
    fn();
    g_cfg.active_theme = "custom";
    save_live();
}

static void run_taskbar_tweaks(bool revert) {
    if (!tweaks_available()) { show_toast(L"taskbar-tweaks.exe no compilado"); return; }
    std::wstring args = revert ? L"--revert" : L"--apply";
    SHELLEXECUTEINFOW sei{}; sei.cbSize = sizeof(sei); sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpFile = tweaks_exe_path().c_str(); sei.lpParameters = args.c_str(); sei.nShow = SW_HIDE;
    if (ShellExecuteExW(&sei) && sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 4000);
        DWORD code = 1; GetExitCodeProcess(sei.hProcess, &code); CloseHandle(sei.hProcess);
        if (revert) show_toast((code == 0) ? L"Taskbar restaurada" : L"Sin cambios que revertir");
        else show_toast((code == 0) ? L"Tweaks aplicados" : L"Ver docs (requiere Explorer XAML)");
    }
}

static bool copy_text_to_clipboard(const std::wstring &txt) {
    if (!OpenClipboard(g_hwnd)) return false;
    EmptyClipboard();
    size_t bytes = (txt.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hg) {
        void *p = GlobalLock(hg); if (p) { memcpy(p, txt.c_str(), bytes); GlobalUnlock(hg); }
        SetClipboardData(CF_UNICODETEXT, hg);
    }
    CloseClipboard();
    return hg != nullptr;
}

static bool capture_media_pill_to_clipboard() {
    HWND tb = FindWindowW(L"CppMediaPillWnd", L"MediaTaskbarWidget");
    if (!tb || !IsWindowVisible(tb)) return false;
    RECT rc{}; if (!GetWindowRect(tb, &rc)) return false;
    int x = std::max(0, (int)rc.left - 8), y = std::max(0, (int)rc.top - 4);
    int w = (rc.right - rc.left) + 16, h = (rc.bottom - rc.top) + 8;
    if (w <= 0 || h <= 0) return false;
    HDC hdcScreen = GetDC(nullptr), hdcMem = CreateCompatibleDC(hdcScreen);
    HBITMAP hbm = CreateCompatibleBitmap(hdcScreen, w, h);
    HGDIOBJ old = SelectObject(hdcMem, hbm);
    BitBlt(hdcMem, 0, 0, w, h, hdcScreen, x, y, SRCCOPY);
    SelectObject(hdcMem, old); DeleteDC(hdcMem); ReleaseDC(nullptr, hdcScreen);
    bool ok = false;
    if (OpenClipboard(g_hwnd)) { EmptyClipboard(); ok = (SetClipboardData(CF_BITMAP, hbm) != nullptr); CloseClipboard(); }
    if (!ok) DeleteObject(hbm);
    return ok;
}

static std::wstring build_non_personal_tech_info() {
    wchar_t build[32] = L"unknown"; DWORD sz = sizeof(build);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
        L"CurrentBuildNumber", RRF_RT_REG_SZ, nullptr, build, &sz);
    return L"cplusplushell v" + themes::w_from_u8(CPH_VERSION) + L" | Windows Build " + build +
           L" | Tema: " + themes::w_from_u8(g_cfg.active_theme) + L" (" + themes::w_from_u8(g_cfg.material) + L")";
}

static void start_community_sync() {
    if (g_comm_fetching.exchange(true)) return;
    show_toast(L"Actualizando temas de GitHub\u2026");
    std::thread([]() {
        bool ok = false;
        auto fetched = themes::fetch_community_themes(ok);
        { std::lock_guard<std::mutex> lk(g_comm_mtx); g_comm_pending = std::move(fetched); }
        g_comm_ok.store(ok); g_comm_fetching.store(false);
        if (g_hwnd) PostMessageW(g_hwnd, WM_THEMES_FETCHED, 0, 0);
    }).detach();
}

static void start_update_check(bool manual) {
    auto &st = updater::state();
    if (st.checking.exchange(true)) {
        if (manual) show_toast(L"Buscando actualizaciones\u2026");
        return;
    }
    g_upd_manual_req = manual;
    if (manual) show_toast(L"Buscando actualizaciones en GitHub\u2026");
    HWND target = g_hwnd;
    std::thread([target]() {
        auto info = updater::check_latest_sync();
        updater::update_cached(info);
        updater::state().checking.store(false);
        if (target && IsWindow(target)) PostMessageW(target, WM_UPD_CHECK_DONE, 0, 0);
    }).detach();
}

static void start_update_install() {
    auto &st = updater::state();
    auto info = updater::get_cached();
    if (!info.has_update) return;
    if (st.installing.exchange(true)) return;
    st.progress_pct.store(2);
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        st.status_text = L"Preparando descarga\u2026";
    }
    HWND target = g_hwnd;
    std::thread([target, info]() {
        std::wstring err;
        bool ok = updater::download_and_install_sync(info, [target](int pct, const std::wstring &txt) {
            auto &s = updater::state();
            s.progress_pct.store(pct);
            {
                std::lock_guard<std::mutex> lk(s.mtx);
                s.status_text = txt;
            }
            if (target && IsWindow(target)) PostMessageW(target, WM_UPD_PROGRESS, 0, 0);
        }, err);
        if (!ok) {
            auto &s = updater::state();
            s.installing.store(false);
            {
                std::lock_guard<std::mutex> lk(s.mtx);
                g_upd_install_err = err;
            }
        }
        if (target && IsWindow(target)) PostMessageW(target, WM_UPD_INSTALL_DONE, ok ? 1 : 0, 0);
    }).detach();
}

static void save_current_as_user_theme() {
    SYSTEMTIME st{}; GetLocalTime(&st);
    char idbuf[64];
    sprintf_s(idbuf, "mi-preset-%04d%02d%02d-%02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    wchar_t namebuf[64];
    swprintf_s(namebuf, L"Mi preset (%02d:%02d)", st.wHour, st.wMinute);
    std::wstring tags;
    if (g_cfg.media_tb_show_controls) tags += L"Controles";
    if (g_cfg.media_tb_show_progress) tags += (tags.empty() ? L"Barra" : L" \u00b7 Barra");
    if (g_cfg.media_show_wave)        tags += (tags.empty() ? L"FFT" : L" \u00b7 FFT");
    if (g_cfg.media_lyrics_mode == "left") tags += (tags.empty() ? L"Letras" : L" \u00b7 Letras");
    if (tags.empty()) tags = L"Personalizado";
    auto preset = themes::from_settings(g_cfg, idbuf, namebuf, L"Vos",
        L"Guardado desde tu estudio visual de Media Pill", tags);
    if (themes::save_user_theme(preset)) {
        g_cfg.active_theme = preset.id;
        cfg::save(g_cfg, false);
        g_themes = themes::load_all_themes();
        show_toast(L"Preset guardado en M\u00edos");
    } else {
        show_toast(L"No se pudo guardar el preset");
    }
}

static std::string normalized_order(const std::string &raw) {
    std::string out; bool seen[256] = {};
    for (char c : raw) {
        char u = (char)toupper((unsigned char)c);
        if ((u == 'S' || u == 'P' || u == 'K' || u == 'N' || u == 'R' || u == 'L') && !seen[(unsigned char)u]) {
            seen[(unsigned char)u] = true; out.push_back(u);
        }
    }
    for (char u : std::string("SPKNRL")) {
        if (!seen[(unsigned char)u]) { seen[(unsigned char)u] = true; out.push_back(u); }
    }
    return out;
}

static bool is_btn_code_enabled_cfg(const cfg::Settings &c, char u) {
    if (u == 'S') return c.media_tb_btn_shuffle;
    if (u == 'P') return c.media_tb_btn_prev;
    if (u == 'K') return c.media_tb_btn_play;
    if (u == 'N') return c.media_tb_btn_next;
    if (u == 'R') return c.media_tb_btn_repeat;
    if (u == 'L') return c.media_tb_btn_like;
    return false;
}
static void toggle_btn_code(char u) {
    if (u == 'S') g_cfg.media_tb_btn_shuffle = !g_cfg.media_tb_btn_shuffle;
    else if (u == 'P') g_cfg.media_tb_btn_prev = !g_cfg.media_tb_btn_prev;
    else if (u == 'K') g_cfg.media_tb_btn_play = !g_cfg.media_tb_btn_play;
    else if (u == 'N') g_cfg.media_tb_btn_next = !g_cfg.media_tb_btn_next;
    else if (u == 'R') g_cfg.media_tb_btn_repeat = !g_cfg.media_tb_btn_repeat;
    else if (u == 'L') g_cfg.media_tb_btn_like = !g_cfg.media_tb_btn_like;
}
static int code_to_icon_kind(char u) {
    if (u == 'S') return 1; if (u == 'P') return 2; if (u == 'K') return 3;
    if (u == 'N') return 4; if (u == 'R') return 5; if (u == 'L') return 6;
    return 3;
}
static const wchar_t *code_to_name(char u) {
    if (u == 'S') return L"Shuffle"; if (u == 'P') return L"Anterior"; if (u == 'K') return L"Play";
    if (u == 'N') return L"Siguiente";  if (u == 'R') return L"Repetir"; if (u == 'L') return L"Me gusta";
    return L"";
}
static std::wstring fmt_time_s(int64_t ms) {
    int64_t sec = std::max<int64_t>(0, ms / 1000);
    wchar_t b[32]; swprintf_s(b, L"%lld:%02lld", sec / 60, sec % 60); return b;
}

static const SampleSong &sample_for_index(int idx) {
    uint32_t h = ((uint32_t)(idx + 1) * 2654435761u) ^ g_sample_seed;
    return kSampleSongs[h % (uint32_t)kSampleCount];
}

// ---------- Full-Fidelity Pill Renderer (used for Studio Hero, Theme Grid A-Z, and Search Results!) ----------
static void draw_full_pill_preview(const cfg::Settings &sc, const SampleSong &song,
                                   float x, float y, float w, float h, float scale_fit, bool dimmed,
                                   int tb_override = 0) {
    bool tb_dark = (tb_override == 1) ? true :
                   ((tb_override == 2) ? false :
                   ((sc.theme_mode == "light") ? false : (sc.theme_mode == "dark" ? true : g_theme.taskbar_dark)));
    float pfg = tb_dark ? 1.0f : 0.08f;
    float psec = tb_dark ? 0.64f : 0.56f;

    // Sample album cover dominant color & Windows accent color
    float alb_r = 0.22f, alb_g = 0.74f, alb_b = 0.97f;
    float alb2_r = 0.45f, alb2_g = 0.25f, alb2_b = 0.85f;
    cfg::Settings::parse_hex_color(song.c1, alb_r, alb_g, alb_b);
    cfg::Settings::parse_hex_color(song.c2, alb2_r, alb2_g, alb2_b);
    float alb_ac_r = alb_r, alb_ac_g = alb_g, alb_ac_b = alb_b;
    ui::ensure_accent_contrast(tb_dark, alb_ac_r, alb_ac_g, alb_ac_b);

    float win_r = g_theme.win_ar, win_g = g_theme.win_ag, win_b = g_theme.win_ab;
    ui::ensure_accent_contrast(tb_dark, win_r, win_g, win_b);

    // Resolve global accent for this config
    float ac_r = alb_ac_r, ac_g = alb_ac_g, ac_b = alb_ac_b;
    if (sc.accent_mode == "windows") { ac_r = win_r; ac_g = win_g; ac_b = win_b; }
    else if (sc.accent_mode == "custom") {
        if (cfg::Settings::parse_hex_color(sc.accent_hex, ac_r, ac_g, ac_b))
            ui::ensure_accent_contrast(tb_dark, ac_r, ac_g, ac_b);
    }

    auto resolve_col = [&](const std::string &mode, const std::string &hex,
                           float def_r, float def_g, float def_b,
                           float &or_, float &og, float &ob) {
        if (mode == "global" || mode == "accent") { or_ = ac_r; og = ac_g; ob = ac_b; return; }
        if (mode == "album") { or_ = alb_ac_r; og = alb_ac_g; ob = alb_ac_b; return; }
        if (mode == "windows") { or_ = win_r; og = win_g; ob = win_b; return; }
        if (mode == "custom" && cfg::Settings::parse_hex_color(hex, or_, og, ob)) return;
        or_ = def_r; og = def_g; ob = def_b;
    };

    float txt_r, txt_g, txt_b;
    resolve_col(sc.media_tb_text_color_mode, sc.media_tb_text_color_hex, pfg, pfg, pfg, txt_r, txt_g, txt_b);
    float ic_r, ic_g, ic_b;
    resolve_col(sc.media_tb_icon_color_mode, sc.media_tb_icon_color_hex, pfg, pfg, pfg, ic_r, ic_g, ic_b);

    float act_r, act_g, act_b;
    if (sc.media_tb_active_color_mode == "global" && !sc.media_tb_active_color_hex.empty())
        cfg::Settings::parse_hex_color(sc.media_tb_active_color_hex, act_r, act_g, act_b);
    else resolve_col(sc.media_tb_active_color_mode, sc.media_tb_active_color_hex, ac_r, ac_g, ac_b, act_r, act_g, act_b);

    float pfg_r, pfg_g, pfg_b;
    if (sc.media_tb_prog_fg_mode == "global" && !sc.media_tb_prog_fg_hex.empty())
        cfg::Settings::parse_hex_color(sc.media_tb_prog_fg_hex, pfg_r, pfg_g, pfg_b);
    else resolve_col(sc.media_tb_prog_fg_mode, sc.media_tb_prog_fg_hex, ac_r, ac_g, ac_b, pfg_r, pfg_g, pfg_b);

    float pbg_r = pfg, pbg_g = pfg, pbg_b = pfg, pbg_a = tb_dark ? 0.22f : 0.18f;
    if (sc.media_tb_prog_bg_mode == "auto" && !sc.media_tb_prog_bg_hex.empty()) {
        if (cfg::Settings::parse_hex_color(sc.media_tb_prog_bg_hex, pbg_r, pbg_g, pbg_b)) pbg_a = 0.88f;
    } else if (sc.media_tb_prog_bg_mode != "auto") {
        resolve_col(sc.media_tb_prog_bg_mode, sc.media_tb_prog_bg_hex, pfg, pfg, pfg, pbg_r, pbg_g, pbg_b);
        pbg_a = (sc.media_tb_prog_bg_mode == "custom") ? 0.88f : 0.28f;
    }

    float wav_r, wav_g, wav_b;
    resolve_col(sc.media_tb_wave_color_mode, sc.media_tb_wave_color_hex, ac_r, ac_g, ac_b, wav_r, wav_g, wav_b);
    float lyr_r, lyr_g, lyr_b;
    resolve_col(sc.media_tb_lyrics_color_mode, sc.media_tb_lyrics_color_hex, ac_r, ac_g, ac_b, lyr_r, lyr_g, lyr_b);

    // Measure natural pill geometry (identical to media-pill!)
    std::vector<int> btns;
    if (sc.media_tb_show_controls) {
        for (char c : normalized_order(sc.media_tb_btn_order))
            if (is_btn_code_enabled_cfg(sc, c)) btns.push_back(code_to_icon_kind(c));
    }
    float tb_h = (float)std::clamp(sc.media_tb_height, 28, 46);
    float pad_x = (float)std::clamp(sc.media_tb_padding_x, 2, 18);
    float gap = (float)std::clamp(sc.media_tb_section_gap, 4, 20);
    float cov_sz = std::min((float)std::clamp(sc.media_tb_cover_size, 18, 40), tb_h - 4.0f);
    float btn_w = (float)std::clamp(sc.media_tb_btn_box_w, 16, 36);
    float btn_gap = (float)std::clamp(sc.media_tb_btn_gap, 0, 12);
    float btns_w = btns.empty() ? 0.0f : ((float)btns.size() * btn_w + (float)(btns.size() - 1) * btn_gap);
    float time_sz = (float)std::clamp(sc.media_tb_time_size, 8, 15);
    float tcol_w = std::clamp(time_sz * 3.15f, 26.0f, 44.0f);
    float bar_w = (float)std::clamp(sc.media_tb_progress_width, 44, 280);
    bool top_bar = (sc.media_tb_progress_style == "top");
    bool edge_bar = top_bar || (sc.media_tb_progress_style == "bottom");
    bool stacked_inv = (sc.media_tb_progress_style == "stacked-inv");
    bool stacked = stacked_inv || (sc.media_tb_progress_style == "stacked");

    float prog_w = 0.0f, deck_w = 0.0f;
    if (edge_bar) {
        prog_w = sc.media_tb_show_time ? (tcol_w * 2.15f) : 0.0f;
        deck_w = btns_w + (btns_w > 0 && prog_w > 0 ? 8.0f : 0.0f) + prog_w;
    } else {
        if (sc.media_tb_show_progress && sc.media_tb_show_time) prog_w = tcol_w + 5.0f + bar_w + 5.0f + tcol_w;
        else if (sc.media_tb_show_progress) prog_w = bar_w;
        else if (sc.media_tb_show_time) prog_w = tcol_w * 2.15f;
        deck_w = stacked ? std::max(btns_w, prog_w) : (btns_w + (btns_w > 0 && prog_w > 0 ? 10.0f : 0.0f) + prog_w);
    }

    bool show_lyr = (sc.media_lyrics_mode == "left");
    float lyr_w = show_lyr ? std::min(120.0f, (float)sc.media_lyrics_width) : 0.0f;
    float tsz = (float)std::clamp(sc.media_tb_title_size, 9, 18);
    float asz = (float)std::clamp(sc.media_tb_artist_size, 8, 16);
    std::wstring title = song.title, artist = song.artist;
    float title_w = 0.0f;
    if (sc.media_tb_show_title) {
        float mw = g_surf.measure(title, tsz, 500);
        if (sc.media_tb_show_artist) mw = std::max(mw, g_surf.measure(artist, asz, 400));
        title_w = std::clamp(mw + 2.0f, 52.0f, std::min((float)sc.media_title_max_w, 185.0f));
    }
    bool wave_behind = sc.media_show_wave && (sc.media_wave_pos == "behind");
    bool wave_left = sc.media_show_wave && (sc.media_wave_pos == "left");
    bool wave_right = sc.media_show_wave && !wave_behind && !wave_left;
    float wave_w = (wave_left || wave_right) ? (float)std::clamp(sc.media_wave_width, 32, 120) : 0.0f;

    float nat_w = pad_x * 2.0f;
    bool prev_el = false;
    auto add_el = [&](float ew) { if (ew <= 0.0f) return; if (prev_el) nat_w += gap; nat_w += ew; prev_el = true; };
    add_el(lyr_w);
    if (wave_left) add_el(wave_w);
    if (sc.media_tb_show_cover) add_el(cov_sz);
    add_el(title_w);
    add_el(deck_w);
    if (wave_right) add_el(wave_w);
    if (nat_w < 54.0f) nat_w = 54.0f;

    // Auto-scale cleanly to fit inside the preview box without ever clipping!
    float sc_x = (w - 14.0f) / nat_w;
    float sc_y = (h - 8.0f) / tb_h;
    float s = std::min({ scale_fit, sc_x, sc_y });
    s = std::clamp(s, 0.42f, 1.0f);

    // Backdrop taskbar strip
    if (tb_dark) g_surf.fill_round(x, y, w, h, 6.0f, 0.06f, 0.07f, 0.09f, 1.0f);
    else         g_surf.fill_round(x, y, w, h, 6.0f, 0.91f, 0.92f, 0.95f, 1.0f);

    float draw_w = nat_w * s, draw_h = tb_h * s;
    float ox = x + (w - draw_w) * 0.5f;
    float oy = y + (h - draw_h) * 0.5f;

    D2D1_MATRIX_3X2_F prev_xf;
    g_surf.rt->GetTransform(&prev_xf);
    g_surf.rt->PushAxisAlignedClip(D2D1::RectF(x + 2.0f, y + 2.0f, x + w - 2.0f, y + h - 2.0f), D2D1_ANTIALIAS_MODE_ALIASED);
    g_surf.rt->SetTransform(D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(ox, oy) * prev_xf);

    // Pill box background
    float pill_rad = sc.item_radius();
    if (sc.media_tb_bg_mode == "pill") {
        if (tb_dark) g_surf.fill_round(0, 0, nat_w, tb_h, pill_rad, 0x18/255.f, 0x19/255.f, 0x1E/255.f, sc.media_tb_bg_opacity);
        else         g_surf.fill_round(0, 0, nat_w, tb_h, pill_rad, 1.0f, 1.0f, 1.0f, sc.media_tb_bg_opacity);
    } else if (sc.media_tb_bg_mode == "album") {
        g_surf.fill_round(0, 0, nat_w, tb_h, pill_rad, alb_ac_r * 0.45f, alb_ac_g * 0.45f, alb_ac_b * 0.45f, sc.media_tb_bg_opacity);
    } else if (sc.media_tb_bg_mode == "windows") {
        g_surf.fill_round(0, 0, nat_w, tb_h, pill_rad, win_r * 0.45f, win_g * 0.45f, win_b * 0.45f, sc.media_tb_bg_opacity);
    } else if (sc.media_tb_bg_mode == "custom") {
        float br = 0.12f, bg = 0.12f, bb = 0.14f;
        cfg::Settings::parse_hex_color(sc.media_tb_bg_hex, br, bg, bb);
        g_surf.fill_round(0, 0, nat_w, tb_h, pill_rad, br, bg, bb, sc.media_tb_bg_opacity);
    } else {
        g_surf.fill_round(0, 0, nat_w, tb_h, pill_rad, pfg, pfg, pfg, tb_dark ? 0.045f : 0.035f);
    }
    if (sc.media_tb_border) {
        g_surf.stroke_round(0.5f, 0.5f, nat_w - 1.0f, tb_h - 1.0f, pill_rad, 1.0f, pfg, pfg, pfg, tb_dark ? 0.18f : 0.15f);
    }

    static const float s_demo_v[16] = { 0.45f, 0.82f, 0.94f, 0.68f, 0.88f, 0.56f, 0.76f, 0.98f, 0.64f, 0.72f, 0.50f, 0.84f, 0.60f, 0.44f, 0.36f, 0.28f };
    static const float s_demo_p[16] = { 0.62f, 0.94f, 1.00f, 0.84f, 0.96f, 0.74f, 0.90f, 1.00f, 0.80f, 0.88f, 0.68f, 0.94f, 0.76f, 0.60f, 0.52f, 0.42f };

    if (wave_behind) {
        g_surf.draw_visualizer(sc.media_wave_style, s_demo_v, s_demo_p, 16, sc.media_wave_bands,
            4.0f, 2.0f, std::max(20.0f, nat_w - 8.0f), tb_h - 4.0f,
            (float)sc.media_wave_bar_w, sc.media_wave_peaks, wav_r, wav_g, wav_b, 0.34f);
    }

    float cx = pad_x; bool placed = false;
    auto step_x = [&](float ew) { if (placed) cx += gap; float r = cx; cx += ew; placed = true; return r; };

    if (show_lyr) {
        float lx = step_x(lyr_w);
        std::wstring dl = sc.media_lyrics_icon ? (L"\u266A " + std::wstring(song.lyric)) : std::wstring(song.lyric);
        g_surf.text_wrap(dl, lx, 0.0f, lyr_w, tb_h, 10.8f, 500, 2, 13.0f, lyr_r, lyr_g, lyr_b, 0.96f);
    }
    if (wave_left) {
        float wx = step_x(wave_w);
        g_surf.draw_visualizer(sc.media_wave_style, s_demo_v, s_demo_p, 16, sc.media_wave_bands,
            wx, 2.0f, wave_w, tb_h - 4.0f, (float)sc.media_wave_bar_w, sc.media_wave_peaks, wav_r, wav_g, wav_b, 0.95f);
    }

    auto draw_cov = [&](float x0) {
        float cy_c = (tb_h - cov_sz) * 0.5f + (edge_bar && sc.media_tb_show_progress ? (top_bar ? 1.5f : -1.5f) : 0.0f);
        float rad = std::min((float)sc.media_tb_cover_radius, cov_sz * 0.5f);
        g_surf.fill_round_grad_v(x0, cy_c, cov_sz, cov_sz, rad, alb_r, alb_g, alb_b, 0.98f, alb2_r, alb2_g, alb2_b, 0.98f);
        g_surf.text(song.badge, x0, cy_c, cov_sz, cov_sz, std::max(8.5f, cov_sz * 0.34f), 800, 1, 1.0f, 1.0f, 1.0f, 0.95f);
        if (sc.media_tb_cover_border) {
            g_surf.stroke_round(x0 + 0.5f, cy_c + 0.5f, cov_sz - 1.0f, cov_sz - 1.0f, rad, 1.0f, 1.0f, 1.0f, 1.0f, 0.22f);
        }
    };

    if (sc.media_tb_show_cover && sc.media_tb_cover_pos != "center" && sc.media_tb_cover_pos != "right")
        draw_cov(step_x(cov_sz));

    if (sc.media_tb_show_title) {
        float tx = step_x(title_w);
        float ys = (edge_bar && sc.media_tb_show_progress) ? (top_bar ? 1.5f : -1.5f) : 0.0f;
        if (sc.media_tb_show_artist) {
            float l1 = tsz + 4.0f, l2 = asz + 4.0f, bh = l1 + l2 - 2.0f;
            float y0 = (tb_h - bh) * 0.5f + ys;
            g_surf.text(title, tx, y0, title_w, l1, tsz, 500, 0, txt_r, txt_g, txt_b, 0.96f);
            g_surf.text(artist, tx, y0 + l1 - 2.0f, title_w, l2, asz, 400, 0, txt_r, txt_g, txt_b, psec);
        } else {
            g_surf.text(title, tx, ys, title_w, tb_h, tsz, 500, 0, txt_r, txt_g, txt_b, 0.96f);
        }
    }

    if (sc.media_tb_show_cover && sc.media_tb_cover_pos == "center")
        draw_cov(step_x(cov_sz));

    float ratio = song.dur_ms > 0 ? std::clamp((float)song.pos_ms / (float)song.dur_ms, 0.0f, 1.0f) : 0.48f;
    float bar_h = (float)std::clamp(sc.media_tb_progress_h, 1, 10);
    float icon_sz = (float)std::clamp(sc.media_tb_icon_size, 8, 20);

    if (deck_w > 0.0f) {
        float dx = step_x(deck_w);
        auto draw_btns = [&](float bx0, float cy, float bh) {
            float bx = bx0;
            for (int bid : btns) {
                if (bid == 3 && sc.media_tb_icon_style == "fluent")
                    g_surf.fill_round(bx, cy - bh * 0.5f, btn_w, bh, 5.0f, pfg, pfg, pfg, tb_dark ? 0.08f : 0.05f);
                float r = ic_r, g = ic_g, b = ic_b, a = 0.92f;
                bool lk = (bid == 6);
                if (bid == 1) { r = act_r; g = act_g; b = act_b; a = 1.0f; }
                else if (lk) {
                    if (sc.media_tb_active_color_mode != "global" || !sc.media_tb_active_color_hex.empty()) { r = act_r; g = act_g; b = act_b; }
                    else { r = 0.96f; g = 0.28f; b = 0.42f; }
                }
                g_surf.draw_media_icon(bid, sc.media_tb_icon_style, bx + btn_w * 0.5f, cy, icon_sz,
                                       r, g, b, a, true, 0, lk, act_r, act_g, act_b, tb_dark);
                bx += btn_w + btn_gap;
            }
        };
        auto draw_prog = [&](float px0, float cy, float pw) {
            float rad = bar_h * 0.5f;
            if (sc.media_tb_show_progress && sc.media_tb_show_time) {
                g_surf.text_tabular(fmt_time_s(song.pos_ms), px0, cy - time_sz * 0.7f, tcol_w, time_sz * 1.4f, time_sz, 500, 2, txt_r, txt_g, txt_b, 0.86f);
                float sx = px0 + tcol_w + 5.0f, sw = std::max(30.0f, pw - (tcol_w * 2.0f + 10.0f));
                g_surf.fill_round(sx, cy - bar_h * 0.5f, sw, bar_h, rad, pbg_r, pbg_g, pbg_b, pbg_a);
                g_surf.fill_round(sx, cy - bar_h * 0.5f, sw * ratio, bar_h, rad, pfg_r, pfg_g, pfg_b, 0.98f);
                if (sc.media_tb_progress_thumb) g_surf.fill_circle(sx + sw * ratio, cy, std::max(3.0f, bar_h * 0.7f), pfg_r, pfg_g, pfg_b, 1.0f);
                g_surf.text_tabular(fmt_time_s(song.dur_ms), sx + sw + 5.0f, cy - time_sz * 0.7f, tcol_w, time_sz * 1.4f, time_sz, 500, 0, txt_r, txt_g, txt_b, 0.78f);
            } else if (sc.media_tb_show_progress) {
                g_surf.fill_round(px0, cy - bar_h * 0.5f, pw, bar_h, rad, pbg_r, pbg_g, pbg_b, pbg_a);
                g_surf.fill_round(px0, cy - bar_h * 0.5f, pw * ratio, bar_h, rad, pfg_r, pfg_g, pfg_b, 0.98f);
                if (sc.media_tb_progress_thumb) g_surf.fill_circle(px0 + pw * ratio, cy, std::max(3.0f, bar_h * 0.7f), pfg_r, pfg_g, pfg_b, 1.0f);
            } else if (sc.media_tb_show_time) {
                std::wstring lbl = fmt_time_s(song.pos_ms) + L" / " + fmt_time_s(song.dur_ms);
                g_surf.text_tabular(lbl, px0, cy - time_sz * 0.7f, pw, time_sz * 1.4f, time_sz, 500, 1, txt_r, txt_g, txt_b, 0.84f);
            }
        };

        if (edge_bar) {
            float cy = tb_h * 0.5f + (sc.media_tb_show_progress ? (top_bar ? 1.5f : -1.5f) : 0.0f);
            float xx = dx;
            if (!btns.empty()) { draw_btns(xx, cy, std::min(22.0f, tb_h - 8.0f)); xx += btns_w + 8.0f; }
            if (sc.media_tb_show_time) {
                std::wstring lbl = fmt_time_s(song.pos_ms) + L" / " + fmt_time_s(song.dur_ms);
                g_surf.text_tabular(lbl, xx, cy - time_sz * 0.7f, prog_w, time_sz * 1.4f, time_sz, 500, 1, txt_r, txt_g, txt_b, 0.80f);
            }
        } else if (stacked) {
            if (!btns.empty() && prog_w > 0.0f) {
                float ty = tb_h * 0.30f, by = tb_h * 0.75f;
                float bx0 = dx + (deck_w - btns_w) * 0.5f, px0 = dx + (deck_w - prog_w) * 0.5f;
                if (stacked_inv) { draw_prog(px0, ty, prog_w); draw_btns(bx0, by, std::max(16.0f, tb_h * 0.44f)); }
                else             { draw_btns(bx0, ty, std::max(16.0f, tb_h * 0.44f)); draw_prog(px0, by, prog_w); }
            } else if (!btns.empty()) draw_btns(dx + (deck_w - btns_w) * 0.5f, tb_h * 0.5f, std::min(26.0f, tb_h - 6.0f));
            else if (prog_w > 0.0f) draw_prog(dx + (deck_w - prog_w) * 0.5f, tb_h * 0.5f, prog_w);
        } else {
            float xx = dx;
            if (!btns.empty()) { draw_btns(xx, tb_h * 0.5f, std::min(24.0f, tb_h - 6.0f)); xx += btns_w + 10.0f; }
            if (prog_w > 0.0f) draw_prog(xx, tb_h * 0.5f, prog_w);
        }
    }

    if (sc.media_tb_show_cover && sc.media_tb_cover_pos == "right")
        draw_cov(step_x(cov_sz));

    if (wave_right) {
        float wx = step_x(wave_w);
        g_surf.draw_visualizer(sc.media_wave_style, s_demo_v, s_demo_p, 16, sc.media_wave_bands,
            wx, 2.0f, wave_w, tb_h - 4.0f, (float)sc.media_wave_bar_w, sc.media_wave_peaks, wav_r, wav_g, wav_b, 0.95f);
    }

    if (edge_bar && sc.media_tb_show_progress) {
        float by = top_bar ? 1.5f : (tb_h - bar_h - 1.5f);
        g_surf.fill_round(pad_x, by, nat_w - pad_x * 2.0f, bar_h, bar_h * 0.5f, pbg_r, pbg_g, pbg_b, pbg_a);
        g_surf.fill_round(pad_x, by, (nat_w - pad_x * 2.0f) * ratio, bar_h, bar_h * 0.5f, pfg_r, pfg_g, pfg_b, 0.98f);
    }

    g_surf.rt->SetTransform(prev_xf);
    g_surf.rt->PopAxisAlignedClip();
    if (dimmed) g_surf.fill_round(x, y, w, h, 6.0f, 0.08f, 0.08f, 0.10f, 0.52f);
}

static void init_items() {
    g_items.clear();
    auto add_b = [&](int sec, const wchar_t *t, const wchar_t *d, const wchar_t *kw, bool cfg::Settings::*ptr, bool themed = false) {
        SettingItem it;
        it.sec = sec; it.title = t; it.desc = d; it.keywords = kw; it.kind = CtrlKind::Toggle; it.affects_theme = themed;
        it.get_b = [ptr]() { return g_cfg.*ptr; };
        it.set_b = [ptr, themed](bool v) { g_cfg.*ptr = v; if (themed) g_cfg.active_theme = "custom"; save_live(); };
        g_items.push_back(std::move(it));
    };
    auto add_s = [&](int sec, const wchar_t *t, const wchar_t *d, const wchar_t *kw, std::string cfg::Settings::*ptr, std::vector<Opt> opts, bool themed = false) {
        SettingItem it;
        it.sec = sec; it.title = t; it.desc = d; it.keywords = kw; it.kind = CtrlKind::Choice; it.affects_theme = themed;
        it.opts = std::move(opts);
        it.get_s = [ptr]() { return g_cfg.*ptr; };
        it.set_s = [ptr, themed](const std::string &v) { g_cfg.*ptr = v; if (themed) g_cfg.active_theme = "custom"; save_live(); };
        g_items.push_back(std::move(it));
    };
    auto add_i = [&](int sec, const wchar_t *t, const wchar_t *d, const wchar_t *kw, int cfg::Settings::*ptr, int mn, int mx, int step, const wchar_t *unit, bool themed = false) {
        SettingItem it;
        it.sec = sec; it.title = t; it.desc = d; it.keywords = kw; it.kind = CtrlKind::IntRange; it.affects_theme = themed;
        it.imin = mn; it.imax = mx; it.istep = step; it.unit = unit;
        it.get_i = [ptr]() { return g_cfg.*ptr; };
        it.set_i = [ptr, themed](int v) { g_cfg.*ptr = v; if (themed) g_cfg.active_theme = "custom"; save_live(); };
        g_items.push_back(std::move(it));
    };
    auto add_f = [&](int sec, const wchar_t *t, const wchar_t *d, const wchar_t *kw, float cfg::Settings::*ptr, float mn, float mx, bool themed = false) {
        SettingItem it;
        it.sec = sec; it.title = t; it.desc = d; it.keywords = kw; it.kind = CtrlKind::FloatRange; it.affects_theme = themed;
        it.fmin = mn; it.fmax = mx;
        it.get_f = [ptr]() { return g_cfg.*ptr; };
        it.set_f = [ptr, themed](float v) { g_cfg.*ptr = v; if (themed) g_cfg.active_theme = "custom"; save_live(); };
        g_items.push_back(std::move(it));
    };
    auto add_col = [&](int sec, const wchar_t *t, const wchar_t *d, const wchar_t *kw,
                       std::string cfg::Settings::*ptr, std::vector<Opt> opts,
                       std::string cfg::Settings::*mode_ptr = nullptr, const char *mode_val = nullptr) {
        SettingItem it;
        it.sec = sec; it.title = t; it.desc = d; it.keywords = kw; it.kind = CtrlKind::ColorPreset; it.affects_theme = true;
        it.opts = std::move(opts);
        it.get_s = [ptr]() { return g_cfg.*ptr; };
        it.set_s = [ptr, mode_ptr, mode_val](const std::string &v) {
            g_cfg.*ptr = v;
            if (mode_ptr && mode_val && !v.empty()) g_cfg.*mode_ptr = mode_val;
            g_cfg.active_theme = "custom";
            save_live();
        };
        g_items.push_back(std::move(it));
    };

    // Sec 1: Apariencia global
    add_b(1, L"Buscar actualizaciones autom\u00e1ticamente", L"Avisa cuando sale una nueva versi\u00f3n en GitHub Releases y permite actualizar en 1 clic (0% telemetr\u00eda)", L"updates actualizar version github",
        &cfg::Settings::auto_check_updates);
    add_s(1, L"Material de superficie", L"Superficie s\u00f3lida n\u00edtida o acr\u00edlico transl\u00facido", L"material obsidian glass acrylic",
        &cfg::Settings::material, { {"obsidian-flat", L"Obsidian"}, {"smooth-glass", L"Glass"}, {"liquid-glass", L"Liquid"}, {"acrylic-frost", L"Frost"} }, true);
    add_f(1, L"Opacidad de cristal", L"Solo aplica en modos Glass / Liquid / Frost", L"opacity opacidad transparencia",
        &cfg::Settings::opacity, 0.45f, 1.0f, true);
    add_s(1, L"Esquinas redondeadas", L"8 px coincide 1:1 con Windows 11 nativo", L"corners esquinas bordes radio",
        &cfg::Settings::corners, { {"sharp-4", L"4 px"}, {"win11-8", L"8 px"}, {"smooth-16", L"16 px"}, {"pill-20", L"20 px"} }, true);
    add_s(1, L"Tema visual", L"Seguir sistema o forzar oscuro/claro", L"theme tema dark light oscuro claro",
        &cfg::Settings::theme_mode, { {"system", L"Sistema"}, {"dark", L"Oscuro"}, {"light", L"Claro"} }, true);
    add_s(1, L"Color de acento global", L"Por defecto desde la portada, acento de Windows o color fijo", L"accent acento color caratula windows",
        &cfg::Settings::accent_mode, { {"album-shared", L"Portada"}, {"windows", L"Windows"}, {"custom", L"Fijo"} }, true);
    add_col(1, L"Color de acento fijo", L"Usado cuando el acento global est\u00e1 en modo Fijo", L"color hex preset custom spotify",
        &cfg::Settings::accent_hex,
        { {"#38BDF8", L"Sky"}, {"#1DB954", L"Spotify"}, {"#1E90FF", L"Azul"}, {"#A78BFA", L"Violet"}, {"#F43F5E", L"Rose"}, {"#FFFFFF", L"Mono"} },
        &cfg::Settings::accent_mode, "custom");
    add_s(1, L"Velocidad de animaci\u00f3n", L"Curvas y resortes compartidos por toda la suite", L"motion animacion spring",
        &cfg::Settings::motion, { {"snappy", L"R\u00e1pida"}, {"smooth-playful", L"Smooth"}, {"smooth-calm", L"Calma"} }, true);

    // Sec 2: Volumen & OSD
    add_s(2, L"Estilo barra maestra", L"Dise\u00f1o visual del control de volumen", L"volume volumen style",
        &cfg::Settings::vol_style, { {"block-meter", L"Liquid"}, {"smooth-pill", L"Pill"}, {"fluent-refined", L"Slider"}, {"minimal-line", L"Line"} }, true);
    add_i(2, L"Paso por pulsaci\u00f3n", L"Porcentaje que sube o baja cada toque", L"step paso volumen",
        &cfg::Settings::vol_step, 1, 10, 1, L"%");
    add_b(2, L"Sonido al ajustar volumen", L"Beep suave de feedback (desactivado por defecto)", L"chime sonido beep",
        &cfg::Settings::vol_chime);
    add_i(2, L"Auto-ocultar volumen", L"Milisegundos antes de cerrar la barra", L"hide timeout volumen",
        &cfg::Settings::vol_auto_hide_ms, 800, 5000, 200, L" ms");
    add_b(2, L"OSD cambio de salida (F8)", L"Aviso al cambiar entre auriculares y parlantes", L"f8 soundswitch osd salida",
        &cfg::Settings::osd_output_device);
    add_s(2, L"Etiqueta de salida", L"Texto corto o nombre completo del dispositivo", L"label etiqueta salida",
        &cfg::Settings::osd_label_mode, { {"short", L"Corta"}, {"full", L"Completa"} });
    add_b(2, L"OSD Caps Lock", L"Muestra candado al activar/desactivar may\u00fasculas", L"caps lock osd", &cfg::Settings::osd_caps_lock);
    add_b(2, L"OSD Num Lock", L"Aviso de teclado num\u00e9rico", L"num lock osd", &cfg::Settings::osd_num_lock);
    add_b(2, L"OSD Scroll Lock", L"Aviso de desplazamiento", L"scroll lock osd", &cfg::Settings::osd_scroll_lock);
    add_i(2, L"Duraci\u00f3n del aviso OSD", L"Tiempo visible de los toasts F8 / Lock", L"duration osd toast",
        &cfg::Settings::osd_duration_ms, 700, 3500, 150, L" ms");

    // Sec 3: Spotlight
    add_s(3, L"Estilo de Spotlight", L"Acabado visual del lanzador", L"spotlight style estilo",
        &cfg::Settings::spot_style, { {"smooth-glass", L"Smooth"}, {"raycast-clean", L"Clean"}, {"apple-airy", L"Airy"} }, true);
    add_b(3, L"Abrir con tecla Win", L"Toque solo en Windows abre Spotlight", L"win key tecla abrir", &cfg::Settings::spot_win_key);
    add_b(3, L"B\u00fasqueda Everything IPC", L"Archivos instant\u00e1neos en hilo as\u00edncrono", L"everything files archivos", &cfg::Settings::spot_everything);
    add_i(3, L"M\u00e1x. archivos Everything", L"Cantidad m\u00e1xima de resultados de archivo", L"max results everything", &cfg::Settings::spot_everything_max, 3, 12, 1, L"");
    add_b(3, L"Calculadora inline", L"Eval\u00faa expresiones (+ - * / ^) y copia con Enter", L"calc calculadora", &cfg::Settings::spot_calc);
    add_b(3, L"Carpeta: Downloads", L"Acceso r\u00e1pido a Descargas", L"downloads descargas carpeta", &cfg::Settings::spot_folders_downloads);
    add_b(3, L"Carpeta: Documents", L"Acceso r\u00e1pido a Documentos", L"documents documentos carpeta", &cfg::Settings::spot_folders_documents);
    add_b(3, L"Carpeta: Desktop", L"Acceso r\u00e1pido al Escritorio", L"desktop escritorio carpeta", &cfg::Settings::spot_folders_desktop);
    add_b(3, L"Carpeta: GitHub", L"Acceso r\u00e1pido a Documents\\Github", L"github git repos carpeta", &cfg::Settings::spot_folders_github);
    add_b(3, L"Carpeta: Pictures", L"Acceso r\u00e1pido a Im\u00e1genes", L"pictures imagenes carpeta", &cfg::Settings::spot_folders_pictures);
    add_b(3, L"Carpeta: Videos", L"Acceso r\u00e1pido a Videos", L"videos carpeta", &cfg::Settings::spot_folders_videos);
    add_b(3, L"Carpeta: Music", L"Acceso r\u00e1pido a M\u00fasica", L"music musica carpeta", &cfg::Settings::spot_folders_music);
    add_b(3, L"Carpeta: Home", L"Acceso r\u00e1pido al perfil de usuario", L"home usuario carpeta", &cfg::Settings::spot_folders_home);
    add_b(3, L"Carpeta: AppData", L"Acceso r\u00e1pido a Roaming AppData", L"appdata roaming carpeta", &cfg::Settings::spot_folders_appdata);

    // Sec 4: Cuotas IA
    add_s(4, L"\u00cdconos en bandeja", L"Anillo de progreso o porcentaje num\u00e9rico", L"tray icon ring percent",
        &cfg::Settings::cuotas_tray_style, { {"ring", L"Anillo"}, {"percent", L"N\u00famero"} });
    add_b(4, L"Alertas de consumo", L"Notificaci\u00f3n \u00fanica al cruzar umbral o renovar", L"alertas notificacion", &cfg::Settings::cuotas_alerts);
    add_i(4, L"Umbral de alerta", L"Porcentaje usado que dispara el aviso", L"alert pct umbral", &cfg::Settings::cuotas_alert_pct, 50, 99, 5, L"%");
    add_b(4, L"Marca de ritmo (gone)", L"L\u00ednea vertical con tiempo transcurrido de ventana", L"pacing tick ritmo", &cfg::Settings::cuotas_pacing_tick);
    add_i(4, L"Intervalo OpenCode", L"Segundos entre actualizaciones autom\u00e1ticas", L"refresh interval segundos", &cfg::Settings::cuotas_refresh_sec, 30, 600, 30, L" s");

    // Sec 5: Taskbar Tweaks
    add_b(5, L"Ocultar bot\u00f3n Inicio", L"Equivalente a hide-start-button de Windhawk (XAML TAP)", L"windhawk start inicio taskbar", &cfg::Settings::tb_hide_start);
    add_b(5, L"Ocultar Centro de Control", L"Oculta ControlCenterButton (Wi-Fi/Volumen/Bater\u00eda)", L"windhawk control center taskbar", &cfg::Settings::tb_hide_control_center);
}

static bool theme_matches_cat(const themes::ThemePreset &t, int cat) {
    if (cat == 0) return true;
    if (cat == 1) return t.category == "audioband";
    if (cat == 2) return t.category == "spotify";
    if (cat == 3) return t.category == "minimal";
    if (cat == 4) return t.category == "plasma" || t.source == "community";
    if (cat == 5) return t.source == "user";
    return true;
}

static float content_width_now() {
    float avail = std::max(540.0f, (float)(g_win_w - SIDEBAR_W - PAD_X * 2 - 12));
    return std::min(avail, 1220.0f);
}
static int theme_grid_cols() {
    return (content_width_now() >= 1040.0f) ? 3 : 2;
}

static void rebuild_layout() {
    g_rows.clear();
    g_search_themes.clear();
    g_filtered_themes.clear();
    std::wstring ql = to_lower_w(g_search);
    while (!ql.empty() && ql.front() == L' ') ql.erase(ql.begin());
    while (!ql.empty() && ql.back() == L' ') ql.pop_back();
    bool searching = !ql.empty();

    float view_h = (float)(g_win_h - TOPBAR_H - 2);
    auto upd_info = updater::get_cached();
    bool show_upd_banner = upd_info.has_update || updater::state().installing.load();
    float upd_off = show_upd_banner ? 82.0f : 0.0f;
    float hdr_off = (searching ? 8.0f : 62.0f) + upd_off;
    int tcols = theme_grid_cols();

    if (!searching && g_sec == 0) {
        // Master Banner (68+14) + Mode bar (38+16) = 136px
        float top_h = 136.0f;
        if (g_media_mode == 0) {
            // Spacious Studio v4: Hero(204) + RowA(224) + RowB(230) + RowC(232) + RowD(226) + RowE(240) + RowF(196) + gaps(6*16) + pad(36)
            float content_h = hdr_off + top_h + 204.0f + 16.0f + 224.0f + 16.0f + 230.0f + 16.0f
                            + 232.0f + 16.0f + 226.0f + 16.0f + 240.0f + 16.0f + 196.0f + 36.0f;
            g_scroll_max = std::max(0.0f, content_h - view_h);
        } else {
            for (int i = 0; i < (int)g_themes.size(); ++i) {
                if (theme_matches_cat(g_themes[i], g_theme_cat)) g_filtered_themes.push_back(i);
            }
            int rows = ((int)g_filtered_themes.size() + tcols - 1) / tcols;
            float content_h = hdr_off + top_h + 62.0f + rows * 178.0f + 34.0f;
            g_scroll_max = std::max(0.0f, content_h - view_h);
        }
        g_scroll = std::clamp(g_scroll, 0.0f, g_scroll_max);
        g_scroll_vis.target = g_scroll;
        return;
    }

    if (!searching && g_sec == 6) {
        g_scroll_max = std::max(0.0f, hdr_off + 500.0f - view_h);
        g_scroll = std::clamp(g_scroll, 0.0f, g_scroll_max);
        g_scroll_vis.target = g_scroll;
        return;
    }

    float y = (!searching && is_module_section(g_sec)) ? 92.0f : 14.0f;
    if (searching) {
        for (int ti = 0; ti < (int)g_themes.size(); ++ti) {
            if (matches_theme_search(g_themes[ti], ql)) g_search_themes.push_back(ti);
        }
        if (!g_search_themes.empty()) {
            int trows = ((int)g_search_themes.size() + tcols - 1) / tcols;
            y += 30.0f + trows * 178.0f + 12.0f;
        }
    }
    int last_hdr = -1;
    for (int i = 0; i < (int)g_items.size(); ++i) {
        auto &it = g_items[i];
        if (!searching && it.sec != g_sec) continue;
        if (searching && !matches_search(it, ql)) continue;
        if (searching && it.sec != last_hdr) {
            g_rows.push_back({ -1, y, 28.0f, true, it.sec });
            y += 28.0f;
            last_hdr = it.sec;
        }
        float h = (it.kind == CtrlKind::Choice || it.kind == CtrlKind::ColorPreset) ? 88.0f : 66.0f;
        g_rows.push_back({ i, y, h, false, it.sec });
        y += h + 10.0f;
    }
    if (!searching && g_sec == 5) y += 104.0f;
    g_scroll_max = std::max(0.0f, hdr_off + y + 30.0f - view_h);
    g_scroll = std::clamp(g_scroll, 0.0f, g_scroll_max);
    g_scroll_vis.target = g_scroll;
}

static void render() {
    if (!g_surf.begin()) return;
    g_surf.clear(0, 0, 0, 0);
    g_hits.clear();

    const int W = g_win_w, H = g_win_h;
    float r_card = g_is_max ? 0.0f : ui::card_radius();
    float r_item = std::max(8.0f, ui::item_radius());
    bool dark = g_theme.dark;
    float fg = g_theme.fg(), sa = g_theme.sec_a();
    float ac_r = g_theme.ar, ac_g = g_theme.ag, ac_b = g_theme.ab;
    float btn_txt_inv = dark ? 0.06f : 1.0f;

    // 3-Layer High-Contrast Surface Palette
    // Layer 0: Deep window canvas
    if (dark) g_surf.fill_round(0, 0, (float)W, (float)H, r_card, 0x0D/255.f, 0x0F/255.f, 0x15/255.f, cfg::get().panel_alpha(true));
    else      g_surf.fill_round(0, 0, (float)W, (float)H, r_card, 0xEF/255.f, 0xF2/255.f, 0xF7/255.f, cfg::get().panel_alpha(false));

    // Layer 0.5: Distinct Sidebar Rail
    if (dark) g_surf.fill_round(0, 0, (float)SIDEBAR_W, (float)H, r_card, 0x09/255.f, 0x0B/255.f, 0x10/255.f, 0.96f);
    else      g_surf.fill_round(0, 0, (float)SIDEBAR_W, (float)H, r_card, 0xE5/255.f, 0xE9/255.f, 0xF2/255.f, 0.96f);
    g_surf.line((float)SIDEBAR_W, 0, (float)SIDEBAR_W, (float)H, 1.0f, fg, fg, fg, dark ? 0.11f : 0.10f);

    // Brand header
    g_surf.fill_round(18.0f, 18.0f, 28.0f, 28.0f, 8.0f, ac_r, ac_g, ac_b, 0.24f);
    g_surf.stroke_round(18.5f, 18.5f, 27.0f, 27.0f, 8.0f, 1.0f, ac_r, ac_g, ac_b, 0.45f);
    g_surf.text(L"C+", 18.0f, 18.0f, 28.0f, 28.0f, 12.0f, 800, 1, ac_r, ac_g, ac_b, 1.0f);
    g_surf.text_display(L"cplusplushell", 54.0f, 13.0f, 156.0f, 22.0f, 15.0f, 700, 0, fg, fg, fg, 0.98f);
    g_surf.text(L"v" + themes::w_from_u8(CPH_VERSION) + L" \u00b7 C++20", 54.0f, 33.0f, 156.0f, 14.0f, 10.5f, 400, 0, fg, fg, fg, sa);

    // Sidebar nav (7 sections + OFF badge)
    float nav_top = (float)(TOPBAR_H + 14);
    float nav_h = 38.0f, nav_step = 42.0f;
    g_nav_y.target = nav_top + g_sec * nav_step;
    if (g_search.empty()) {
        g_surf.fill_round(12.0f, g_nav_y.value, SIDEBAR_W - 24.0f, nav_h, 7.0f, ac_r, ac_g, ac_b, dark ? 0.18f : 0.14f);
        g_surf.fill_round(12.0f, g_nav_y.value + 8.0f, 3.5f, nav_h - 16.0f, 1.75f, ac_r, ac_g, ac_b, 1.0f);
    }
    for (int i = 0; i < kSecCount; ++i) {
        float sy = nav_top + i * nav_step;
        bool act = g_search.empty() && (i == g_sec);
        bool mod_on = is_section_enabled(i);
        if (!act && g_hover_sec == i) {
            g_surf.fill_round(12.0f, sy, SIDEBAR_W - 24.0f, nav_h, 7.0f, fg, fg, fg, dark ? 0.08f : 0.06f);
        }
        g_surf.glyph(kSections[i].glyph, 33.0f, sy + nav_h * 0.5f, 15.5f,
            act ? ac_r : fg, act ? ac_g : fg, act ? ac_b : fg, mod_on ? (act ? 1.0f : 0.72f) : 0.34f);
        g_surf.text(kSections[i].name, 52.0f, sy, SIDEBAR_W - (mod_on ? 66.0f : 96.0f), nav_h, 12.8f, act ? 700 : 500, 0,
            fg, fg, fg, mod_on ? (act ? 0.99f : 0.84f) : 0.40f);
        if (!mod_on) {
            g_surf.fill_round(SIDEBAR_W - 50.0f, sy + 10.0f, 32.0f, 18.0f, 4.0f, fg, fg, fg, dark ? 0.12f : 0.10f);
            g_surf.text(L"OFF", SIDEBAR_W - 50.0f, sy + 10.0f, 32.0f, 18.0f, 8.8f, 700, 1, fg, fg, fg, 0.52f);
        }
    }

    // Sidebar footer (Actualizar + Restaurar + JSON)
    auto upd_now = updater::get_cached();
    bool upd_checking = updater::state().checking.load();
    bool upd_installing = updater::state().installing.load();
    float fb_y = (float)H - 126.0f;
    g_surf.line(16.0f, fb_y - 12.0f, SIDEBAR_W - 16.0f, fb_y - 12.0f, 1.0f, fg, fg, fg, dark ? 0.10f : 0.10f);
    {
        bool hov = (g_hover_btn == 6);
        bool has_u = upd_now.has_update || upd_installing;
        float ur = 0.22f, ug = 0.74f, ub = 0.97f;
        if (has_u) {
            g_surf.fill_round(14.0f, fb_y, SIDEBAR_W - 28.0f, 32.0f, 7.0f, ur, ug, ub, hov ? 0.34f : 0.22f);
            g_surf.stroke_round(14.5f, fb_y + 0.5f, SIDEBAR_W - 29.0f, 31.0f, 7.0f, 1.3f, ur, ug, ub, 0.75f);
        } else {
            g_surf.fill_round(14.0f, fb_y, SIDEBAR_W - 28.0f, 32.0f, 7.0f, fg, fg, fg, hov ? (dark ? 0.13f : 0.09f) : (dark ? 0.06f : 0.045f));
            g_surf.stroke_round(14.5f, fb_y + 0.5f, SIDEBAR_W - 29.0f, 31.0f, 7.0f, 1.0f, fg, fg, fg, dark ? 0.09f : 0.08f);
        }
        std::wstring ulbl;
        if (upd_installing) ulbl = L"Actualizando\u2026";
        else if (upd_checking) ulbl = L"Buscando\u2026";
        else if (upd_now.has_update) ulbl = L"\u2191 Actualizar a " + updater::w_from_u8(upd_now.latest_tag);
        else if (upd_now.checked && upd_now.ok) ulbl = L"Al d\u00eda \u00b7 Buscar";
        else ulbl = L"Buscar actualizaciones";
        g_surf.text(ulbl, 14.0f, fb_y, SIDEBAR_W - 28.0f, 32.0f, 11.4f, has_u ? 700 : 600, 1,
            has_u ? ur : fg, has_u ? ug : fg, has_u ? ub : fg, has_u ? 0.99f : (hov ? 0.98f : 0.80f));
    }
    auto draw_side_btn = [&](float by, const wchar_t *lbl, int id) {
        bool hov = (g_hover_btn == id);
        g_surf.fill_round(14.0f, by, SIDEBAR_W - 28.0f, 32.0f, 7.0f, fg, fg, fg, hov ? (dark ? 0.13f : 0.09f) : (dark ? 0.06f : 0.045f));
        g_surf.stroke_round(14.5f, by + 0.5f, SIDEBAR_W - 29.0f, 31.0f, 7.0f, 1.0f, fg, fg, fg, dark ? 0.09f : 0.08f);
        g_surf.text(lbl, 14.0f, by, SIDEBAR_W - 28.0f, 32.0f, 11.5f, 600, 1, fg, fg, fg, hov ? 0.98f : 0.80f);
    };
    draw_side_btn(fb_y + 38.0f, L"Restaurar defaults", 3);
    draw_side_btn(fb_y + 76.0f, L"Abrir settings.json", 4);

    // Top bar
    g_surf.line((float)SIDEBAR_W, (float)TOPBAR_H, (float)W, (float)TOPBAR_H, 1.0f, fg, fg, fg, dark ? 0.10f : 0.10f);
    float sx = (float)(SIDEBAR_W + PAD_X), sy = 14.0f, sw = std::min(420.0f, std::max(260.0f, (float)(W - SIDEBAR_W - 280)));
    float sh = 34.0f;
    if (dark) g_surf.fill_round(sx, sy, sw, sh, 8.0f, 0x09/255.f, 0x0B/255.f, 0x10/255.f, 0.96f);
    else      g_surf.fill_round(sx, sy, sw, sh, 8.0f, 1.0f, 1.0f, 1.0f, 0.96f);
    g_surf.stroke_round(sx + 0.5f, sy + 0.5f, sw - 1.0f, sh - 1.0f, 8.0f, g_search_focus ? 1.5f : 1.0f,
        g_search_focus ? ac_r : fg, g_search_focus ? ac_g : fg, g_search_focus ? ac_b : fg,
        g_search_focus ? 0.85f : (dark ? 0.16f : 0.14f));
    g_surf.icon_search(sx + 16.0f, sy + sh * 0.5f, 13.5f, fg, fg, fg, 0.65f);
    if (g_search.empty()) g_surf.text(L"Buscar temas (BareBones, Spotify, Qt Pie) o ajustes\u2026", sx + 34.0f, sy, sw - 44.0f, sh, 12.0f, 400, 0, fg, fg, fg, sa);
    else g_surf.text(g_search, sx + 34.0f, sy, sw - 44.0f, sh, 12.2f, 600, 0, fg, fg, fg, 0.98f);

    // Status toast pill (left of window buttons)
    ULONGLONG since = GetTickCount64() - g_saved_ms;
    if (g_saved_ms > 0 && since < 4200) {
        std::wstring st = g_custom_status_msg ? g_status_note : L"Guardado \u00b7 En vivo";
        float pw = std::min(240.0f, g_surf.measure(st, 11.0f, 600) + 22.0f);
        float px = (float)W - 126.0f - pw;
        if (px > sx + sw + 12.0f) {
            g_surf.fill_round(px, 17.0f, pw, 28.0f, 14.0f, ac_r, ac_g, ac_b, 0.20f);
            g_surf.stroke_round(px + 0.5f, 17.5f, pw - 1.0f, 27.0f, 14.0f, 1.0f, ac_r, ac_g, ac_b, 0.45f);
            g_surf.text(st, px, 17.0f, pw, 28.0f, 11.0f, 600, 1, ac_r, ac_g, ac_b, 1.0f);
        }
    }

    // Window controls: Minimize (2), Maximize/Restore (5), Close (1)
    float bx_min = (float)W - 112.0f, bx_max = (float)W - 78.0f, bx_cls = (float)W - 44.0f;
    if (g_hover_btn == 2) g_surf.fill_round(bx_min, 16.0f, 30.0f, 30.0f, 6.0f, fg, fg, fg, 0.10f);
    g_surf.line(bx_min + 10.0f, 31.0f, bx_min + 20.0f, 31.0f, 1.4f, fg, fg, fg, 0.82f);

    if (g_hover_btn == 5) g_surf.fill_round(bx_max, 16.0f, 30.0f, 30.0f, 6.0f, fg, fg, fg, 0.10f);
    if (g_is_max) {
        g_surf.stroke_round(bx_max + 11.5f, 24.5f, 8.0f, 8.0f, 1.5f, 1.25f, fg, fg, fg, 0.82f);
        g_surf.stroke_round(bx_max + 9.5f,  26.5f, 8.0f, 8.0f, 1.5f, 1.25f, fg, fg, fg, 0.82f);
    } else {
        g_surf.stroke_round(bx_max + 10.0f, 26.0f, 10.0f, 10.0f, 1.5f, 1.3f, fg, fg, fg, 0.82f);
    }

    if (g_hover_btn == 1) g_surf.fill_round(bx_cls, 16.0f, 30.0f, 30.0f, 6.0f, 0.90f, 0.25f, 0.25f, 0.88f);
    g_surf.icon_close(bx_cls + 15.0f, 31.0f, 9.5f, g_hover_btn == 1 ? 1.0f : fg, g_hover_btn == 1 ? 1.0f : fg, g_hover_btn == 1 ? 1.0f : fg, 0.90f);

    // Viewport clip & centered responsive content width
    float avail_cw = std::max(540.0f, (float)(W - SIDEBAR_W - PAD_X * 2 - 12));
    float cw = std::min(avail_cw, 1220.0f);
    float cx0 = (float)(SIDEBAR_W + PAD_X) + floorf((avail_cw - cw) * 0.5f);
    float vy0 = (float)TOPBAR_H + 1.0f;
    float vh = (float)(H - TOPBAR_H - 2);
    g_surf.rt->PushAxisAlignedClip(D2D1::RectF((float)SIDEBAR_W + 1.0f, vy0, (float)W - 1.0f, (float)H - 1.0f), D2D1_ANTIALIAS_MODE_ALIASED);

    float sc_off = g_scroll_vis.value;
    bool searching = !g_search.empty();
    bool show_upd_banner = upd_now.has_update || upd_installing;
    float upd_off = show_upd_banner ? 82.0f : 0.0f;

    auto add_hit = [&](float x, float y, float w, float h, std::function<void()> fn, int drag = -1) {
        if (y + h < vy0 || y > H) return;
        g_hits.push_back({ { (LONG)floorf(x), (LONG)floorf(y), (LONG)ceilf(x + w), (LONG)ceilf(y + h) }, std::move(fn), drag, 0 });
    };

    // Global In-App Auto-Update Banner (visible from any section when an update is available!)
    if (show_upd_banner) {
        float uy = vy0 + 14.0f - sc_off;
        float ur = 0.22f, ug = 0.74f, ub = 0.97f;
        g_surf.fill_round(cx0, uy, cw, 68.0f, 10.0f, ur, ug, ub, dark ? 0.14f : 0.10f);
        g_surf.stroke_round(cx0 + 0.5f, uy + 0.5f, cw - 1.0f, 67.0f, 10.0f, 1.4f, ur, ug, ub, 0.58f);
        g_surf.fill_round(cx0 + 14.0f, uy + 18.0f, 32.0f, 32.0f, 8.0f, ur, ug, ub, 0.24f);
        g_surf.glyph(0xE896, cx0 + 30.0f, uy + 34.0f, 15.0f, ur, ug, ub, 1.0f);

        if (upd_installing) {
            int pct = updater::state().progress_pct.load();
            std::wstring stxt;
            { std::lock_guard<std::mutex> lk(updater::state().mtx); stxt = updater::state().status_text; }
            if (stxt.empty()) stxt = L"Descargando actualizaci\u00f3n\u2026";
            g_surf.text(stxt, cx0 + 58.0f, uy + 12.0f, cw - 140.0f, 20.0f, 13.5f, 700, 0, fg, fg, fg, 0.99f);
            wchar_t pb[16]; swprintf_s(pb, L"%d%%", pct);
            g_surf.text_tabular(pb, cx0 + cw - 70.0f, uy + 12.0f, 54.0f, 20.0f, 13.0f, 700, 2, ur, ug, ub, 1.0f);
            float bar_x = cx0 + 58.0f, bar_w = cw - 76.0f, bar_y = uy + 40.0f;
            g_surf.fill_round(bar_x, bar_y, bar_w, 8.0f, 4.0f, fg, fg, fg, dark ? 0.14f : 0.12f);
            g_surf.fill_round(bar_x, bar_y, bar_w * (std::clamp(pct, 2, 100) / 100.0f), 8.0f, 4.0f, ur, ug, ub, 0.98f);
        } else {
            std::wstring utitle = L"Nueva versi\u00f3n disponible: " + updater::w_from_u8(upd_now.latest_tag) +
                                  L"  (instalada: v" + themes::w_from_u8(CPH_VERSION) + L")";
            std::wstring udesc = upd_now.notes_preview.empty()
                ? L"Descarga autom\u00e1tica con verificaci\u00f3n SHA-256 \u00b7 conserva todos tus temas y ajustes"
                : upd_now.notes_preview;
            g_surf.text(utitle, cx0 + 58.0f, uy + 11.0f, cw - 320.0f, 22.0f, 14.0f, 700, 0, fg, fg, fg, 0.99f);
            g_surf.text(udesc, cx0 + 58.0f, uy + 35.0f, cw - 320.0f, 18.0f, 11.2f, 400, 0, fg, fg, fg, 0.78f);

            float btn_u_w = 142.0f, btn_g_w = 96.0f;
            float btn_u_x = cx0 + cw - 16.0f - btn_u_w;
            float btn_g_x = btn_u_x - btn_g_w - 8.0f;
            g_surf.fill_round(btn_g_x, uy + 18.0f, btn_g_w, 32.0f, 7.0f, fg, fg, fg, dark ? 0.09f : 0.07f);
            g_surf.stroke_round(btn_g_x + 0.5f, uy + 18.5f, btn_g_w - 1.0f, 31.0f, 7.0f, 1.0f, fg, fg, fg, 0.16f);
            g_surf.text(L"Ver cambios", btn_g_x, uy + 18.0f, btn_g_w, 32.0f, 11.0f, 600, 1, fg, fg, fg, 0.92f);
            std::wstring rel_url = upd_now.html_url.empty()
                ? L"https://github.com/frangcisneros/cplusplushell/releases/latest"
                : updater::w_from_u8(upd_now.html_url);
            add_hit(btn_g_x, uy + 18.0f, btn_g_w, 32.0f, [rel_url]() {
                ShellExecuteW(nullptr, L"open", rel_url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            });

            g_surf.fill_round(btn_u_x, uy + 18.0f, btn_u_w, 32.0f, 7.0f, ur, ug, ub, 0.96f);
            g_surf.text(L"Actualizar ahora", btn_u_x, uy + 18.0f, btn_u_w, 32.0f, 11.5f, 700, 1, 0.05f, 0.06f, 0.08f, 0.99f);
            add_hit(btn_u_x, uy + 18.0f, btn_u_w, 32.0f, []() { start_update_install(); });
        }
    }

    if (!searching) {
        float hy = vy0 + upd_off + 16.0f - sc_off;
        g_surf.text_display(kSections[g_sec].name, cx0, hy, cw, 28.0f, 22.0f, 700, 0, fg, fg, fg, 0.99f);
        g_surf.text(kSections[g_sec].sub, cx0, hy + 29.0f, cw, 18.0f, 12.2f, 400, 0, fg, fg, fg, sa);
    }
    float base_y = vy0 + upd_off + (searching ? 8.0f : 62.0f) - sc_off;
    bool mod_enabled = searching ? true : is_section_enabled(g_sec);
    float dim_a = mod_enabled ? 1.0f : 0.34f;

    // ==================== STUDIO v4 HIGH-CONTRAST COMPONENT PRIMITIVES ====================
    // Distinct colors per card domain so the eye separates sections IMMEDIATELY!
    auto fill_elevated_card = [&](float x, float y, float w, float h, float rad, float cr, float cg, float cb, bool tint_hdr) {
        if (dark) g_surf.fill_round(x, y, w, h, rad, 0x16/255.f, 0x1A/255.f, 0x24/255.f, mod_enabled ? 1.0f : 0.65f);
        else      g_surf.fill_round(x, y, w, h, rad, 1.0f, 1.0f, 1.0f, mod_enabled ? 1.0f : 0.72f);
        if (tint_hdr) {
            g_surf.fill_round_grad_v(x, y, w, 54.0f, rad,
                mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, (dark ? 0.08f : 0.06f) * dim_a,
                mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, 0.0f);
        }
        g_surf.stroke_round(x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, rad, 1.0f,
            dark ? 0x2C/255.f : 0xD2/255.f, dark ? 0x33/255.f : 0xDA/255.f, dark ? 0x45/255.f : 0xE8/255.f, mod_enabled ? 1.0f : 0.5f);
    };

    auto draw_studio_card = [&](float x, float y, float w, float h, const wchar_t *title, const wchar_t *subtitle,
                                wchar_t icon_glyph, float cr, float cg, float cb) {
        fill_elevated_card(x, y, w, h, 10.0f, cr, cg, cb, true);
        // Colored 3px vertical accent strip on left edge of header
        g_surf.fill_round(x + 1.0f, y + 12.0f, 3.5f, 30.0f, 1.75f, mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, 0.92f * dim_a);
        // Colored 28x28 icon badge
        g_surf.fill_round(x + 16.0f, y + 13.0f, 28.0f, 28.0f, 7.0f, mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, (dark ? 0.20f : 0.14f) * dim_a);
        g_surf.stroke_round(x + 16.5f, y + 13.5f, 27.0f, 27.0f, 7.0f, 1.0f, mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, 0.36f * dim_a);
        g_surf.glyph(icon_glyph, x + 30.0f, y + 27.0f, 14.0f, mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, 0.98f * dim_a);
        // Crisp 14.5px title + muted 11px subtitle
        g_surf.text(title, x + 54.0f, y + 11.0f, w - 120.0f, 20.0f, 14.2f, 700, 0, fg, fg, fg, 0.98f * dim_a);
        if (subtitle && *subtitle) {
            g_surf.text(subtitle, x + 54.0f, y + 29.0f, w - 120.0f, 16.0f, 10.8f, 400, 0, fg, fg, fg, 0.58f * dim_a);
        }
        g_surf.line(x + 14.0f, y + 51.0f, x + w - 14.0f, y + 51.0f, 1.0f, fg, fg, fg, (dark ? 0.08f : 0.08f) * dim_a);
    };

    // Real sliding Toggle Switch (visually unmistakable from buttons!)
    auto draw_switch = [&](float x, float y, bool on, float cr, float cg, float cb, std::function<void()> fn) {
        float tw = 42.0f, th = 22.0f;
        float tr = (on && mod_enabled) ? cr : fg, tg = (on && mod_enabled) ? cg : fg, tb = (on && mod_enabled) ? cb : fg;
        g_surf.fill_round(x, y, tw, th, 11.0f, tr, tg, tb, (on ? 0.96f : (dark ? 0.16f : 0.22f)) * dim_a);
        if (!on) g_surf.stroke_round(x + 0.5f, y + 0.5f, tw - 1.0f, th - 1.0f, 11.0f, 1.0f, fg, fg, fg, 0.16f * dim_a);
        float kx = on ? (x + tw - 18.0f) : (x + 4.0f);
        g_surf.fill_circle(kx + 7.0f, y + 11.0f, 7.2f, 1.0f, 1.0f, 1.0f, 0.98f * dim_a);
        if (mod_enabled) add_hit(x - 4.0f, y - 4.0f, tw + 8.0f, th + 8.0f, std::move(fn));
    };

    // Recessed Segmented Control (deep well + vivid active pill!)
    struct SegItem { const wchar_t *label; bool active; std::function<void()> on_click; };
    auto draw_segmented = [&](float x, float y, float w, float h, float cr, float cg, float cb, const std::vector<SegItem> &items) {
        if (items.empty()) return;
        // Deep recessed well
        if (dark) g_surf.fill_round(x, y, w, h, 7.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, mod_enabled ? 1.0f : 0.6f);
        else      g_surf.fill_round(x, y, w, h, 7.0f, 0xE4/255.f, 0xE8/255.f, 0xF1/255.f, mod_enabled ? 1.0f : 0.6f);
        g_surf.stroke_round(x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 7.0f, 1.0f, fg, fg, fg, (dark ? 0.10f : 0.10f) * dim_a);
        float pad = 3.0f;
        float iw = (w - pad * 2.0f) / (float)items.size();
        for (size_t i = 0; i < items.size(); ++i) {
            float ix = x + pad + (float)i * iw;
            bool sel = items[i].active;
            if (sel) {
                g_surf.fill_round(ix, y + pad, iw, h - pad * 2.0f, 5.0f,
                    mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, (dark ? 0.92f : 0.92f) * dim_a);
                float lum = 0.299f * cr + 0.587f * cg + 0.114f * cb;
                float tc = (mod_enabled && lum > 0.56f) ? 0.06f : 0.99f;
                g_surf.text(items[i].label, ix + 2.0f, y + pad, iw - 4.0f, h - pad * 2.0f, 10.6f, 700, 1, tc, tc, tc, 0.99f * dim_a);
            } else {
                g_surf.text(items[i].label, ix + 2.0f, y + pad, iw - 4.0f, h - pad * 2.0f, 10.6f, 500, 1, fg, fg, fg, 0.72f * dim_a);
            }
            if (mod_enabled) add_hit(ix, y, iw, h, items[i].on_click);
        }
    };

    // Recessed Stepper with full readable label (deep well, clear - / value / +)
    auto draw_stepper = [&](float x, float y, float w, float h, const wchar_t *lbl, int val, const wchar_t *unit,
                            float cr, float cg, float cb, std::function<void()> on_dec, std::function<void()> on_inc) {
        float box_w = (w < 170.0f) ? 80.0f : 104.0f;
        float btn_w = (w < 170.0f) ? 22.0f : 26.0f;
        float lbl_w = w - box_w - 8.0f;
        if (lbl && *lbl && lbl_w > 16.0f) {
            g_surf.text(lbl, x, y, lbl_w, h, 11.4f, 500, 0, fg, fg, fg, 0.82f * dim_a);
        }
        float bx = x + w - box_w;
        if (dark) g_surf.fill_round(bx, y, box_w, h, 7.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, mod_enabled ? 1.0f : 0.6f);
        else      g_surf.fill_round(bx, y, box_w, h, 7.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, mod_enabled ? 1.0f : 0.6f);
        g_surf.stroke_round(bx + 0.5f, y + 0.5f, box_w - 1.0f, h - 1.0f, 7.0f, 1.0f, fg, fg, fg, (dark ? 0.12f : 0.12f) * dim_a);

        // Minus button
        g_surf.fill_round(bx + 2.0f, y + 2.0f, btn_w - 2.0f, h - 4.0f, 5.0f, fg, fg, fg, (dark ? 0.08f : 0.07f) * dim_a);
        g_surf.text(L"\u2212", bx + 2.0f, y, btn_w - 2.0f, h, 12.5f, 700, 1, fg, fg, fg, 0.92f * dim_a);
        // Tabular value (subtle accent tint!)
        wchar_t vb[32]; swprintf_s(vb, L"%d%s", val, unit);
        g_surf.text_tabular(vb, bx + btn_w, y, box_w - btn_w * 2.0f, h, 11.2f, 700, 1,
            mod_enabled ? (dark ? 0.96f : 0.08f) : fg, mod_enabled ? (dark ? 0.97f : 0.10f) : fg, mod_enabled ? (dark ? 1.0f : 0.14f) : fg, 0.98f * dim_a);
        // Plus button
        float px = bx + box_w - btn_w;
        g_surf.fill_round(px, y + 2.0f, btn_w - 2.0f, h - 4.0f, 5.0f, mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, (dark ? 0.22f : 0.18f) * dim_a);
        g_surf.text(L"+", px, y, btn_w - 2.0f, h, 12.5f, 700, 1, mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, 0.98f * dim_a);

        if (mod_enabled) {
            add_hit(bx, y, btn_w, h, std::move(on_dec));
            add_hit(px, y, btn_w, h, std::move(on_inc));
        }
    };

    // Action button / pill chip (used for actions & filters)
    auto draw_chip = [&](float x, float y, float w, float h, const wchar_t *lbl, bool sel, std::function<void()> fn,
                         float cr = -1.0f, float cg = -1.0f, float cb = -1.0f) {
        float rr = (cr >= 0.0f) ? cr : ac_r, gg = (cg >= 0.0f) ? cg : ac_g, bb = (cb >= 0.0f) ? cb : ac_b;
        if (sel) {
            g_surf.fill_round(x, y, w, h, 6.0f, mod_enabled ? rr : fg, mod_enabled ? gg : fg, mod_enabled ? bb : fg, 0.92f * dim_a);
            float lum = 0.299f * rr + 0.587f * gg + 0.114f * bb;
            float tc = (mod_enabled && lum > 0.56f) ? 0.06f : 0.99f;
            g_surf.text(lbl, x + 3.0f, y, w - 6.0f, h, 10.8f, 700, 1, tc, tc, tc, 0.99f * dim_a);
        } else {
            if (dark) g_surf.fill_round(x, y, w, h, 6.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, mod_enabled ? 0.95f : 0.55f);
            else      g_surf.fill_round(x, y, w, h, 6.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, mod_enabled ? 0.95f : 0.55f);
            g_surf.stroke_round(x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 6.0f, 1.0f, fg, fg, fg, (dark ? 0.13f : 0.13f) * dim_a);
            g_surf.text(lbl, x + 3.0f, y, w - 6.0f, h, 10.8f, 600, 1, fg, fg, fg, 0.84f * dim_a);
        }
        if (mod_enabled) add_hit(x, y, w, h, std::move(fn));
    };

    // Toggle check-pill (with clear colored status dot!)
    auto draw_check_pill = [&](float x, float y, float w, float h, const wchar_t *lbl, bool on, float cr, float cg, float cb, std::function<void()> fn) {
        if (on) {
            g_surf.fill_round(x, y, w, h, 7.0f, mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, (dark ? 0.22f : 0.16f) * dim_a);
            g_surf.stroke_round(x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 7.0f, 1.2f, mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, 0.72f * dim_a);
        } else {
            if (dark) g_surf.fill_round(x, y, w, h, 7.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, mod_enabled ? 0.95f : 0.55f);
            else      g_surf.fill_round(x, y, w, h, 7.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, mod_enabled ? 0.95f : 0.55f);
            g_surf.stroke_round(x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 7.0f, 1.0f, fg, fg, fg, 0.12f * dim_a);
        }
        g_surf.fill_circle(x + 13.0f, y + h * 0.5f, 4.0f, (on && mod_enabled) ? cr : fg, (on && mod_enabled) ? cg : fg, (on && mod_enabled) ? cb : fg, (on ? 0.98f : 0.24f) * dim_a);
        g_surf.text(lbl, x + 22.0f, y, w - 26.0f, h, 11.2f, on ? 700 : 500, 0, fg, fg, fg, (on ? 0.98f : 0.65f) * dim_a);
        if (mod_enabled) add_hit(x, y, w, h, std::move(fn));
    };

    // Sub-section uppercase label inside cards
    auto draw_subhdr = [&](float x, float y, float w, const wchar_t *lbl, float cr, float cg, float cb) {
        g_surf.text(lbl, x, y, w, 15.0f, 9.6f, 700, 0, mod_enabled ? cr : fg, mod_enabled ? cg : fg, mod_enabled ? cb : fg, 0.88f * dim_a);
    };

    // Reusable Full-Fidelity Theme Card drawer (used by BOTH Themes A-Z and Global Search!)
    auto draw_theme_card = [&](int ti, float x, float y, float card_w, float card_h, bool interactive) {
        if (y + card_h < vy0 - 20.0f || y > H + 20.0f) return;
        const auto &t = g_themes[ti];
        bool active = (g_cfg.active_theme == t.id);
        float a_mul = interactive ? 1.0f : 0.34f;
        if (dark) g_surf.fill_round(x, y, card_w, card_h, 10.0f, 0x16/255.f, 0x1A/255.f, 0x24/255.f, interactive ? 1.0f : 0.6f);
        else      g_surf.fill_round(x, y, card_w, card_h, 10.0f, 1.0f, 1.0f, 1.0f, interactive ? 1.0f : 0.7f);
        g_surf.stroke_round(x + 0.5f, y + 0.5f, card_w - 1.0f, card_h - 1.0f, 10.0f, (active && interactive) ? 1.8f : 1.0f,
            (active && interactive) ? ac_r : (dark ? 0x2C/255.f : 0xD2/255.f),
            (active && interactive) ? ac_g : (dark ? 0x33/255.f : 0xDA/255.f),
            (active && interactive) ? ac_b : (dark ? 0x45/255.f : 0xE8/255.f),
            interactive ? 1.0f : 0.5f);

        cfg::Settings preview_cfg = g_cfg;
        themes::apply_theme(preview_cfg, t);
        const SampleSong &song = sample_for_index(ti);
        draw_full_pill_preview(preview_cfg, song, x + 10.0f, y + 10.0f, card_w - 20.0f, 62.0f, 0.94f, !interactive);

        const wchar_t *src_lbl = (t.source == "user") ? L"M\u00edo" : ((t.source == "community") ? L"GitHub" : t.author.c_str());
        float badge_w = g_surf.measure(src_lbl, 9.4f, 600) + 14.0f;
        float bx_b = x + card_w - 12.0f - badge_w;
        g_surf.fill_round(bx_b, y + 80.0f, badge_w, 18.0f, 4.0f, fg, fg, fg, (dark ? 0.10f : 0.08f) * a_mul);
        g_surf.text(src_lbl, bx_b, y + 80.0f, badge_w, 18.0f, 9.4f, 600, 1, fg, fg, fg, 0.80f * a_mul);

        g_surf.text(t.name, x + 12.0f, y + 78.0f, card_w - 28.0f - badge_w, 22.0f, 13.5f, 700, 0, fg, fg, fg, 0.98f * a_mul);
        g_surf.text(t.desc, x + 12.0f, y + 100.0f, card_w - 24.0f, 22.0f, 10.8f, 400, 0, fg, fg, fg, sa * a_mul);

        float fy = y + card_h - 36.0f;
        float apply_w = active ? 82.0f : 72.0f;
        float del_w = (t.source == "user") ? 28.0f : 0.0f;
        float apply_x = x + card_w - 12.0f - apply_w - (del_w > 0 ? (del_w + 6.0f) : 0.0f);
        g_surf.text(t.tags, x + 12.0f, fy, apply_x - x - 18.0f, 24.0f, 10.0f, 600, 0, interactive ? ac_r : fg, interactive ? ac_g : fg, interactive ? ac_b : fg, 0.92f * a_mul);

        g_surf.fill_round(apply_x, fy, apply_w, 24.0f, 6.0f,
            (active && interactive) ? ac_r : fg, (active && interactive) ? ac_g : fg, (active && interactive) ? ac_b : fg,
            (active ? 0.94f : (dark ? 0.12f : 0.09f)) * a_mul);
        float at = (active && interactive) ? btn_txt_inv : fg;
        g_surf.text(active ? L"Activo \u2713" : L"Aplicar", apply_x, fy, apply_w, 24.0f, 10.8f, 700, 1, at, at, at, 0.98f * a_mul);

        if (interactive) {
            add_hit(x, y, apply_x + apply_w - x, card_h, [ti]() {
                const auto &th = g_themes[ti];
                themes::apply_theme(g_cfg, th);
                std::wstring msg = L"Tema: " + th.name;
                save_live(msg.c_str());
            });
            if (t.source == "user") {
                float dx = x + card_w - 12.0f - del_w;
                g_surf.fill_round(dx, fy, del_w, 24.0f, 6.0f, 0.92f, 0.28f, 0.34f, 0.20f);
                g_surf.icon_trash(dx + del_w * 0.5f, fy + 12.0f, 11.0f, 0.96f, 0.40f, 0.45f, 0.98f);
                add_hit(dx, fy, del_w, 24.0f, [ti]() {
                    if (themes::delete_user_theme(g_themes[ti])) {
                        g_themes = themes::load_all_themes(); rebuild_layout(); show_toast(L"Preset eliminado");
                    }
                });
            }
        }
    };

    // Big Master Enable/Disable Module Banner at top of module sections
    if (!searching && is_module_section(g_sec)) {
        float by = base_y + 10.0f;
        const wchar_t *m_title = g_sec == 0 ? L"Habilitar m\u00f3dulo Media Pill" :
                                 (g_sec == 2 ? L"Habilitar m\u00f3dulo Volumen & OSD" :
                                 (g_sec == 3 ? L"Habilitar m\u00f3dulo Spotlight" : L"Habilitar m\u00f3dulo Cuotas IA"));
        const wchar_t *m_desc_on = g_sec == 0 ? L"Activo en tu barra de tareas \u00b7 desactivalo si no quer\u00e9s el widget de media" :
                                   (g_sec == 2 ? L"Activo \u00b7 desactivalo para volver al control de volumen original de Windows" :
                                   (g_sec == 3 ? L"Activo \u00b7 desactivalo para que la tecla Win abra el Men\u00fa Inicio original" :
                                                 L"Activo en la bandeja \u00b7 desactivalo para ocultar los \u00edconos de cuotas IA"));
        const wchar_t *m_desc_off = L"M\u00f3dulo deshabilitado \u2014 ninguno de los ajustes de abajo se est\u00e1 aplicando";

        float er = 0.20f, eg = 0.83f, eb = 0.60f; // Crisp Emerald for ON state!
        g_surf.fill_round(cx0, by, cw, 68.0f, 10.0f,
            mod_enabled ? er : fg, mod_enabled ? eg : fg, mod_enabled ? eb : fg,
            mod_enabled ? (dark ? 0.12f : 0.09f) : (dark ? 0.05f : 0.04f));
        g_surf.stroke_round(cx0 + 0.5f, by + 0.5f, cw - 1.0f, 67.0f, 10.0f, 1.4f,
            mod_enabled ? er : fg, mod_enabled ? eg : fg, mod_enabled ? eb : fg,
            mod_enabled ? 0.45f : (dark ? 0.14f : 0.12f));
        // Status pill indicator
        g_surf.fill_circle(cx0 + 22.0f, by + 23.0f, 5.0f, mod_enabled ? er : fg, mod_enabled ? eg : fg, mod_enabled ? eb : fg, mod_enabled ? 1.0f : 0.35f);
        g_surf.text(m_title, cx0 + 36.0f, by + 12.0f, cw - 130.0f, 22.0f, 14.5f, 700, 0, fg, fg, fg, mod_enabled ? 0.99f : 0.72f);
        g_surf.text(mod_enabled ? m_desc_on : m_desc_off, cx0 + 36.0f, by + 36.0f, cw - 130.0f, 18.0f, 11.4f, 400, 0, fg, fg, fg, mod_enabled ? 0.78f : 0.52f);

        float tw = 56.0f, th = 30.0f, tx = cx0 + cw - tw - 18.0f, tty = by + (68.0f - th) * 0.5f;
        g_surf.fill_round(tx, tty, tw, th, 15.0f, mod_enabled ? er : fg, mod_enabled ? eg : fg, mod_enabled ? eb : fg,
            mod_enabled ? 0.96f : (dark ? 0.22f : 0.20f));
        float kx = mod_enabled ? (tx + tw - 25.0f) : (tx + 5.0f);
        g_surf.fill_circle(kx + 10.0f, tty + 15.0f, 10.5f, 1.0f, 1.0f, 1.0f, 0.99f);
        add_hit(cx0, by, cw, 68.0f, []() {
            toggle_section_enabled(g_sec);
            save_live(is_section_enabled(g_sec) ? L"M\u00f3dulo habilitado" : L"M\u00f3dulo deshabilitado");
        });
    }

    // ==================== SEC 0: UNIFIED MEDIA PILL (STUDIO v4 + A-Z THEMES) ====================
    if (!searching && g_sec == 0) {
        float my = base_y + 92.0f;
        // Mode switcher inside a recessed track + action buttons on the right
        wchar_t t_lbl[48]; swprintf_s(t_lbl, L"Galer\u00eda de Temas A\u2013Z (%zu)", g_themes.size());
        draw_segmented(cx0, my, std::min(430.0f, cw - 270.0f), 36.0f, ac_r, ac_g, ac_b, {
            { L"Estudio Visual (Personalizar)", g_media_mode == 0, []() { g_media_mode = 0; g_scroll = 0.0f; g_scroll_vis.snap(0.0f); rebuild_layout(); } },
            { t_lbl,                            g_media_mode == 1, []() { g_media_mode = 1; g_scroll = 0.0f; g_scroll_vis.snap(0.0f); rebuild_layout(); } }
        });

        float sv_w = 148.0f, rst_w = 104.0f;
        float sv_x = cx0 + cw - sv_w;
        float rst_x = sv_x - rst_w - 8.0f;
        draw_chip(rst_x, my, rst_w, 36.0f, L"Plasma Classic", false, []() {
            for (const auto &th : g_themes) if (th.id == "plasma-classic") { themes::apply_theme(g_cfg, th); save_live(L"Tema: Plasma Classic"); break; }
        });
        draw_chip(sv_x, my, sv_w, 36.0f, L"+ Guardar preset", true, []() { save_current_as_user_theme(); rebuild_layout(); });

        if (g_media_mode == 0) {
            // ==================== STUDIO v4: SPACIOUS, COLOR-CODED, HIGH-CONTRAST ====================
            // Distinct domain accent palette
            const float C_SKY[3]    = { 0.22f, 0.74f, 0.97f }; // Portada (#38BDF8)
            const float C_VIOLET[3] = { 0.65f, 0.55f, 0.98f }; // Textos  (#A78BFA)
            const float C_GREEN[3]  = { 0.20f, 0.83f, 0.60f }; // Botones (#34D399)
            const float C_CYAN[3]   = { 0.13f, 0.83f, 0.93f }; // Barrita (#22D3EE)
            const float C_AMBER[3]  = { 0.98f, 0.75f, 0.14f }; // Letras  (#FBBF24)
            const float C_PINK[3]   = { 0.96f, 0.45f, 0.71f }; // FFT     (#F472B6)
            const float C_CORAL[3]  = { 0.98f, 0.57f, 0.24f }; // Colores (#FB923C)
            const float C_INDIGO[3] = { 0.51f, 0.55f, 0.97f }; // Caja    (#818CF8)
            const float C_TEAL[3]   = { 0.18f, 0.83f, 0.75f }; // Visor   (#2DD4BF)

            float gap = 16.0f;
            float half_w = floorf((cw - gap) * 0.5f);
            float col2_x = cx0 + half_w + gap;

            // --- HERO STAGE: VISTA PREVIA EN VIVO — PILL MEDIA (204px) ---
            float hy = base_y + 144.0f, hh = 204.0f;
            // Distinct high-contrast studio showcase stage
            if (dark) g_surf.fill_round(cx0, hy, cw, hh, 12.0f, 0x09/255.f, 0x0B/255.f, 0x11/255.f, mod_enabled ? 1.0f : 0.65f);
            else      g_surf.fill_round(cx0, hy, cw, hh, 12.0f, 0xE6/255.f, 0xEA/255.f, 0xF4/255.f, mod_enabled ? 1.0f : 0.72f);
            g_surf.stroke_round(cx0 + 0.5f, hy + 0.5f, cw - 1.0f, hh - 1.0f, 12.0f, 1.5f,
                mod_enabled ? ac_r : fg, mod_enabled ? ac_g : fg, mod_enabled ? ac_b : fg, (dark ? 0.42f : 0.36f) * dim_a);
            // Subtle accent top highlight bar
            g_surf.fill_round(cx0 + 20.0f, hy + 1.0f, cw - 40.0f, 2.5f, 1.25f, mod_enabled ? ac_r : fg, mod_enabled ? ac_g : fg, mod_enabled ? ac_b : fg, 0.85f * dim_a);

            const SampleSong &studio_song = kSampleSongs[g_studio_song % kSampleCount];
            // Header row of Hero Stage
            g_surf.fill_circle(cx0 + 20.0f, hy + 21.0f, 4.5f, mod_enabled ? ac_r : fg, mod_enabled ? ac_g : fg, mod_enabled ? ac_b : fg, 0.98f * dim_a);
            g_surf.text(L"VISTA PREVIA EN VIVO \u2014 PILL MEDIA", cx0 + 32.0f, hy + 11.0f, 250.0f, 20.0f, 11.5f, 800, 0, fg, fg, fg, 0.94f * dim_a);
            std::wstring song_info = std::wstring(studio_song.title) + L" \u2014 " + studio_song.artist;
            g_surf.text(song_info, cx0 + 274.0f, hy + 11.0f, cw - 520.0f, 20.0f, 11.2f, 500, 0, fg, fg, fg, 0.56f * dim_a);

            // Top-right stage controls: Taskbar Dark/Light toggle + Otra canción
            const wchar_t *tb_lbl = (g_preview_tb_mode == 1) ? L"Fondo: Oscuro" : ((g_preview_tb_mode == 2) ? L"Fondo: Claro" : L"Fondo: Auto");
            draw_chip(cx0 + cw - 236.0f, hy + 9.0f, 102.0f, 24.0f, tb_lbl, false, []() {
                g_preview_tb_mode = (g_preview_tb_mode + 1) % 3;
            });
            draw_chip(cx0 + cw - 126.0f, hy + 9.0f, 112.0f, 24.0f, L"\u21C4 Otra canci\u00f3n", false, []() {
                g_studio_song = (g_studio_song + 1) % kSampleCount;
            });

            // Subtle studio dot-grid behind preview taskbar
            float pv_x = cx0 + 14.0f, pv_y = hy + 42.0f, pv_w = cw - 28.0f, pv_h = 98.0f;
            for (float gx = pv_x + 14.0f; gx < pv_x + pv_w - 8.0f; gx += 22.0f) {
                for (float gy = pv_y + 10.0f; gy < pv_y + pv_h - 6.0f; gy += 22.0f) {
                    g_surf.fill_circle(gx, gy, 1.0f, fg, fg, fg, dark ? 0.08f : 0.09f);
                }
            }
            // Centered simulated Windows 11 taskbar strip with live Pill Media
            draw_full_pill_preview(g_cfg, studio_song, pv_x + 8.0f, pv_y + 10.0f, pv_w - 16.0f, 78.0f, 1.0f, !mod_enabled, g_preview_tb_mode);

            // Bottom integrated Dimensions Footer inside Hero Stage
            float df_y = hy + 148.0f;
            if (dark) g_surf.fill_round(cx0 + 2.0f, df_y, cw - 4.0f, 54.0f, 10.0f, 0x12/255.f, 0x16/255.f, 0x20/255.f, 0.96f);
            else      g_surf.fill_round(cx0 + 2.0f, df_y, cw - 4.0f, 54.0f, 10.0f, 0xF5/255.f, 0xF7/255.f, 0xFC/255.f, 0.96f);
            g_surf.line(cx0 + 12.0f, df_y, cx0 + cw - 12.0f, df_y, 1.0f, fg, fg, fg, dark ? 0.09f : 0.09f);
            float dim_w = floorf((cw - 64.0f) / 3.0f);
            draw_stepper(cx0 + 16.0f, df_y + 13.0f, dim_w, 28.0f, L"Altura de la pill", g_cfg.media_tb_height, L" px", ac_r, ac_g, ac_b,
                []() { mutate_media([]() { g_cfg.media_tb_height = std::max(28, g_cfg.media_tb_height - 2); }); },
                []() { mutate_media([]() { g_cfg.media_tb_height = std::min(46, g_cfg.media_tb_height + 2); }); });
            draw_stepper(cx0 + 32.0f + dim_w, df_y + 13.0f, dim_w, 28.0f, L"Margen lateral", g_cfg.media_tb_padding_x, L" px", ac_r, ac_g, ac_b,
                []() { mutate_media([]() { g_cfg.media_tb_padding_x = std::max(2, g_cfg.media_tb_padding_x - 2); }); },
                []() { mutate_media([]() { g_cfg.media_tb_padding_x = std::min(18, g_cfg.media_tb_padding_x + 2); }); });
            draw_stepper(cx0 + 48.0f + dim_w * 2.0f, df_y + 13.0f, dim_w, 28.0f, L"Espacio entre bloques", g_cfg.media_tb_section_gap, L" px", ac_r, ac_g, ac_b,
                []() { mutate_media([]() { g_cfg.media_tb_section_gap = std::max(4, g_cfg.media_tb_section_gap - 2); }); },
                []() { mutate_media([]() { g_cfg.media_tb_section_gap = std::min(20, g_cfg.media_tb_section_gap + 2); }); });

            // --- ROW A: PORTADA (Sky) | TEXTOS Y TIPOGRAFÍA (Violet) (224px) ---
            float ray = hy + hh + gap, rah = 224.0f;

            // Card A1: Portada
            draw_studio_card(cx0, ray, half_w, rah, L"Portada", L"Car\u00e1tula del \u00e1lbum, posici\u00f3n y marco", 0xE8B9, C_SKY[0], C_SKY[1], C_SKY[2]);
            draw_switch(cx0 + half_w - 58.0f, ray + 16.0f, g_cfg.media_tb_show_cover, C_SKY[0], C_SKY[1], C_SKY[2],
                []() { mutate_media([]() { g_cfg.media_tb_show_cover = !g_cfg.media_tb_show_cover; }); });

            float seg_w = std::min(220.0f, half_w - 130.0f);
            g_surf.text(L"Ubicaci\u00f3n", cx0 + 16.0f, ray + 64.0f, half_w - seg_w - 40.0f, 28.0f, 11.4f, 500, 0, fg, fg, fg, 0.82f * dim_a);
            draw_segmented(cx0 + half_w - 16.0f - seg_w, ray + 64.0f, seg_w, 28.0f, C_SKY[0], C_SKY[1], C_SKY[2], {
                { L"Izquierda", g_cfg.media_tb_cover_pos == "left",   []() { mutate_media([]() { g_cfg.media_tb_cover_pos = "left"; }); } },
                { L"Centro",    g_cfg.media_tb_cover_pos == "center", []() { mutate_media([]() { g_cfg.media_tb_cover_pos = "center"; }); } },
                { L"Derecha",   g_cfg.media_tb_cover_pos == "right",  []() { mutate_media([]() { g_cfg.media_tb_cover_pos = "right"; }); } }
            });
            draw_stepper(cx0 + 16.0f, ray + 104.0f, half_w - 32.0f, 28.0f, L"Tama\u00f1o de car\u00e1tula", g_cfg.media_tb_cover_size, L" px", C_SKY[0], C_SKY[1], C_SKY[2],
                []() { mutate_media([]() { g_cfg.media_tb_cover_size = std::max(18, g_cfg.media_tb_cover_size - 2); }); },
                []() { mutate_media([]() { g_cfg.media_tb_cover_size = std::min(40, g_cfg.media_tb_cover_size + 2); }); });
            draw_stepper(cx0 + 16.0f, ray + 142.0f, half_w - 32.0f, 28.0f, L"Redondeo de esquinas", g_cfg.media_tb_cover_radius, L" px", C_SKY[0], C_SKY[1], C_SKY[2],
                []() { mutate_media([]() { g_cfg.media_tb_cover_radius = std::max(0, g_cfg.media_tb_cover_radius - 1); }); },
                []() { mutate_media([]() { g_cfg.media_tb_cover_radius = std::min(20, g_cfg.media_tb_cover_radius + 1); }); });
            g_surf.text(L"Marco de borde alrededor", cx0 + 16.0f, ray + 180.0f, half_w - 90.0f, 24.0f, 11.4f, 500, 0, fg, fg, fg, 0.82f * dim_a);
            draw_switch(cx0 + half_w - 58.0f, ray + 181.0f, g_cfg.media_tb_cover_border, C_SKY[0], C_SKY[1], C_SKY[2],
                []() { mutate_media([]() { g_cfg.media_tb_cover_border = !g_cfg.media_tb_cover_border; }); });

            // Card A2: Textos y Tipografía
            draw_studio_card(col2_x, ray, half_w, rah, L"Textos y Tipograf\u00eda", L"Visibilidad y tama\u00f1os de t\u00edtulo, artista y tiempos", 0xE8D2, C_VIOLET[0], C_VIOLET[1], C_VIOLET[2]);
            float cp_w = floorf((half_w - 32.0f - 16.0f) / 3.0f);
            draw_check_pill(col2_x + 16.0f, ray + 64.0f, cp_w, 28.0f, L"T\u00edtulo", g_cfg.media_tb_show_title, C_VIOLET[0], C_VIOLET[1], C_VIOLET[2],
                []() { mutate_media([]() { g_cfg.media_tb_show_title = !g_cfg.media_tb_show_title; }); });
            draw_check_pill(col2_x + 24.0f + cp_w, ray + 64.0f, cp_w, 28.0f, L"Artista", g_cfg.media_tb_show_artist, C_VIOLET[0], C_VIOLET[1], C_VIOLET[2],
                []() { mutate_media([]() { g_cfg.media_tb_show_artist = !g_cfg.media_tb_show_artist; }); });
            draw_check_pill(col2_x + 32.0f + cp_w * 2.0f, ray + 64.0f, cp_w, 28.0f, L"Tiempos", g_cfg.media_tb_show_time, C_VIOLET[0], C_VIOLET[1], C_VIOLET[2],
                []() { mutate_media([]() { g_cfg.media_tb_show_time = !g_cfg.media_tb_show_time; }); });

            float st2_w = floorf((half_w - 32.0f - 14.0f) * 0.5f);
            draw_stepper(col2_x + 16.0f, ray + 104.0f, st2_w, 28.0f, L"T\u00edtulo", g_cfg.media_tb_title_size, L" px", C_VIOLET[0], C_VIOLET[1], C_VIOLET[2],
                []() { mutate_media([]() { g_cfg.media_tb_title_size = std::max(9, g_cfg.media_tb_title_size - 1); }); },
                []() { mutate_media([]() { g_cfg.media_tb_title_size = std::min(18, g_cfg.media_tb_title_size + 1); }); });
            draw_stepper(col2_x + 30.0f + st2_w, ray + 104.0f, st2_w, 28.0f, L"Artista", g_cfg.media_tb_artist_size, L" px", C_VIOLET[0], C_VIOLET[1], C_VIOLET[2],
                []() { mutate_media([]() { g_cfg.media_tb_artist_size = std::max(8, g_cfg.media_tb_artist_size - 1); }); },
                []() { mutate_media([]() { g_cfg.media_tb_artist_size = std::min(16, g_cfg.media_tb_artist_size + 1); }); });
            draw_stepper(col2_x + 16.0f, ray + 142.0f, st2_w, 28.0f, L"N\u00fameros", g_cfg.media_tb_time_size, L" px", C_VIOLET[0], C_VIOLET[1], C_VIOLET[2],
                []() { mutate_media([]() { g_cfg.media_tb_time_size = std::max(8, g_cfg.media_tb_time_size - 1); }); },
                []() { mutate_media([]() { g_cfg.media_tb_time_size = std::min(15, g_cfg.media_tb_time_size + 1); }); });
            draw_stepper(col2_x + 30.0f + st2_w, ray + 142.0f, st2_w, 28.0f, L"Ancho m\u00e1x.", g_cfg.media_title_max_w, L" px", C_VIOLET[0], C_VIOLET[1], C_VIOLET[2],
                []() { mutate_media([]() { g_cfg.media_title_max_w = std::max(100, g_cfg.media_title_max_w - 20); }); },
                []() { mutate_media([]() { g_cfg.media_title_max_w = std::min(420, g_cfg.media_title_max_w + 20); }); });

            // Recessed live typography readout strip
            if (dark) g_surf.fill_round(col2_x + 16.0f, ray + 180.0f, half_w - 32.0f, 28.0f, 7.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, mod_enabled ? 0.9f : 0.5f);
            else      g_surf.fill_round(col2_x + 16.0f, ray + 180.0f, half_w - 32.0f, 28.0f, 7.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, mod_enabled ? 0.9f : 0.5f);
            wchar_t typ_buf[128];
            swprintf_s(typ_buf, L"Escala actual: T\u00edtulo %d px \u00b7 Artista %d px \u00b7 Reloj %d px", g_cfg.media_tb_title_size, g_cfg.media_tb_artist_size, g_cfg.media_tb_time_size);
            g_surf.text(typ_buf, col2_x + 26.0f, ray + 180.0f, half_w - 52.0f, 28.0f, 10.6f, 500, 0, C_VIOLET[0], C_VIOLET[1], C_VIOLET[2], 0.90f * dim_a);

            // --- ROW B: BOTONES E ICONOS DE LA BARRA (Full Width, Emerald, 230px) ---
            float rby = ray + rah + gap, rbh = 230.0f;
            draw_studio_card(cx0, rby, cw, rbh, L"Botones e Iconos de la Barra",
                L"Reorden\u00e1 los controles, ocult\u00e1 los que no uses y ajust\u00e1 su estilo gr\u00e1fico y tama\u00f1o",
                0xE768, C_GREEN[0], C_GREEN[1], C_GREEN[2]);
            draw_switch(cx0 + cw - 58.0f, rby + 16.0f, g_cfg.media_tb_show_controls, C_GREEN[0], C_GREEN[1], C_GREEN[2],
                []() { mutate_media([]() { g_cfg.media_tb_show_controls = !g_cfg.media_tb_show_controls; }); });

            float left_w = floorf((cw - 56.0f) * 0.55f);
            float right_x = cx0 + 16.0f + left_w + 24.0f;
            float right_w = cw - 32.0f - left_w - 24.0f;
            g_surf.line(cx0 + 16.0f + left_w + 12.0f, rby + 62.0f, cx0 + 16.0f + left_w + 12.0f, rby + rbh - 16.0f, 1.0f, fg, fg, fg, (dark ? 0.09f : 0.09f) * dim_a);

            // Left panel: Interactive Order & Visibility Tiles
            draw_subhdr(cx0 + 16.0f, rby + 62.0f, left_w, L"1. ORDEN Y VISIBILIDAD (CLIC SELECCIONA \u00b7 DOBLE CLIC ACTIVA/OCULTA)", C_GREEN[0], C_GREEN[1], C_GREEN[2]);
            std::string ord = normalized_order(g_cfg.media_tb_btn_order);
            g_order_sel = std::clamp(g_order_sel, 0, (int)ord.size() - 1);
            float tile_gap = 7.0f;
            float tile_w = floorf((left_w - tile_gap * 5.0f) / 6.0f);
            float ix = cx0 + 16.0f, iy = rby + 84.0f;
            for (int k = 0; k < (int)ord.size(); ++k) {
                char code = ord[k];
                bool sel = (k == g_order_sel);
                bool on = is_btn_code_enabled_cfg(g_cfg, code);
                if (sel) {
                    g_surf.fill_round(ix, iy, tile_w, 54.0f, 8.0f, mod_enabled ? C_GREEN[0] : fg, mod_enabled ? C_GREEN[1] : fg, mod_enabled ? C_GREEN[2] : fg, (dark ? 0.22f : 0.16f) * dim_a);
                    g_surf.stroke_round(ix + 0.5f, iy + 0.5f, tile_w - 1.0f, 53.0f, 8.0f, 1.6f, mod_enabled ? C_GREEN[0] : fg, mod_enabled ? C_GREEN[1] : fg, mod_enabled ? C_GREEN[2] : fg, 0.92f * dim_a);
                } else {
                    if (dark) g_surf.fill_round(ix, iy, tile_w, 54.0f, 8.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, mod_enabled ? 0.95f : 0.55f);
                    else      g_surf.fill_round(ix, iy, tile_w, 54.0f, 8.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, mod_enabled ? 0.95f : 0.55f);
                    g_surf.stroke_round(ix + 0.5f, iy + 0.5f, tile_w - 1.0f, 53.0f, 8.0f, 1.0f, fg, fg, fg, (on ? 0.14f : 0.06f) * dim_a);
                }
                // Status dot top-right
                g_surf.fill_circle(ix + tile_w - 9.0f, iy + 9.0f, 3.2f,
                    (on && mod_enabled) ? C_GREEN[0] : fg, (on && mod_enabled) ? C_GREEN[1] : fg, (on && mod_enabled) ? C_GREEN[2] : fg,
                    (on ? 0.96f : 0.20f) * dim_a);
                float ia = (on ? 0.98f : 0.30f) * dim_a;
                g_surf.draw_media_icon(code_to_icon_kind(code), g_cfg.media_tb_icon_style, ix + tile_w * 0.5f, iy + 21.0f, 13.5f,
                    (sel && mod_enabled) ? C_GREEN[0] : fg, (sel && mod_enabled) ? C_GREEN[1] : fg, (sel && mod_enabled) ? C_GREEN[2] : fg, ia,
                    true, 0, code == 'L', C_GREEN[0], C_GREEN[1], C_GREEN[2], dark);
                g_surf.text(code_to_name(code), ix + 2.0f, iy + 34.0f, tile_w - 4.0f, 16.0f, 9.8f, sel ? 700 : 500, 1, fg, fg, fg, ia);
                if (mod_enabled) add_hit(ix, iy, tile_w, 54.0f, [k, code]() {
                    if (g_order_sel == k) mutate_media([code]() { toggle_btn_code(code); g_cfg.media_tb_show_controls = true; });
                    else g_order_sel = k;
                });
                ix += tile_w + tile_gap;
            }

            // Action row below tiles
            char sel_code = ord[g_order_sel];
            bool sel_on = is_btn_code_enabled_cfg(g_cfg, sel_code);
            float act_w = floorf((left_w - 16.0f) / 3.0f);
            draw_chip(cx0 + 16.0f, rby + 150.0f, act_w, 30.0f, L"\u25C0 Mover izquierda", false, [ord]() {
                if (g_order_sel > 0) {
                    std::string n = ord; std::swap(n[g_order_sel], n[g_order_sel - 1]); --g_order_sel;
                    mutate_media([n]() { g_cfg.media_tb_btn_order = n; });
                }
            });
            draw_check_pill(cx0 + 24.0f + act_w, rby + 150.0f, act_w, 30.0f, sel_on ? L"Visible: S\u00ed" : L"Oculto", sel_on, C_GREEN[0], C_GREEN[1], C_GREEN[2], [sel_code]() {
                mutate_media([sel_code]() { toggle_btn_code(sel_code); g_cfg.media_tb_show_controls = true; });
            });
            draw_chip(cx0 + 32.0f + act_w * 2.0f, rby + 150.0f, act_w, 30.0f, L"Mover derecha \u25B6", false, [ord]() {
                if (g_order_sel < (int)ord.size() - 1) {
                    std::string n = ord; std::swap(n[g_order_sel], n[g_order_sel + 1]); ++g_order_sel;
                    mutate_media([n]() { g_cfg.media_tb_btn_order = n; });
                }
            });
            wchar_t sel_hint[128];
            swprintf_s(sel_hint, L"Seleccionado: %s (%s) \u00b7 el punto verde indica los botones visibles en tu barra.",
                       code_to_name(sel_code), sel_on ? L"visible" : L"oculto");
            g_surf.text(sel_hint, cx0 + 16.0f, rby + 192.0f, left_w, 18.0f, 10.6f, 400, 0, fg, fg, fg, sa * dim_a);

            // Right panel: Style + Measures
            draw_subhdr(right_x, rby + 62.0f, right_w, L"2. ESTILO DE \u00cdCONOS", C_GREEN[0], C_GREEN[1], C_GREEN[2]);
            draw_segmented(right_x, rby + 82.0f, right_w, 30.0f, C_GREEN[0], C_GREEN[1], C_GREEN[2], {
                { L"Fluent",   g_cfg.media_tb_icon_style == "fluent",    []() { mutate_media([]() { g_cfg.media_tb_icon_style = "fluent"; }); } },
                { L"S\u00f3lidos", g_cfg.media_tb_icon_style == "filled", []() { mutate_media([]() { g_cfg.media_tb_icon_style = "filled"; }); } },
                { L"Contorno", g_cfg.media_tb_icon_style == "outline",   []() { mutate_media([]() { g_cfg.media_tb_icon_style = "outline"; }); } },
                { L"C\u00e1psula", g_cfg.media_tb_icon_style == "pill-play", []() { mutate_media([]() { g_cfg.media_tb_icon_style = "pill-play"; }); } }
            });
            draw_subhdr(right_x, rby + 122.0f, right_w, L"3. MEDIDAS Y ESPACIADO", C_GREEN[0], C_GREEN[1], C_GREEN[2]);
            draw_stepper(right_x, rby + 140.0f, right_w, 24.0f, L"Tama\u00f1o del \u00edcono", g_cfg.media_tb_icon_size, L" px", C_GREEN[0], C_GREEN[1], C_GREEN[2],
                []() { mutate_media([]() { g_cfg.media_tb_icon_size = std::max(8, g_cfg.media_tb_icon_size - 1); }); },
                []() { mutate_media([]() { g_cfg.media_tb_icon_size = std::min(20, g_cfg.media_tb_icon_size + 1); }); });
            draw_stepper(right_x, rby + 168.0f, right_w, 24.0f, L"Ancho de cada bot\u00f3n", g_cfg.media_tb_btn_box_w, L" px", C_GREEN[0], C_GREEN[1], C_GREEN[2],
                []() { mutate_media([]() { g_cfg.media_tb_btn_box_w = std::max(16, g_cfg.media_tb_btn_box_w - 2); }); },
                []() { mutate_media([]() { g_cfg.media_tb_btn_box_w = std::min(36, g_cfg.media_tb_btn_box_w + 2); }); });
            draw_stepper(right_x, rby + 196.0f, right_w, 24.0f, L"Separaci\u00f3n entre botones", g_cfg.media_tb_btn_gap, L" px", C_GREEN[0], C_GREEN[1], C_GREEN[2],
                []() { mutate_media([]() { g_cfg.media_tb_btn_gap = std::max(0, g_cfg.media_tb_btn_gap - 1); }); },
                []() { mutate_media([]() { g_cfg.media_tb_btn_gap = std::min(12, g_cfg.media_tb_btn_gap + 1); }); });

            // --- ROW C: BARRITA DE DURACIÓN (Cyan) | LETRAS SINCRONIZADAS (Amber) (232px) ---
            float rcy = rby + rbh + gap, rch = 232.0f;

            // Card C1: Barrita de Duración
            draw_studio_card(cx0, rcy, half_w, rch, L"Barrita de Duraci\u00f3n", L"Barra interactiva para adelantar o retroceder", 0xE916, C_CYAN[0], C_CYAN[1], C_CYAN[2]);
            draw_switch(cx0 + half_w - 58.0f, rcy + 16.0f, g_cfg.media_tb_show_progress, C_CYAN[0], C_CYAN[1], C_CYAN[2],
                []() { mutate_media([]() { g_cfg.media_tb_show_progress = !g_cfg.media_tb_show_progress; }); });
            draw_subhdr(cx0 + 16.0f, rcy + 62.0f, half_w - 32.0f, L"UBICACI\u00d3N DE LA BARRA", C_CYAN[0], C_CYAN[1], C_CYAN[2]);
            draw_segmented(cx0 + 16.0f, rcy + 80.0f, half_w - 32.0f, 26.0f, C_CYAN[0], C_CYAN[1], C_CYAN[2], {
                { L"Debajo de botones", g_cfg.media_tb_progress_style == "stacked",     []() { mutate_media([]() { g_cfg.media_tb_progress_style = "stacked"; }); } },
                { L"Arriba de botones", g_cfg.media_tb_progress_style == "stacked-inv", []() { mutate_media([]() { g_cfg.media_tb_progress_style = "stacked-inv"; }); } },
                { L"En l\u00ednea",     g_cfg.media_tb_progress_style == "inline",      []() { mutate_media([]() { g_cfg.media_tb_progress_style = "inline"; }); } }
            });
            draw_segmented(cx0 + 16.0f, rcy + 112.0f, half_w - 32.0f, 26.0f, C_CYAN[0], C_CYAN[1], C_CYAN[2], {
                { L"Borde inferior de la pill", g_cfg.media_tb_progress_style == "bottom", []() { mutate_media([]() { g_cfg.media_tb_progress_style = "bottom"; }); } },
                { L"Borde superior de la pill", g_cfg.media_tb_progress_style == "top",    []() { mutate_media([]() { g_cfg.media_tb_progress_style = "top"; }); } }
            });
            g_surf.text(L"Mostrar bolita indicadora (thumb)", cx0 + 16.0f, rcy + 148.0f, half_w - 90.0f, 24.0f, 11.4f, 500, 0, fg, fg, fg, 0.82f * dim_a);
            draw_switch(cx0 + half_w - 58.0f, rcy + 149.0f, g_cfg.media_tb_progress_thumb, C_CYAN[0], C_CYAN[1], C_CYAN[2],
                []() { mutate_media([]() { g_cfg.media_tb_progress_thumb = !g_cfg.media_tb_progress_thumb; }); });
            draw_stepper(cx0 + 16.0f, rcy + 184.0f, st2_w, 28.0f, L"Ancho", g_cfg.media_tb_progress_width, L" px", C_CYAN[0], C_CYAN[1], C_CYAN[2],
                []() { mutate_media([]() { g_cfg.media_tb_progress_width = std::max(44, g_cfg.media_tb_progress_width - 12); }); },
                []() { mutate_media([]() { g_cfg.media_tb_progress_width = std::min(280, g_cfg.media_tb_progress_width + 12); }); });
            draw_stepper(cx0 + 30.0f + st2_w, rcy + 184.0f, st2_w, 28.0f, L"Grosor", g_cfg.media_tb_progress_h, L" px", C_CYAN[0], C_CYAN[1], C_CYAN[2],
                []() { mutate_media([]() { g_cfg.media_tb_progress_h = std::max(1, g_cfg.media_tb_progress_h - 1); }); },
                []() { mutate_media([]() { g_cfg.media_tb_progress_h = std::min(10, g_cfg.media_tb_progress_h + 1); }); });

            // Card C2: Letras Sincronizadas
            draw_studio_card(col2_x, rcy, half_w, rch, L"Letras Sincronizadas", L"Subt\u00edtulos .lrc en tiempo real v\u00eda LRCLIB", 0xE8D6, C_AMBER[0], C_AMBER[1], C_AMBER[2]);
            draw_subhdr(col2_x + 16.0f, rcy + 62.0f, half_w - 32.0f, L"D\u00d3NDE MOSTRAR LAS LETRAS", C_AMBER[0], C_AMBER[1], C_AMBER[2]);
            draw_segmented(col2_x + 16.0f, rcy + 80.0f, half_w - 32.0f, 28.0f, C_AMBER[0], C_AMBER[1], C_AMBER[2], {
                { L"A la izquierda", g_cfg.media_lyrics_mode == "left",       []() { mutate_media([]() { g_cfg.media_lyrics_mode = "left"; }); } },
                { L"Solo visor",     g_cfg.media_lyrics_mode == "popup-only", []() { mutate_media([]() { g_cfg.media_lyrics_mode = "popup-only"; }); } },
                { L"Apagadas",       g_cfg.media_lyrics_mode == "off",        []() { mutate_media([]() { g_cfg.media_lyrics_mode = "off"; }); } }
            });
            g_surf.text(L"Permitir dos renglones de letra", col2_x + 16.0f, rcy + 120.0f, half_w - 90.0f, 24.0f, 11.4f, 500, 0, fg, fg, fg, 0.82f * dim_a);
            draw_switch(col2_x + half_w - 58.0f, rcy + 121.0f, g_cfg.media_lyrics_two_lines, C_AMBER[0], C_AMBER[1], C_AMBER[2],
                []() { g_cfg.media_lyrics_two_lines = !g_cfg.media_lyrics_two_lines; save_live(); });
            draw_stepper(col2_x + 16.0f, rcy + 152.0f, half_w - 32.0f, 28.0f, L"Adelanto de sincron\u00eda", g_cfg.media_lyrics_offset_ms, L" ms", C_AMBER[0], C_AMBER[1], C_AMBER[2],
                []() { g_cfg.media_lyrics_offset_ms = std::max(-1500, g_cfg.media_lyrics_offset_ms - 50); save_live(); },
                []() { g_cfg.media_lyrics_offset_ms = std::min(1500, g_cfg.media_lyrics_offset_ms + 50); save_live(); });
            draw_stepper(col2_x + 16.0f, rcy + 188.0f, half_w - 32.0f, 28.0f, L"Ancho de caja de letras", g_cfg.media_lyrics_width, L" px", C_AMBER[0], C_AMBER[1], C_AMBER[2],
                []() { mutate_media([]() { g_cfg.media_lyrics_width = std::max(100, g_cfg.media_lyrics_width - 16); }); },
                []() { mutate_media([]() { g_cfg.media_lyrics_width = std::min(280, g_cfg.media_lyrics_width + 16); }); });

            // --- ROW D: VISUALIZADOR DE AUDIO FFT (Full Width, Pink, 226px, LIVE MINI PREVIEWS!) ---
            float rdy = rcy + rch + gap, rdh = 226.0f;
            draw_studio_card(cx0, rdy, cw, rdh, L"Visualizador de Audio FFT (WASAPI)",
                L"8 estilos en tiempo real inspirados en Monstercat, Cavasik, VisBubble y vis_taskbar",
                0xE9D9, C_PINK[0], C_PINK[1], C_PINK[2]);
            draw_switch(cx0 + cw - 58.0f, rdy + 16.0f, g_cfg.media_show_wave, C_PINK[0], C_PINK[1], C_PINK[2],
                []() { mutate_media([]() { g_cfg.media_show_wave = !g_cfg.media_show_wave; }); });

            struct VizOpt { const char *val; const wchar_t *lbl; };
            static const VizOpt kVizStyles[8] = {
                { "mirror", L"Mirror" }, { "monstercat", L"Monstercat" }, { "wave", L"Onda" }, { "dots", L"Puntos" },
                { "blocks", L"LED EQ" }, { "spine", L"Spine" }, { "ring", L"Anillo" }, { "spectrum", L"Centro" }
            };
            static const float kMiniV[16] = { 0.42f, 0.84f, 0.96f, 0.65f, 0.90f, 0.54f, 0.78f, 0.98f, 0.62f, 0.74f, 0.48f, 0.86f, 0.58f, 0.40f, 0.32f, 0.25f };
            static const float kMiniP[16] = { 0.60f, 0.96f, 1.00f, 0.82f, 0.98f, 0.72f, 0.92f, 1.00f, 0.80f, 0.88f, 0.66f, 0.96f, 0.74f, 0.56f, 0.48f, 0.40f };

            float vx = cx0 + 16.0f;
            float v_gap = 8.0f;
            float vw_tile = floorf((cw - 32.0f - v_gap * 7.0f) / 8.0f);
            for (int vi = 0; vi < 8; ++vi) {
                std::string sval = kVizStyles[vi].val;
                bool sel = (g_cfg.media_wave_style == sval);
                if (sel) {
                    g_surf.fill_round(vx, rdy + 64.0f, vw_tile, 74.0f, 8.0f, mod_enabled ? C_PINK[0] : fg, mod_enabled ? C_PINK[1] : fg, mod_enabled ? C_PINK[2] : fg, (dark ? 0.20f : 0.14f) * dim_a);
                    g_surf.stroke_round(vx + 0.5f, rdy + 64.5f, vw_tile - 1.0f, 73.0f, 8.0f, 1.6f, mod_enabled ? C_PINK[0] : fg, mod_enabled ? C_PINK[1] : fg, mod_enabled ? C_PINK[2] : fg, 0.92f * dim_a);
                } else {
                    if (dark) g_surf.fill_round(vx, rdy + 64.0f, vw_tile, 74.0f, 8.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, mod_enabled ? 0.96f : 0.55f);
                    else      g_surf.fill_round(vx, rdy + 64.0f, vw_tile, 74.0f, 8.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, mod_enabled ? 0.96f : 0.55f);
                    g_surf.stroke_round(vx + 0.5f, rdy + 64.5f, vw_tile - 1.0f, 73.0f, 8.0f, 1.0f, fg, fg, fg, 0.10f * dim_a);
                }
                // Live miniature preview of THIS exact visualizer style inside the tile!
                g_surf.draw_visualizer(sval, kMiniV, kMiniP, 16, 10,
                    vx + 8.0f, rdy + 72.0f, vw_tile - 16.0f, 38.0f, 2.5f, true,
                    (sel && mod_enabled) ? C_PINK[0] : fg, (sel && mod_enabled) ? C_PINK[1] : fg, (sel && mod_enabled) ? C_PINK[2] : fg,
                    (sel ? 0.98f : 0.62f) * dim_a);
                g_surf.text(kVizStyles[vi].lbl, vx + 2.0f, rdy + 114.0f, vw_tile - 4.0f, 18.0f, 10.5f, sel ? 700 : 500, 1,
                    sel ? (mod_enabled ? C_PINK[0] : fg) : fg, sel ? (mod_enabled ? C_PINK[1] : fg) : fg, sel ? (mod_enabled ? C_PINK[2] : fg) : fg,
                    (sel ? 0.99f : 0.78f) * dim_a);
                if (mod_enabled) add_hit(vx, rdy + 64.0f, vw_tile, 74.0f, [sval]() {
                    mutate_media([sval]() { g_cfg.media_wave_style = sval; g_cfg.media_show_wave = true; });
                });
                vx += vw_tile + v_gap;
            }

            // Visualizer bottom bar: Posición + Picos + Bandas + Ancho + Grosor
            float vby = rdy + 152.0f;
            float pos_w = std::min(270.0f, cw * 0.31f);
            draw_segmented(cx0 + 16.0f, vby, pos_w, 30.0f, C_PINK[0], C_PINK[1], C_PINK[2], {
                { L"Derecha",    g_cfg.media_wave_pos == "right",  []() { mutate_media([]() { g_cfg.media_wave_pos = "right"; }); } },
                { L"Izquierda",  g_cfg.media_wave_pos == "left",   []() { mutate_media([]() { g_cfg.media_wave_pos = "left"; }); } },
                { L"Fondo pill", g_cfg.media_wave_pos == "behind", []() { mutate_media([]() { g_cfg.media_wave_pos = "behind"; }); } }
            });
            float pk_x = cx0 + 26.0f + pos_w;
            draw_check_pill(pk_x, vby, 82.0f, 30.0f, L"Picos", g_cfg.media_wave_peaks, C_PINK[0], C_PINK[1], C_PINK[2],
                []() { mutate_media([]() { g_cfg.media_wave_peaks = !g_cfg.media_wave_peaks; }); });

            float rem_x = pk_x + 94.0f;
            float rem_w = (cx0 + cw - 16.0f) - rem_x;
            float vst_w = floorf((rem_w - 20.0f) / 3.0f);
            draw_stepper(rem_x, vby + 1.0f, vst_w, 28.0f, L"Bandas", g_cfg.media_wave_bands, L"", C_PINK[0], C_PINK[1], C_PINK[2],
                []() { mutate_media([]() { g_cfg.media_wave_bands = std::max(6, g_cfg.media_wave_bands - 1); }); },
                []() { mutate_media([]() { g_cfg.media_wave_bands = std::min(16, g_cfg.media_wave_bands + 1); }); });
            draw_stepper(rem_x + vst_w + 10.0f, vby + 1.0f, vst_w, 28.0f, L"Ancho", g_cfg.media_wave_width, L" px", C_PINK[0], C_PINK[1], C_PINK[2],
                []() { mutate_media([]() { g_cfg.media_wave_width = std::max(32, g_cfg.media_wave_width - 8); }); },
                []() { mutate_media([]() { g_cfg.media_wave_width = std::min(120, g_cfg.media_wave_width + 8); }); });
            draw_stepper(rem_x + (vst_w + 10.0f) * 2.0f, vby + 1.0f, vst_w, 28.0f, L"Grosor", g_cfg.media_wave_bar_w, L" px", C_PINK[0], C_PINK[1], C_PINK[2],
                []() { mutate_media([]() { g_cfg.media_wave_bar_w = std::max(2, g_cfg.media_wave_bar_w - 1); }); },
                []() { mutate_media([]() { g_cfg.media_wave_bar_w = std::min(6, g_cfg.media_wave_bar_w + 1); }); });
            g_surf.text(L"Tip: prob\u00e1 \"Fondo pill\" con Onda o Spine para efecto ambiental detr\u00e1s de los controles (estilo vis_taskbar / cava-bg).",
                cx0 + 16.0f, rdy + 194.0f, cw - 32.0f, 18.0f, 10.5f, 400, 0, fg, fg, fg, sa * dim_a);

            // --- ROW E: ESTUDIO DE COLORES (Full Width, Coral, 240px, LIVE COLOR DOTS!) ---
            float rey = rdy + rdh + gap, reh = 240.0f;
            draw_studio_card(cx0, rey, cw, reh, L"Estudio de Colores",
                L"Aplic\u00e1 el color de la portada, el de Windows o un color fijo \u2014 de forma global o elemento por elemento",
                0xE790, C_CORAL[0], C_CORAL[1], C_CORAL[2]);

            // Resolve live indicator color for each of the 9 targets so user sees its active color right on the tab!
            float s_alb_r = 0.22f, s_alb_g = 0.74f, s_alb_b = 0.97f;
            cfg::Settings::parse_hex_color(studio_song.c1, s_alb_r, s_alb_g, s_alb_b);
            auto dot_color_for = [&](int ti, float &dr, float &dg, float &db) {
                auto mode_for = [&]() -> std::string {
                    switch (ti) {
                    case 0: return g_cfg.accent_mode;
                    case 1: return g_cfg.media_tb_text_color_mode;
                    case 2: return g_cfg.media_tb_icon_color_mode;
                    case 3: return g_cfg.media_tb_active_color_mode;
                    case 4: return g_cfg.media_tb_prog_fg_mode;
                    case 5: return g_cfg.media_tb_prog_bg_mode;
                    case 6: return g_cfg.media_tb_bg_mode;
                    case 7: return g_cfg.media_tb_wave_color_mode;
                    case 8: return g_cfg.media_tb_lyrics_color_mode;
                    }
                    return "global";
                };
                auto hex_for = [&]() -> std::string {
                    switch (ti) {
                    case 0: return g_cfg.accent_hex;
                    case 1: return g_cfg.media_tb_text_color_hex;
                    case 2: return g_cfg.media_tb_icon_color_hex;
                    case 3: return g_cfg.media_tb_active_color_hex;
                    case 4: return g_cfg.media_tb_prog_fg_hex;
                    case 5: return g_cfg.media_tb_prog_bg_hex;
                    case 6: return g_cfg.media_tb_bg_hex;
                    case 7: return g_cfg.media_tb_wave_color_hex;
                    case 8: return g_cfg.media_tb_lyrics_color_hex;
                    }
                    return "";
                };
                std::string m = mode_for();
                std::string h = hex_for();
                if (m == "album" || m == "album-shared") { dr = s_alb_r; dg = s_alb_g; db = s_alb_b; return; }
                if (m == "windows") { dr = g_theme.win_ar; dg = g_theme.win_ag; db = g_theme.win_ab; return; }
                if (m == "custom" && cfg::Settings::parse_hex_color(h, dr, dg, db)) return;
                if ((ti == 3 || ti == 4) && !h.empty() && cfg::Settings::parse_hex_color(h, dr, dg, db)) return;
                if (m == "auto" || m == "transparent" || m == "pill") { dr = fg; dg = fg; db = fg; return; }
                dr = ac_r; dg = ac_g; db = ac_b;
            };

            draw_subhdr(cx0 + 16.0f, rey + 62.0f, cw - 32.0f, L"1. ELEG\u00cd QU\u00c9 ELEMENTO QUER\u00c9S PINTAR (EL PUNTO MUESTRA SU COLOR ACTUAL)", C_CORAL[0], C_CORAL[1], C_CORAL[2]);
            static const wchar_t *kColTargets[9] = { L"Global", L"Textos", L"Iconos", L"Activos", L"Barra", L"Pista", L"Caja", L"Onda FFT", L"Letras" };
            float ct_gap = 6.0f;
            float ct_w = floorf((cw - 32.0f - ct_gap * 8.0f) / 9.0f);
            float ctx = cx0 + 16.0f;
            for (int ti = 0; ti < 9; ++ti) {
                bool sel = (g_color_target == ti);
                float dr = 1, dg = 1, db = 1;
                dot_color_for(ti, dr, dg, db);
                if (sel) {
                    g_surf.fill_round(ctx, rey + 80.0f, ct_w, 28.0f, 7.0f, mod_enabled ? C_CORAL[0] : fg, mod_enabled ? C_CORAL[1] : fg, mod_enabled ? C_CORAL[2] : fg, (dark ? 0.24f : 0.16f) * dim_a);
                    g_surf.stroke_round(ctx + 0.5f, rey + 80.5f, ct_w - 1.0f, 27.0f, 7.0f, 1.5f, mod_enabled ? C_CORAL[0] : fg, mod_enabled ? C_CORAL[1] : fg, mod_enabled ? C_CORAL[2] : fg, 0.92f * dim_a);
                } else {
                    if (dark) g_surf.fill_round(ctx, rey + 80.0f, ct_w, 28.0f, 7.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, mod_enabled ? 0.96f : 0.55f);
                    else      g_surf.fill_round(ctx, rey + 80.0f, ct_w, 28.0f, 7.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, mod_enabled ? 0.96f : 0.55f);
                    g_surf.stroke_round(ctx + 0.5f, rey + 80.5f, ct_w - 1.0f, 27.0f, 7.0f, 1.0f, fg, fg, fg, 0.11f * dim_a);
                }
                g_surf.fill_circle(ctx + 11.0f, rey + 94.0f, 4.2f, mod_enabled ? dr : fg, mod_enabled ? dg : fg, mod_enabled ? db : fg, 0.96f * dim_a);
                g_surf.stroke_circle(ctx + 11.0f, rey + 94.0f, 4.2f, 0.8f, fg, fg, fg, 0.28f * dim_a);
                g_surf.text(kColTargets[ti], ctx + 18.0f, rey + 80.0f, ct_w - 20.0f, 28.0f, 10.4f, sel ? 700 : 500, 0, fg, fg, fg, (sel ? 0.99f : 0.78f) * dim_a);
                if (mod_enabled) add_hit(ctx, rey + 80.0f, ct_w, 28.0f, [ti]() { g_color_target = ti; });
                ctx += ct_w + ct_gap;
            }

            auto get_cur_mode = [&]() -> std::string {
                switch (g_color_target) {
                case 0: return g_cfg.accent_mode;
                case 1: return g_cfg.media_tb_text_color_mode;
                case 2: return g_cfg.media_tb_icon_color_mode;
                case 3: return g_cfg.media_tb_active_color_mode;
                case 4: return g_cfg.media_tb_prog_fg_mode;
                case 5: return g_cfg.media_tb_prog_bg_mode;
                case 6: return g_cfg.media_tb_bg_mode;
                case 7: return g_cfg.media_tb_wave_color_mode;
                case 8: return g_cfg.media_tb_lyrics_color_mode;
                }
                return "global";
            };
            auto set_cur_mode = [&](const std::string &m) {
                mutate_media([m]() {
                    switch (g_color_target) {
                    case 0: g_cfg.accent_mode = m; break;
                    case 1: g_cfg.media_tb_text_color_mode = m; break;
                    case 2: g_cfg.media_tb_icon_color_mode = m; break;
                    case 3: g_cfg.media_tb_active_color_mode = m; if (m != "custom") g_cfg.media_tb_active_color_hex.clear(); break;
                    case 4: g_cfg.media_tb_prog_fg_mode = m; if (m != "custom") g_cfg.media_tb_prog_fg_hex.clear(); break;
                    case 5: g_cfg.media_tb_prog_bg_mode = m; if (m != "custom") g_cfg.media_tb_prog_bg_hex.clear(); break;
                    case 6: g_cfg.media_tb_bg_mode = m; break;
                    case 7: g_cfg.media_tb_wave_color_mode = m; break;
                    case 8: g_cfg.media_tb_lyrics_color_mode = m; break;
                    }
                });
            };
            auto get_cur_hex = [&]() -> std::string {
                switch (g_color_target) {
                case 0: return g_cfg.accent_hex;
                case 1: return g_cfg.media_tb_text_color_hex;
                case 2: return g_cfg.media_tb_icon_color_hex;
                case 3: return g_cfg.media_tb_active_color_hex;
                case 4: return g_cfg.media_tb_prog_fg_hex;
                case 5: return g_cfg.media_tb_prog_bg_hex;
                case 6: return g_cfg.media_tb_bg_hex;
                case 7: return g_cfg.media_tb_wave_color_hex;
                case 8: return g_cfg.media_tb_lyrics_color_hex;
                }
                return "";
            };
            auto set_cur_hex = [&](const std::string &h) {
                mutate_media([h]() {
                    switch (g_color_target) {
                    case 0: g_cfg.accent_hex = h; g_cfg.accent_mode = "custom"; break;
                    case 1: g_cfg.media_tb_text_color_hex = h; g_cfg.media_tb_text_color_mode = "custom"; break;
                    case 2: g_cfg.media_tb_icon_color_hex = h; g_cfg.media_tb_icon_color_mode = "custom"; break;
                    case 3: g_cfg.media_tb_active_color_hex = h; g_cfg.media_tb_active_color_mode = "custom"; break;
                    case 4: g_cfg.media_tb_prog_fg_hex = h; g_cfg.media_tb_prog_fg_mode = "custom"; break;
                    case 5: g_cfg.media_tb_prog_bg_hex = h; g_cfg.media_tb_prog_bg_mode = "custom"; break;
                    case 6: g_cfg.media_tb_bg_hex = h; g_cfg.media_tb_bg_mode = "custom"; break;
                    case 7: g_cfg.media_tb_wave_color_hex = h; g_cfg.media_tb_wave_color_mode = "custom"; break;
                    case 8: g_cfg.media_tb_lyrics_color_hex = h; g_cfg.media_tb_lyrics_color_mode = "custom"; break;
                    }
                });
            };

            wchar_t src_hdr[96];
            swprintf_s(src_hdr, L"2. FUENTE DE COLOR PARA \"%s\"", kColTargets[g_color_target]);
            draw_subhdr(cx0 + 16.0f, rey + 118.0f, cw - 32.0f, src_hdr, C_CORAL[0], C_CORAL[1], C_CORAL[2]);

            std::string cur_m = get_cur_mode();
            std::vector<SegItem> src_segs;
            if (g_color_target == 0) {
                src_segs.push_back({ L"Color de Portada", cur_m == "album-shared", [=]() { set_cur_mode("album-shared"); } });
                src_segs.push_back({ L"Color de Windows", cur_m == "windows",      [=]() { set_cur_mode("windows"); } });
                src_segs.push_back({ L"Color Fijo",       cur_m == "custom",       [=]() { set_cur_mode("custom"); } });
            } else if (g_color_target == 6) {
                src_segs.push_back({ L"Transparente",     cur_m == "transparent", [=]() { set_cur_mode("transparent"); } });
                src_segs.push_back({ L"C\u00e1psula",     cur_m == "pill",        [=]() { set_cur_mode("pill"); } });
                src_segs.push_back({ L"Color de Portada", cur_m == "album",       [=]() { set_cur_mode("album"); } });
                src_segs.push_back({ L"Color de Windows", cur_m == "windows",     [=]() { set_cur_mode("windows"); } });
                src_segs.push_back({ L"Color Fijo",       cur_m == "custom",      [=]() { set_cur_mode("custom"); } });
            } else {
                src_segs.push_back({ L"Seguir Global",    cur_m == "global" || cur_m == "accent", [=]() { set_cur_mode("global"); } });
                if (g_color_target == 1 || g_color_target == 2 || g_color_target == 5) {
                    src_segs.push_back({ L"Autom\u00e1tico", cur_m == "auto", [=]() { set_cur_mode("auto"); } });
                }
                src_segs.push_back({ L"Color de Portada", cur_m == "album",   [=]() { set_cur_mode("album"); } });
                src_segs.push_back({ L"Color de Windows", cur_m == "windows", [=]() { set_cur_mode("windows"); } });
                src_segs.push_back({ L"Color Fijo",       cur_m == "custom",  [=]() { set_cur_mode("custom"); } });
            }
            draw_segmented(cx0 + 16.0f, rey + 136.0f, cw - 32.0f, 30.0f, C_CORAL[0], C_CORAL[1], C_CORAL[2], src_segs);

            draw_subhdr(cx0 + 16.0f, rey + 176.0f, cw - 32.0f, L"3. PALETA R\u00c1PIDA (CLIC APLICA COLOR FIJO AL INSTANTE)", C_CORAL[0], C_CORAL[1], C_CORAL[2]);
            static const char *kSwatches[14] = {
                "#FFFFFF", "#000000", "#2A2A2A", "#696969", "#1DB954", "#1E90FF", "#38BDF8",
                "#1ECEFF", "#A78BFA", "#7A28CB", "#FF6790", "#FF8AE6", "#E64848", "#FABD2F"
            };
            std::string cur_h = get_cur_hex();
            float swx = cx0 + 16.0f, swy = rey + 194.0f;
            float sw_sz = floorf((cw - 32.0f - 13.0f * 7.0f) / 14.0f);
            for (int si = 0; si < 14; ++si) {
                float cr = 1, cg = 1, cb = 1;
                cfg::Settings::parse_hex_color(kSwatches[si], cr, cg, cb);
                bool sel = (cur_m == "custom") && (_stricmp(cur_h.c_str(), kSwatches[si]) == 0);
                g_surf.fill_round(swx, swy, sw_sz, 28.0f, 7.0f, mod_enabled ? cr : 0.45f, mod_enabled ? cg : 0.45f, mod_enabled ? cb : 0.45f, (sel ? 1.0f : 0.88f) * dim_a);
                g_surf.stroke_round(swx + 0.5f, swy + 0.5f, sw_sz - 1.0f, 27.0f, 7.0f, sel ? 2.4f : 1.0f,
                    sel ? 1.0f : fg, sel ? 1.0f : fg, sel ? 1.0f : fg, (sel ? 0.98f : 0.18f) * dim_a);
                std::string hex_val = kSwatches[si];
                if (mod_enabled) add_hit(swx, swy, sw_sz, 28.0f, [set_cur_hex, hex_val]() { set_cur_hex(hex_val); });
                swx += sw_sz + 7.0f;
            }

            // --- ROW F: CAJA Y FONDO (Indigo) | VISOR EMERGENTE (Teal) (196px) ---
            float rfy = rey + reh + gap, rfh = 196.0f;

            // Card F1: Caja y Fondo
            draw_studio_card(cx0, rfy, half_w, rfh, L"Caja y Fondo de la Pill", L"Superficie detr\u00e1s del widget en la taskbar", 0xE74C, C_INDIGO[0], C_INDIGO[1], C_INDIGO[2]);
            draw_subhdr(cx0 + 16.0f, rfy + 62.0f, half_w - 32.0f, L"ESTILO DE FONDO", C_INDIGO[0], C_INDIGO[1], C_INDIGO[2]);
            draw_segmented(cx0 + 16.0f, rfy + 80.0f, half_w - 32.0f, 28.0f, C_INDIGO[0], C_INDIGO[1], C_INDIGO[2], {
                { L"Transparente", g_cfg.media_tb_bg_mode == "transparent", []() { mutate_media([]() { g_cfg.media_tb_bg_mode = "transparent"; }); } },
                { L"C\u00e1psula", g_cfg.media_tb_bg_mode == "pill",        []() { mutate_media([]() { g_cfg.media_tb_bg_mode = "pill"; }); } },
                { L"Portada",      g_cfg.media_tb_bg_mode == "album",       []() { mutate_media([]() { g_cfg.media_tb_bg_mode = "album"; }); } },
                { L"Color fijo",   g_cfg.media_tb_bg_mode == "custom",      []() { mutate_media([]() { g_cfg.media_tb_bg_mode = "custom"; g_color_target = 6; }); } }
            });
            draw_stepper(cx0 + 16.0f, rfy + 118.0f, half_w - 32.0f, 28.0f, L"Opacidad del fondo", (int)lroundf(g_cfg.media_tb_bg_opacity * 100.0f), L"%", C_INDIGO[0], C_INDIGO[1], C_INDIGO[2],
                []() { mutate_media([]() { g_cfg.media_tb_bg_opacity = std::max(0.15f, g_cfg.media_tb_bg_opacity - 0.10f); }); },
                []() { mutate_media([]() { g_cfg.media_tb_bg_opacity = std::min(1.0f, g_cfg.media_tb_bg_opacity + 0.10f); }); });
            g_surf.text(L"Mostrar borde fino alrededor", cx0 + 16.0f, rfy + 156.0f, half_w - 90.0f, 24.0f, 11.4f, 500, 0, fg, fg, fg, 0.82f * dim_a);
            draw_switch(cx0 + half_w - 58.0f, rfy + 157.0f, g_cfg.media_tb_border, C_INDIGO[0], C_INDIGO[1], C_INDIGO[2],
                []() { mutate_media([]() { g_cfg.media_tb_border = !g_cfg.media_tb_border; }); });

            // Card F2: Visor Emergente y Comportamiento
            draw_studio_card(col2_x, rfy, half_w, rfh, L"Visor Emergente y Conducta", L"Panel que se abre al hacer clic en la pill", 0xE8A7, C_TEAL[0], C_TEAL[1], C_TEAL[2]);
            draw_subhdr(col2_x + 16.0f, rfy + 62.0f, half_w - 32.0f, L"DISE\u00d1O DEL VISOR", C_TEAL[0], C_TEAL[1], C_TEAL[2]);
            draw_segmented(col2_x + 16.0f, rfy + 80.0f, half_w - 32.0f, 28.0f, C_TEAL[0], C_TEAL[1], C_TEAL[2], {
                { L"Cover Bleed", g_cfg.media_popup_style == "cover-bleed",   []() { mutate_media([]() { g_cfg.media_popup_style = "cover-bleed"; }); } },
                { L"Tarjeta",     g_cfg.media_popup_style == "smooth-card",   []() { mutate_media([]() { g_cfg.media_popup_style = "smooth-card"; }); } },
                { L"Compacto",    g_cfg.media_popup_style == "compact-strip", []() { mutate_media([]() { g_cfg.media_popup_style = "compact-strip"; }); } }
            });
            g_surf.text(L"Crossfade suave al cambiar portada", col2_x + 16.0f, rfy + 116.0f, half_w - 90.0f, 22.0f, 11.4f, 500, 0, fg, fg, fg, 0.82f * dim_a);
            draw_switch(col2_x + half_w - 58.0f, rfy + 116.0f, g_cfg.media_art_crossfade, C_TEAL[0], C_TEAL[1], C_TEAL[2],
                []() { g_cfg.media_art_crossfade = !g_cfg.media_art_crossfade; save_live(); });
            g_surf.text(L"Ocultar en pantalla completa (juegos/videos)", col2_x + 16.0f, rfy + 144.0f, half_w - 90.0f, 22.0f, 11.4f, 500, 0, fg, fg, fg, 0.82f * dim_a);
            draw_switch(col2_x + half_w - 58.0f, rfy + 144.0f, g_cfg.media_hide_fullscreen, C_TEAL[0], C_TEAL[1], C_TEAL[2],
                []() { g_cfg.media_hide_fullscreen = !g_cfg.media_hide_fullscreen; save_live(); });
            g_surf.text(L"Abrir visor con teclas multimedia", col2_x + 16.0f, rfy + 170.0f, half_w - 90.0f, 22.0f, 11.4f, 500, 0, fg, fg, fg, 0.82f * dim_a);
            draw_switch(col2_x + half_w - 58.0f, rfy + 170.0f, g_cfg.media_auto_popup, C_TEAL[0], C_TEAL[1], C_TEAL[2],
                []() { g_cfg.media_auto_popup = !g_cfg.media_auto_popup; save_live(); });
        } else {
            // ==================== TEMAS A-Z GALLERY (RESPONSIVE 2 OR 3 COLUMNS!) ====================
            float cy = base_y + 142.0f;
            static const wchar_t *kCats[6] = { L"Todos", L"AudioBand", L"Spotify", L"Minimal", L"Plasma", L"M\u00edos" };
            float fx = cx0;
            for (int ci = 0; ci < 6; ++ci) {
                float fw = g_surf.measure(kCats[ci], 11.0f, 600) + 22.0f;
                draw_chip(fx, cy, fw, 28.0f, kCats[ci], g_theme_cat == ci, [ci]() {
                    g_theme_cat = ci; g_scroll = 0.0f; g_scroll_vis.snap(0.0f); rebuild_layout();
                });
                fx += fw + 7.0f;
            }
            float fl_w = 82.0f, gh_w = 114.0f;
            float fl_x = cx0 + cw - fl_w, gh_x = fl_x - gh_w - 8.0f;
            draw_chip(gh_x, cy, gh_w, 28.0f, g_comm_fetching.load() ? L"Cargando\u2026" : L"Sync GitHub", false, []() { start_community_sync(); });
            draw_chip(fl_x, cy, fl_w, 28.0f, L"Carpeta", false, []() { ShellExecuteW(nullptr, L"open", themes::themes_dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); });

            wchar_t cnt_lbl[160];
            swprintf_s(cnt_lbl, L"%zu temas ordenados A\u2013Z \u00b7 aplic\u00e1 cualquiera y despu\u00e9s ajustalo a tu gusto en Estudio Visual", g_filtered_themes.size());
            g_surf.text(cnt_lbl, cx0 + 2.0f, cy + 36.0f, cw, 18.0f, 11.0f, 400, 0, fg, fg, fg, sa * dim_a);

            int tcols = theme_grid_cols();
            float gy = cy + 60.0f, gap = 14.0f;
            float card_w = floorf((cw - gap * (float)(tcols - 1)) / (float)tcols), card_h = 164.0f;
            for (int idx = 0; idx < (int)g_filtered_themes.size(); ++idx) {
                int ti = g_filtered_themes[idx];
                int col = idx % tcols, row = idx / tcols;
                draw_theme_card(ti, cx0 + col * (card_w + gap), gy + row * (card_h + gap), card_w, card_h, mod_enabled);
            }
        }
    }
    // ==================== SEC 6: BUGS E IDEAS ====================
    else if (!searching && g_sec == 6) {
        float y = base_y + 12.0f;
        g_surf.fill_round(cx0, y, cw, 78.0f, 10.0f, ac_r, ac_g, ac_b, dark ? 0.12f : 0.08f);
        g_surf.stroke_round(cx0 + 0.5f, y + 0.5f, cw - 1.0f, 77.0f, 10.0f, 1.2f, ac_r, ac_g, ac_b, 0.35f);
        g_surf.icon_shield(cx0 + 28.0f, y + 39.0f, 24.0f, ac_r, ac_g, ac_b, 0.96f);
        g_surf.text(L"Privacidad garantizada \u00b7 0% telemetr\u00eda ni rastreo", cx0 + 56.0f, y + 13.0f, cw - 72.0f, 22.0f, 14.0f, 700, 0, fg, fg, fg, 0.98f);
        g_surf.text_wrap(L"cplusplushell nunca recolecta datos personales, telemetr\u00eda, logs ni capturas en segundo plano. Estos botones solo abren el formulario oficial de GitHub Issues en tu navegador para que vos elijas exactamente qu\u00e9 compartir.",
            cx0 + 56.0f, y + 36.0f, cw - 72.0f, 34.0f, 11.2f, 400, 0, 14.5f, fg, fg, fg, sa);
        y += 94.0f;

        float half_w = floorf((cw - 14.0f) * 0.5f);
        auto draw_issue_card = [&](float x, const wchar_t *title, const wchar_t *desc, const wchar_t *btn_lbl, bool primary, std::function<void()> fn) {
            fill_elevated_card(x, y, half_w, 128.0f, 10.0f, ac_r, ac_g, ac_b, false);
            g_surf.text(title, x + 16.0f, y + 14.0f, half_w - 32.0f, 22.0f, 14.0f, 700, 0, fg, fg, fg, 0.98f);
            g_surf.text_wrap(desc, x + 16.0f, y + 38.0f, half_w - 32.0f, 44.0f, 11.4f, 400, 0, 15.0f, fg, fg, fg, sa);
            float by = y + 88.0f;
            draw_chip(x + 16.0f, by, half_w - 32.0f, 28.0f, btn_lbl, primary, std::move(fn));
        };
        draw_issue_card(cx0, L"Reportar un Bug", L"Encontraste un fallo visual o de comportamiento? Abr\u00ed un issue en GitHub y peg\u00e1 capturas con Ctrl+V.", L"Abrir reporte de Bug en GitHub", true, []() {
            ShellExecuteW(nullptr, L"open", (std::wstring(kRepoIssuesUrl) + L"?template=bug_report.yml&labels=bug").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            show_toast(L"GitHub abierto \u00b7 peg\u00e1 capturas con Ctrl+V");
        });
        draw_issue_card(cx0 + half_w + 14.0f, L"Proponer Idea o Tema", L"Quer\u00e9s sugerir una funci\u00f3n nueva o compartir tu preset en la comunidad?", L"Abrir sugerencia en GitHub", false, []() {
            ShellExecuteW(nullptr, L"open", (std::wstring(kRepoIssuesUrl) + L"?template=feature_request.yml&labels=enhancement").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            show_toast(L"GitHub abierto \u00b7 peg\u00e1 capturas con Ctrl+V");
        });
        y += 144.0f;

        fill_elevated_card(cx0, y, cw, 116.0f, 10.0f, ac_r, ac_g, ac_b, false);
        g_surf.icon_camera(cx0 + 26.0f, y + 26.0f, 16.0f, ac_r, ac_g, ac_b, 0.96f);
        g_surf.text(L"Adjuntar capturas f\u00e1cilmente (100% local al portapapeles)", cx0 + 46.0f, y + 15.0f, cw - 60.0f, 22.0f, 13.5f, 700, 0, fg, fg, fg, 0.98f);
        g_surf.text(L"La captura se copia solo a tu portapapeles local (no se sube sola). Luego apret\u00e1 Ctrl+V dentro del issue de GitHub.",
            cx0 + 16.0f, y + 40.0f, cw - 32.0f, 18.0f, 11.4f, 400, 0, fg, fg, fg, sa);
        draw_chip(cx0 + 16.0f, y + 70.0f, 220.0f, 30.0f, L"Capturar solo Media Pill", false, []() {
            if (capture_media_pill_to_clipboard()) show_toast(L"Captura copiada \u00b7 Ctrl+V en GitHub");
            else show_toast(L"Media Pill no visible en pantalla");
        });
        draw_chip(cx0 + 248.0f, y + 70.0f, 220.0f, 30.0f, L"Recorte libre (Win+Shift+S)", false, []() {
            ShellExecuteW(nullptr, L"open", L"ms-screenclip:", nullptr, nullptr, SW_SHOWNORMAL);
            show_toast(L"Recort\u00e1 y peg\u00e1 con Ctrl+V en GitHub");
        });
        y += 132.0f;

        std::wstring info = build_non_personal_tech_info();
        fill_elevated_card(cx0, y, cw, 98.0f, 10.0f, ac_r, ac_g, ac_b, false);
        g_surf.text(L"Info t\u00e9cnica opcional (sin usuario, rutas ni datos personales)", cx0 + 16.0f, y + 12.0f, cw - 200.0f, 20.0f, 13.0f, 700, 0, fg, fg, fg, 0.98f);
        if (dark) g_surf.fill_round(cx0 + 16.0f, y + 38.0f, cw - 32.0f, 26.0f, 6.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, 0.96f);
        else      g_surf.fill_round(cx0 + 16.0f, y + 38.0f, cw - 32.0f, 26.0f, 6.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, 0.96f);
        g_surf.text(info, cx0 + 24.0f, y + 38.0f, cw - 48.0f, 26.0f, 11.0f, 500, 0, ac_r, ac_g, ac_b, 0.96f);
        draw_chip(cx0 + cw - 178.0f, y + 68.0f, 162.0f, 24.0f, L"Copiar l\u00ednea t\u00e9cnica", false, [info]() {
            if (copy_text_to_clipboard(info)) show_toast(L"Info t\u00e9cnica copiada");
        });
    }
    // ==================== STANDARD SECTIONS & GLOBAL SEARCH (WITH VISUAL THEME PREVIEWS!) ====================
    else {
        if (searching && !g_search_themes.empty()) {
            float ty = base_y + 14.0f;
            if (ty + 24.0f > vy0 && ty < H) {
                g_surf.text(L"Temas Media Pill (vista previa)", cx0 + 2.0f, ty + 4.0f, cw, 22.0f, 11.5f, 700, 0, ac_r, ac_g, ac_b, 0.96f);
            }
            int tcols = theme_grid_cols();
            float gy = ty + 30.0f, gap = 14.0f;
            float card_w = floorf((cw - gap * (float)(tcols - 1)) / (float)tcols), card_h = 164.0f;
            for (int idx = 0; idx < (int)g_search_themes.size(); ++idx) {
                int ti = g_search_themes[idx];
                int col = idx % tcols, row = idx / tcols;
                draw_theme_card(ti, cx0 + col * (card_w + gap), gy + row * (card_h + gap), card_w, card_h, g_cfg.mod_media_enabled);
            }
        }
        if (g_rows.empty() && g_search_themes.empty()) {
            g_surf.text(L"No se encontraron ajustes ni temas para esa b\u00fasqueda.", cx0, base_y + 44.0f, cw, 32.0f, 13.5f, 500, 1, fg, fg, fg, sa);
        }

        for (size_t ri = 0; ri < g_rows.size(); ++ri) {
            const auto &rl = g_rows[ri];
            float ry = base_y + rl.y;
            if (ry + rl.h < vy0 - 20.0f || ry > H + 20.0f) continue;
            if (rl.is_hdr) {
                g_surf.text(kSections[rl.hdr_sec].name, cx0 + 2.0f, ry + 4.0f, cw, 22.0f, 11.5f, 700, 0, ac_r, ac_g, ac_b, 0.96f);
                continue;
            }
            int idx = rl.item_idx;
            auto &it = g_items[idx];
            bool row_en = searching ? is_section_enabled(it.sec) : mod_enabled;
            float ra = row_en ? 1.0f : 0.35f;
            bool hov = row_en && (g_hover_row == (int)ri);
            if (dark) g_surf.fill_round(cx0, ry, cw, rl.h, 9.0f, hov ? 0x1B/255.f : 0x16/255.f, hov ? 0x20/255.f : 0x1A/255.f, hov ? 0x2C/255.f : 0x24/255.f, row_en ? 1.0f : 0.65f);
            else      g_surf.fill_round(cx0, ry, cw, rl.h, 9.0f, hov ? 0xFA/255.f : 1.0f, hov ? 0xFB/255.f : 1.0f, 1.0f, row_en ? 1.0f : 0.7f);
            g_surf.stroke_round(cx0 + 0.5f, ry + 0.5f, cw - 1.0f, rl.h - 1.0f, 9.0f, 1.0f,
                dark ? 0x2C/255.f : 0xD2/255.f, dark ? 0x33/255.f : 0xDA/255.f, dark ? 0x45/255.f : 0xE8/255.f, row_en ? 1.0f : 0.5f);

            float text_w = (it.kind == CtrlKind::Choice || it.kind == CtrlKind::ColorPreset) ? (cw - 32.0f) : (cw - 210.0f);
            float ty = (it.kind == CtrlKind::Choice || it.kind == CtrlKind::ColorPreset) ? (ry + 10.0f) : (ry + 12.0f);
            g_surf.text(it.title, cx0 + 16.0f, ty, text_w, 20.0f, 13.5f, 600, 0, fg, fg, fg, 0.98f * ra);
            g_surf.text(it.desc, cx0 + 16.0f, ty + 21.0f, text_w, 16.0f, 11.2f, 400, 0, fg, fg, fg, sa * ra);

            if (it.kind == CtrlKind::Toggle) {
                bool on = it.get_b();
                float tw = 42.0f, th = 22.0f, tx = cx0 + cw - tw - 18.0f, tty = ry + (rl.h - th) * 0.5f;
                float cr = (on && row_en) ? ac_r : fg, cg = (on && row_en) ? ac_g : fg, cb = (on && row_en) ? ac_b : fg;
                g_surf.fill_round(tx, tty, tw, th, 11.0f, cr, cg, cb, (on ? 0.96f : (dark ? 0.16f : 0.22f)) * ra);
                float kx = on ? (tx + tw - 18.0f) : (tx + 4.0f);
                g_surf.fill_circle(kx + 7.0f, tty + 11.0f, 7.2f, 1.0f, 1.0f, 1.0f, 0.98f * ra);
                if (row_en) add_hit(tx - 6, tty - 6, tw + 12, th + 12, [idx]() { g_items[idx].set_b(!g_items[idx].get_b()); });
            } else if (it.kind == CtrlKind::Choice) {
                std::string cur = it.get_s();
                float bx = cx0 + 16.0f, by = ry + 54.0f;
                for (int oi = 0; oi < (int)it.opts.size(); ++oi) {
                    float ow = g_surf.measure(it.opts[oi].label, 11.0f, 600) + 22.0f;
                    bool sel = (cur == it.opts[oi].val);
                    float cr = (sel && row_en) ? ac_r : fg, cg = (sel && row_en) ? ac_g : fg, cb = (sel && row_en) ? ac_b : fg;
                    if (sel) {
                        g_surf.fill_round(bx, by, ow, 24.0f, 6.0f, cr, cg, cb, 0.92f * ra);
                    } else {
                        if (dark) g_surf.fill_round(bx, by, ow, 24.0f, 6.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, 0.95f * ra);
                        else      g_surf.fill_round(bx, by, ow, 24.0f, 6.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, 0.95f * ra);
                        g_surf.stroke_round(bx + 0.5f, by + 0.5f, ow - 1.0f, 23.0f, 6.0f, 1.0f, fg, fg, fg, 0.12f * ra);
                    }
                    float tr = (sel && row_en) ? btn_txt_inv : fg;
                    g_surf.text(it.opts[oi].label, bx, by, ow, 24.0f, 11.0f, sel ? 700 : 500, 1, tr, tr, tr, (sel ? 0.98f : 0.85f) * ra);
                    if (row_en) add_hit(bx, by, ow, 24.0f, [idx, oi]() { g_items[idx].set_s(g_items[idx].opts[oi].val); });
                    bx += ow + 7.0f;
                }
            } else if (it.kind == CtrlKind::ColorPreset) {
                std::string cur = it.get_s();
                float bx = cx0 + 16.0f, by = ry + 54.0f;
                for (int oi = 0; oi < (int)it.opts.size(); ++oi) {
                    float cr = 1, cg = 1, cb = 1;
                    cfg::Settings::parse_hex_color(it.opts[oi].val, cr, cg, cb);
                    bool sel = (_stricmp(cur.c_str(), it.opts[oi].val.c_str()) == 0);
                    float sw_w = 68.0f;
                    g_surf.fill_round(bx, by, sw_w, 24.0f, 6.0f, row_en ? cr : 0.5f, row_en ? cg : 0.5f, row_en ? cb : 0.5f, (sel ? 1.0f : 0.82f) * ra);
                    if (sel) g_surf.stroke_round(bx - 1.5f, by - 1.5f, sw_w + 3.0f, 27.0f, 7.0f, 2.0f, fg, fg, fg, 0.98f * ra);
                    if (row_en) add_hit(bx, by, sw_w, 24.0f, [idx, oi]() { g_items[idx].set_s(g_items[idx].opts[oi].val); });
                    bx += sw_w + 8.0f;
                }
            } else if (it.kind == CtrlKind::IntRange) {
                int val = it.get_i();
                float rx = cx0 + cw - 150.0f, ry2 = ry + (rl.h - 28.0f) * 0.5f;
                if (dark) g_surf.fill_round(rx, ry2, 134.0f, 28.0f, 7.0f, 0x0B/255.f, 0x0E/255.f, 0x15/255.f, ra);
                else      g_surf.fill_round(rx, ry2, 134.0f, 28.0f, 7.0f, 0xE6/255.f, 0xEA/255.f, 0xF2/255.f, ra);
                g_surf.fill_round(rx + 2.0f, ry2 + 2.0f, 26.0f, 24.0f, 5.0f, fg, fg, fg, (dark ? 0.09f : 0.07f) * ra);
                g_surf.text(L"\u2212", rx + 2.0f, ry2, 26.0f, 28.0f, 13.0f, 700, 1, fg, fg, fg, 0.92f * ra);
                if (row_en) add_hit(rx, ry2, 28.0f, 28.0f, [idx]() { auto &i = g_items[idx]; i.set_i(std::max(i.imin, i.get_i() - i.istep)); });
                wchar_t lbl[32]; swprintf_s(lbl, L"%d%s", val, it.unit);
                g_surf.text_tabular(lbl, rx + 30.0f, ry2, 74.0f, 28.0f, 12.0f, 700, 1, fg, fg, fg, 0.98f * ra);
                float px = rx + 106.0f;
                g_surf.fill_round(px, ry2 + 2.0f, 26.0f, 24.0f, 5.0f, row_en ? ac_r : fg, row_en ? ac_g : fg, row_en ? ac_b : fg, 0.22f * ra);
                g_surf.text(L"+", px, ry2, 26.0f, 28.0f, 13.0f, 700, 1, row_en ? ac_r : fg, row_en ? ac_g : fg, row_en ? ac_b : fg, 0.98f * ra);
                if (row_en) add_hit(px, ry2, 28.0f, 28.0f, [idx]() { auto &i = g_items[idx]; i.set_i(std::min(i.imax, i.get_i() + i.istep)); });
            } else if (it.kind == CtrlKind::FloatRange) {
                float val = it.get_f();
                float ratio = std::clamp((val - it.fmin) / (it.fmax - it.fmin), 0.0f, 1.0f);
                float sx2 = cx0 + cw - 190.0f, sw2 = 120.0f, sy2 = ry + rl.h * 0.5f;
                g_surf.fill_round(sx2, sy2 - 2.5f, sw2, 5.0f, 2.5f, fg, fg, fg, ui::ds::TRACK_A * ra);
                g_surf.fill_round(sx2, sy2 - 2.5f, sw2 * ratio, 5.0f, 2.5f, row_en ? ac_r : fg, row_en ? ac_g : fg, row_en ? ac_b : fg, 0.96f * ra);
                g_surf.fill_circle(sx2 + sw2 * ratio, sy2, 6.5f, row_en ? ac_r : fg, row_en ? ac_g : fg, row_en ? ac_b : fg, ra);
                wchar_t lbl[16]; swprintf_s(lbl, L"%d%%", (int)lroundf(val * 100.0f));
                g_surf.text_tabular(lbl, cx0 + cw - 60.0f, ry, 44.0f, rl.h, 12.0f, 700, 2, fg, fg, fg, 0.96f * ra);
                if (row_en) add_hit(sx2 - 6, ry + 12, sw2 + 12, rl.h - 24, {}, idx);
            }
        }

        if (!searching && g_sec == 5) {
            float ay = base_y + (g_rows.empty() ? 14.0f : (g_rows.back().y + g_rows.back().h + 16.0f));
            g_surf.fill_round(cx0, ay, cw, 88.0f, 10.0f, ac_r, ac_g, ac_b, dark ? 0.10f : 0.07f);
            g_surf.stroke_round(cx0 + 0.5f, ay + 0.5f, cw - 1.0f, 87.0f, 10.0f, 1.0f, ac_r, ac_g, ac_b, 0.30f);
            g_surf.text(L"Control directo sobre Explorer (XAML TAP)", cx0 + 16.0f, ay + 12.0f, cw - 32.0f, 20.0f, 13.0f, 700, 0, fg, fg, fg, 0.98f);
            g_surf.text(L"Si ya us\u00e1s Windhawk, dej\u00e1 estos toggles apagados para evitar conflictos. Pod\u00e9s aplicar o restaurar la taskbar en cualquier momento.",
                cx0 + 16.0f, ay + 32.0f, cw - 32.0f, 18.0f, 11.0f, 400, 0, fg, fg, fg, sa);
            draw_chip(cx0 + 16.0f, ay + 54.0f, 146.0f, 26.0f, L"Aplicar a taskbar", true, []() { run_taskbar_tweaks(false); });
            draw_chip(cx0 + 172.0f, ay + 54.0f, 132.0f, 26.0f, L"Restaurar todo", false, []() { run_taskbar_tweaks(true); });
        }
    }

    // Slim scrollbar
    if (g_scroll_max > 2.0f) {
        float track_h = vh - 14.0f;
        float thumb_h = std::max(36.0f, track_h * (vh / (vh + g_scroll_max)));
        float ty = vy0 + 7.0f + (track_h - thumb_h) * std::clamp(g_scroll_vis.value / g_scroll_max, 0.0f, 1.0f);
        g_surf.fill_round((float)W - 9.0f, ty, 5.0f, thumb_h, 2.5f, fg, fg, fg, 0.32f);
    }

    g_surf.rt->PopAxisAlignedClip();

    // Subtle bottom-right resize grip when not maximized
    if (!g_is_max) {
        for (int gi = 0; gi < 3; ++gi) {
            float off = 5.0f + gi * 4.0f;
            g_surf.line((float)W - off, (float)H - 3.0f, (float)W - 3.0f, (float)H - off, 1.1f, fg, fg, fg, 0.24f);
        }
    }

    if (!g_is_max) g_surf.glass_rim(0, 0, (float)W, (float)H, r_card, dark);
    g_surf.end();
}

static void apply_drag(int x) {
    if (g_drag_item < 0 || g_drag_item >= (int)g_items.size()) return;
    auto &it = g_items[g_drag_item];
    if (it.kind != CtrlKind::FloatRange) return;
    float w = std::max(1.0f, (float)(g_drag_rc.right - g_drag_rc.left - 12));
    float r = std::clamp((float)(x - (g_drag_rc.left + 6)) / w, 0.0f, 1.0f);
    it.set_f(it.fmin + r * (it.fmax - it.fmin));
    render();
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == cfg::changed_msg()) {
        g_cfg = cfg::get(true);
        g_theme.refresh();
        apply_settings_frame();
        render();
        return 0;
    }
    if (msg == WM_THEMES_FETCHED) {
        size_t added = 0;
        { std::lock_guard<std::mutex> lk(g_comm_mtx); added = g_comm_pending.size(); g_comm_pending.clear(); }
        g_themes = themes::load_all_themes();
        rebuild_layout();
        if (g_comm_ok.load()) {
            wchar_t b[64]; swprintf_s(b, L"%zu temas de GitHub listos", added); show_toast(b);
        } else show_toast(L"Sin conexi\u00f3n \u00b7 usando cat\u00e1logo local");
        render();
        return 0;
    }
    if (msg == WM_UPD_CHECK_DONE) {
        auto info = updater::get_cached();
        rebuild_layout();
        if (g_upd_manual_req) {
            if (!info.ok) show_toast(info.error.empty() ? L"Sin conexi\u00f3n con GitHub" : info.error);
            else if (info.has_update) show_toast(L"Actualizaci\u00f3n " + updater::w_from_u8(info.latest_tag) + L" lista");
            else show_toast(L"Ya ten\u00e9s la \u00faltima versi\u00f3n (v" + themes::w_from_u8(CPH_VERSION) + L")");
            g_upd_manual_req = false;
        }
        render();
        return 0;
    }
    if (msg == WM_UPD_PROGRESS) {
        render();
        return 0;
    }
    if (msg == WM_UPD_INSTALL_DONE) {
        if (wp == 0) {
            std::wstring err;
            { std::lock_guard<std::mutex> lk(updater::state().mtx); err = g_upd_install_err; }
            show_toast(err.empty() ? L"No se pudo instalar la actualizaci\u00f3n" : err);
        } else {
            show_toast(L"Instalando nueva versi\u00f3n\u2026");
        }
        rebuild_layout();
        render();
        return 0;
    }
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp == TRUE) {
            if (IsZoomed(hwnd)) {
                auto *ncp = reinterpret_cast<NCCALCSIZE_PARAMS *>(lp);
                HMONITOR hm = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{}; mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(hm, &mi)) ncp->rgrc[0] = mi.rcWork;
            }
            return 0;
        }
        return 0;
    case WM_GETMINMAXINFO: {
        auto *mmi = reinterpret_cast<MINMAXINFO *>(lp);
        mmi->ptMinTrackSize.x = MIN_WIN_W;
        mmi->ptMinTrackSize.y = MIN_WIN_H;
        HMONITOR hm = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{}; mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hm, &mi)) {
            mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
            mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
            mmi->ptMaxSize.x = mi.rcWork.right - mi.rcWork.left;
            mmi->ptMaxSize.y = mi.rcWork.bottom - mi.rcWork.top;
        }
        return 0;
    }
    case WM_NCHITTEST: {
        if (!IsZoomed(hwnd)) {
            POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
            RECT rc{}; GetWindowRect(hwnd, &rc);
            const int B = 7;
            bool left   = pt.x >= rc.left   && pt.x < rc.left + B;
            bool right  = pt.x <= rc.right  && pt.x > rc.right - B;
            bool top    = pt.y >= rc.top    && pt.y < rc.top + B;
            bool bottom = pt.y <= rc.bottom && pt.y > rc.bottom - B;
            // Corner 14px diagonal grip on bottom-right for effortless resizing
            if (pt.x > rc.right - 14 && pt.y > rc.bottom - 14) return HTBOTTOMRIGHT;
            if (top && left)     return HTTOPLEFT;
            if (top && right)    return HTTOPRIGHT;
            if (bottom && left)  return HTBOTTOMLEFT;
            if (bottom && right) return HTBOTTOMRIGHT;
            if (left)   return HTLEFT;
            if (right)  return HTRIGHT;
            if (top)    return HTTOP;
            if (bottom) return HTBOTTOM;
        }
        return HTCLIENT;
    }
    case WM_SIZE: {
        int nw = LOWORD(lp), nh = HIWORD(lp);
        if (wp != SIZE_MINIMIZED && nw > 0 && nh > 0) {
            g_win_w = nw; g_win_h = nh;
            g_is_max = (wp == SIZE_MAXIMIZED) || IsZoomed(hwnd);
            g_surf.resize(nw, nh);
            apply_settings_frame();
            rebuild_layout();
            render();
        }
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(hwnd, &ps); EndPaint(hwnd, &ps); render(); return 0; }
    case WM_TIMER: {
        double now = ui::now_sec();
        float dt = (float)(now - g_last_t); g_last_t = now;
        bool m = g_scroll_vis.step(dt);
        m |= g_nav_y.step(dt);
        render();
        bool keep_status = g_saved_ms > 0 && (GetTickCount64() - g_saved_ms < 4300);
        if (!m && !keep_status) KillTimer(hwnd, 1);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        g_scroll = std::clamp(g_scroll - (d > 0 ? 72.0f : -72.0f), 0.0f, g_scroll_max);
        g_scroll_vis.target = g_scroll;
        g_last_t = ui::now_sec();
        SetTimer(hwnd, 1, g_frame_ms, nullptr);
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (g_drag_item >= 0) { apply_drag(x); return 0; }
        int ns = -1, nb = 0, nr = -1;
        if (x >= 12 && x <= SIDEBAR_W - 12) {
            float nav_top = (float)(TOPBAR_H + 14);
            for (int i = 0; i < kSecCount; ++i) {
                float sy = nav_top + i * 42.0f;
                if (y >= sy && y <= sy + 38.0f) { ns = i; break; }
            }
            float fb_y = (float)g_win_h - 126.0f;
            if (y >= fb_y && y <= fb_y + 32.0f) nb = 6;
            else if (y >= fb_y + 38.0f && y <= fb_y + 70.0f) nb = 3;
            else if (y >= fb_y + 76.0f && y <= fb_y + 108.0f) nb = 4;
        }
        if (y >= 14 && y <= 48) {
            if (x >= g_win_w - 44 && x <= g_win_w - 14) nb = 1;
            else if (x >= g_win_w - 78 && x <= g_win_w - 48) nb = 5;
            else if (x >= g_win_w - 112 && x <= g_win_w - 82) nb = 2;
        }
        if (x > SIDEBAR_W && y > TOPBAR_H && !g_rows.empty()) {
            auto ui_m = updater::get_cached();
            float uoff = (ui_m.has_update || updater::state().installing.load()) ? 82.0f : 0.0f;
            float base_y = (float)TOPBAR_H + 1.0f + uoff + (g_search.empty() ? 62.0f : 8.0f) - g_scroll_vis.value;
            for (size_t i = 0; i < g_rows.size(); ++i) {
                if (g_rows[i].is_hdr) continue;
                float ry = base_y + g_rows[i].y;
                if (y >= ry && y <= ry + g_rows[i].h) { nr = (int)i; break; }
            }
        }
        if (ns != g_hover_sec || nb != g_hover_btn || nr != g_hover_row) {
            g_hover_sec = ns; g_hover_btn = nb; g_hover_row = nr;
            render();
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        float sx = (float)(SIDEBAR_W + PAD_X), sw = std::min(420.0f, std::max(260.0f, (float)(g_win_w - SIDEBAR_W - 280)));
        if (y <= TOPBAR_H && (x < SIDEBAR_W || (x > sx + sw + 8 && x < g_win_w - 120))) {
            ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
            return 0;
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (y >= 14 && y <= 48 && x >= g_win_w - 44 && x <= g_win_w - 14) { DestroyWindow(hwnd); return 0; }
        if (y >= 14 && y <= 48 && x >= g_win_w - 78 && x <= g_win_w - 48) { ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE); return 0; }
        if (y >= 14 && y <= 48 && x >= g_win_w - 112 && x <= g_win_w - 82) { ShowWindow(hwnd, SW_MINIMIZE); return 0; }
        float sx = (float)(SIDEBAR_W + PAD_X), sw = std::min(420.0f, std::max(260.0f, (float)(g_win_w - SIDEBAR_W - 280)));
        if (x >= sx && x <= sx + sw && y >= 14 && y <= 48) { g_search_focus = true; render(); return 0; }
        g_search_focus = false;
        if ((y <= TOPBAR_H && x > sx + sw + 8 && x < g_win_w - 120) || (y <= TOPBAR_H && x < SIDEBAR_W)) {
            ReleaseCapture(); SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0); return 0;
        }
        if (x >= 12 && x <= SIDEBAR_W - 12) {
            float nav_top = (float)(TOPBAR_H + 14);
            for (int i = 0; i < kSecCount; ++i) {
                float sy = nav_top + i * 42.0f;
                if (y >= sy && y <= sy + 38.0f) {
                    g_sec = i; g_search.clear(); g_scroll = 0.0f; g_scroll_vis.snap(0.0f);
                    rebuild_layout(); g_last_t = ui::now_sec(); SetTimer(hwnd, 1, g_frame_ms, nullptr);
                    render(); return 0;
                }
            }
            float fb_y = (float)g_win_h - 126.0f;
            if (y >= fb_y && y <= fb_y + 32.0f) {
                auto u = updater::get_cached();
                if (u.has_update) start_update_install();
                else start_update_check(true);
                render(); return 0;
            }
            if (y >= fb_y + 38.0f && y <= fb_y + 70.0f) {
                g_cfg = cfg::Settings{}; save_live(L"Defaults restaurados");
                SetTimer(hwnd, 1, g_frame_ms, nullptr); render(); return 0;
            }
            if (y >= fb_y + 76.0f && y <= fb_y + 108.0f) {
                ShellExecuteW(nullptr, nullptr, cfg::file_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0;
            }
        }
        if (y > TOPBAR_H) {
            POINT pt{ x, y };
            for (auto it_h = g_hits.rbegin(); it_h != g_hits.rend(); ++it_h) {
                if (!PtInRect(&it_h->rc, pt)) continue;
                if (it_h->drag_item >= 0) {
                    g_drag_item = it_h->drag_item; g_drag_rc = it_h->rc;
                    SetCapture(hwnd); apply_drag(x);
                } else if (it_h->on_click) {
                    auto fn = it_h->on_click;
                    fn();
                }
                SetTimer(hwnd, 1, g_frame_ms, nullptr);
                render();
                return 0;
            }
        }
        render();
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_drag_item >= 0) { ReleaseCapture(); g_drag_item = -1; }
        return 0;
    case WM_CHAR:
        if (g_search_focus && wp >= 32 && wp != 127) {
            g_search.push_back((wchar_t)wp); g_scroll = 0.0f; g_scroll_vis.snap(0.0f); rebuild_layout(); render();
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_BACK && g_search_focus && !g_search.empty()) { g_search.pop_back(); rebuild_layout(); render(); }
        else if (wp == VK_ESCAPE) {
            if (!g_search.empty()) { g_search.clear(); rebuild_layout(); render(); }
            else DestroyWindow(hwnd);
        } else if (wp == 'F' && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) { g_search_focus = true; render(); }
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int run_settings_module(HINSTANCE hi) {
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\CplusplushellSettingsSingleInstance");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND ex = FindWindowW(L"CplusplushellSettingsWnd", nullptr)) {
            ShowWindow(ex, SW_RESTORE); SetForegroundWindow(ex);
        }
        return 0;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_sample_seed = (uint32_t)(GetTickCount64() & 0xFFFFFFFFu);
    g_studio_song = (int)(g_sample_seed % (uint32_t)kSampleCount);
    g_cfg = cfg::get(true);
    g_theme.refresh();
    g_eng.init();
    g_themes = themes::load_all_themes();
    init_items();

    RECT wa{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_win_w = std::clamp(DEFAULT_WIN_W, MIN_WIN_W, std::max(MIN_WIN_W, (int)(wa.right - wa.left - 48)));
    g_win_h = std::clamp(DEFAULT_WIN_H, MIN_WIN_H, std::max(MIN_WIN_H, (int)(wa.bottom - wa.top - 48)));
    g_is_max = false;
    rebuild_layout();

    WNDCLASSW wc{};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = wnd_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"CplusplushellSettingsWnd";
    RegisterClassW(&wc);

    int x = wa.left + (wa.right - wa.left - g_win_w) / 2;
    int y = wa.top + (wa.bottom - wa.top - g_win_h) / 2;
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"CplusplushellSettingsWnd", L"cplusplushell Settings",
        WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU, x, y, g_win_w, g_win_h, nullptr, nullptr, hi, nullptr);
    apply_settings_frame();
    g_surf.open(&g_eng, g_hwnd, g_win_w, g_win_h);
    g_frame_ms = ui::refresh_interval_ms();
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    render();
    // Silent background update check when opening Settings (cached 10 minutes)
    if (g_cfg.auto_check_updates) {
        ULONGLONG last_ms = 0;
        { std::lock_guard<std::mutex> lk(updater::state().mtx); last_ms = updater::state().last_check_ms; }
        if (last_ms == 0 || (GetTickCount64() - last_ms) > 10ULL * 60ULL * 1000ULL) {
            start_update_check(false);
        }
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    g_surf.reset_all();
    g_eng.shutdown();
    g_hwnd = nullptr;
    CoUninitialize();
    CloseHandle(mtx);
    return 0;
}
