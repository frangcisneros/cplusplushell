#include "../common/d2d.hpp"
#include "../common/modules.hpp"
#include <cwctype>
#include <functional>

namespace {

static constexpr int WIN_W = 880;
static constexpr int WIN_H = 620;
static constexpr int SIDEBAR_W = 216;
static constexpr int TOPBAR_H = 60;
static constexpr int PAD_X = 22;

struct Opt { std::string val; const wchar_t *label; };

enum class CtrlKind { Toggle, Choice, IntRange, FloatRange, ColorPreset };

struct SettingItem {
    int sec = 0;
    const wchar_t *title = L"";
    const wchar_t *desc = L"";
    const wchar_t *keywords = L"";
    CtrlKind kind = CtrlKind::Toggle;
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
    { L"Apariencia",        0xE790, L"Material, esquinas, color y animaciones" },
    { L"Media Pill",        0xE8D6, L"Widget de taskbar, visor y letras" },
    { L"Volumen & OSD",     0xE995, L"Barra maestra, mixer y avisos F8 / Lock" },
    { L"Spotlight",         0xE721, L"Lanzador Win, carpetas y Everything" },
    { L"Cuotas IA",         0xE9D2, L"OpenCode Go, Antigravity y alertas" },
    { L"Taskbar (Tweak)",   0xE7F4, L"Alternativa opcional a Windhawk" },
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
    int item_idx = -1;
    RECT rc{};
    int action = 0; // 0=toggle, 1=choice(opt_idx), 2=minus, 3=plus, 4=slider
    int opt_idx = 0;
};

static ui::D2DEngine g_eng;
static ui::Surface g_surf;
static ui::Theme g_theme;
static HWND g_hwnd = nullptr;
static cfg::Settings g_cfg;
static std::vector<SettingItem> g_items;
static std::vector<RowLayout> g_rows;
static std::vector<HitZone> g_hits;
static int g_sec = 0;
static std::wstring g_search;
static bool g_search_focus = false;
static float g_scroll = 0.0f, g_scroll_max = 0.0f;
static ui::Spring g_scroll_vis = ui::Spring::critical(0.0f, 24.0f);
static ui::Spring g_nav_y = ui::Spring::follow((float)(TOPBAR_H + 12));
static int g_hover_sec = -1;
static int g_hover_row = -1;
static int g_hover_btn = 0; // 1=close, 2=min, 3=reset, 4=json, 5=search, 6=apply_tweak, 7=revert_tweak
static int g_drag_item = -1;
static RECT g_drag_rc{};
static ULONGLONG g_saved_ms = 0;
static bool g_tweak_status_msg = false;
static std::wstring g_status_note;
static double g_last_t = 0.0;
static UINT g_frame_ms = 16;

static std::wstring to_lower_w(const std::wstring &s) {
    std::wstring o = s;
    for (auto &c : o) c = (wchar_t)towlower(c);
    return o;
}

static bool matches_search(const SettingItem &it, const std::wstring &ql) {
    if (ql.empty()) return true;
    auto has = [&](const wchar_t *s) {
        return s && to_lower_w(s).find(ql) != std::wstring::npos;
    };
    return has(it.title) || has(it.desc) || has(it.keywords) || has(kSections[it.sec].name);
}

static std::wstring tweaks_exe_path() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf);
    auto sl = p.rfind(L'\\');
    if (sl != std::wstring::npos) p.resize(sl);
    return p + L"\\taskbar-tweaks.exe";
}

static bool tweaks_available() {
    return GetFileAttributesW(tweaks_exe_path().c_str()) != INVALID_FILE_ATTRIBUTES;
}

static void save_live(const wchar_t *note = nullptr) {
    g_cfg.clamp();
    cfg::save(g_cfg, true);
    g_theme.refresh();
    ui::apply_window_style(g_hwnd, g_theme.dark, WIN_W, WIN_H);
    g_saved_ms = GetTickCount64();
    if (note) { g_status_note = note; g_tweak_status_msg = true; }
    else { g_status_note.clear(); g_tweak_status_msg = false; }
}

static void run_taskbar_tweaks(bool revert) {
    if (!tweaks_available()) {
        g_status_note = L"taskbar-tweaks.exe no compilado";
        g_tweak_status_msg = true;
        g_saved_ms = GetTickCount64();
        return;
    }
    std::wstring args = revert ? L"--revert" : L"--apply";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpFile = tweaks_exe_path().c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (ShellExecuteExW(&sei) && sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 4000);
        DWORD code = 1;
        GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
        if (revert) g_status_note = (code == 0) ? L"Taskbar restaurada" : L"Sin cambios que revertir";
        else g_status_note = (code == 0) ? L"Tweaks aplicados" : L"Ver docs (requiere Explorer XAML)";
        g_tweak_status_msg = true;
        g_saved_ms = GetTickCount64();
    }
}

static void init_items() {
    g_items.clear();
    auto add_b = [&](int sec, const wchar_t *t, const wchar_t *d, const wchar_t *kw, bool cfg::Settings::*ptr) {
        SettingItem it;
        it.sec = sec; it.title = t; it.desc = d; it.keywords = kw; it.kind = CtrlKind::Toggle;
        it.get_b = [ptr]() { return g_cfg.*ptr; };
        it.set_b = [ptr](bool v) { g_cfg.*ptr = v; save_live(); };
        g_items.push_back(std::move(it));
    };
    auto add_s = [&](int sec, const wchar_t *t, const wchar_t *d, const wchar_t *kw, std::string cfg::Settings::*ptr, std::vector<Opt> opts) {
        SettingItem it;
        it.sec = sec; it.title = t; it.desc = d; it.keywords = kw; it.kind = CtrlKind::Choice;
        it.opts = std::move(opts);
        it.get_s = [ptr]() { return g_cfg.*ptr; };
        it.set_s = [ptr](const std::string &v) { g_cfg.*ptr = v; save_live(); };
        g_items.push_back(std::move(it));
    };
    auto add_i = [&](int sec, const wchar_t *t, const wchar_t *d, const wchar_t *kw, int cfg::Settings::*ptr, int mn, int mx, int step, const wchar_t *unit) {
        SettingItem it;
        it.sec = sec; it.title = t; it.desc = d; it.keywords = kw; it.kind = CtrlKind::IntRange;
        it.imin = mn; it.imax = mx; it.istep = step; it.unit = unit;
        it.get_i = [ptr]() { return g_cfg.*ptr; };
        it.set_i = [ptr](int v) { g_cfg.*ptr = v; save_live(); };
        g_items.push_back(std::move(it));
    };
    auto add_f = [&](int sec, const wchar_t *t, const wchar_t *d, const wchar_t *kw, float cfg::Settings::*ptr, float mn, float mx) {
        SettingItem it;
        it.sec = sec; it.title = t; it.desc = d; it.keywords = kw; it.kind = CtrlKind::FloatRange;
        it.fmin = mn; it.fmax = mx;
        it.get_f = [ptr]() { return g_cfg.*ptr; };
        it.set_f = [ptr](float v) { g_cfg.*ptr = v; save_live(); };
        g_items.push_back(std::move(it));
    };

    // 0: Apariencia
    add_s(0, L"Material de superficie", L"Superficie s\u00f3lida n\u00edtida o acr\u00edlico transl\u00facido", L"material obsidian glass acrylic translucido opacidad",
        &cfg::Settings::material, { {"obsidian-flat", L"Obsidian"}, {"smooth-glass", L"Glass"}, {"liquid-glass", L"Liquid"}, {"acrylic-frost", L"Frost"} });
    add_f(0, L"Opacidad de cristal", L"Solo aplica en modos Glass / Liquid / Frost", L"opacity opacidad transparencia alpha",
        &cfg::Settings::opacity, 0.45f, 1.0f);
    add_s(0, L"Esquinas redondeadas", L"8 px coincide 1:1 con Windows 11 nativo", L"corners esquinas bordes radio rounded",
        &cfg::Settings::corners, { {"sharp-4", L"4 px"}, {"win11-8", L"8 px"}, {"smooth-16", L"16 px"}, {"pill-20", L"20 px"} });
    add_s(0, L"Tema visual", L"Seguir sistema o forzar oscuro/claro", L"theme tema dark light oscuro claro",
        &cfg::Settings::theme_mode, { {"system", L"Sistema"}, {"dark", L"Oscuro"}, {"light", L"Claro"} });
    add_s(0, L"Color de acento", L"Compartido por los 4 m\u00f3dulos desde la car\u00e1tula", L"accent acento color caratula album windows",
        &cfg::Settings::accent_mode, { {"album-shared", L"Car\u00e1tula"}, {"windows", L"Windows"}, {"custom", L"Fijo"} });
    {
        SettingItem it;
        it.sec = 0; it.title = L"Color fijo"; it.desc = L"Usado cuando el acento est\u00e1 en modo Fijo"; it.keywords = L"color hex preset custom";
        it.kind = CtrlKind::ColorPreset;
        it.opts = { {"#38BDF8", L"Sky"}, {"#A78BFA", L"Violet"}, {"#34D399", L"Mint"}, {"#FB923C", L"Amber"}, {"#F43F5E", L"Rose"}, {"#FFFFFF", L"Mono"} };
        it.get_s = []() { return g_cfg.accent_hex; };
        it.set_s = [](const std::string &v) { g_cfg.accent_hex = v; g_cfg.accent_mode = "custom"; save_live(); };
        g_items.push_back(std::move(it));
    }
    add_s(0, L"Velocidad de animaci\u00f3n", L"Curvas y resortes compartidos por toda la suite", L"motion animacion spring snappy calm playful",
        &cfg::Settings::motion, { {"snappy", L"R\u00e1pida"}, {"smooth-playful", L"Smooth"}, {"smooth-calm", L"Calma"} });

    // 1: Media Pill
    add_s(1, L"Estilo del visor", L"C\u00f3mo se ve el popup al hacer clic en la pill", L"media popup visor cover bleed smooth compact",
        &cfg::Settings::media_popup_style, { {"cover-bleed", L"Cover Bleed"}, {"smooth-card", L"Smooth Card"}, {"compact-strip", L"Flat"} });
    add_b(1, L"Abrir visor con teclas media", L"Play/Next/Prev no abren el visor por defecto", L"auto popup teclas media play next prev",
        &cfg::Settings::media_auto_popup);
    add_s(1, L"Posici\u00f3n del visor", L"D\u00f3nde aparece el visor al abrirlo", L"anchor posicion arriba izquierda derecha",
        &cfg::Settings::media_popup_anchor, { {"above-pill", L"Arriba pill"}, {"bottom-left", L"Izquierda"}, {"bottom-right", L"Derecha"} });
    add_s(1, L"Letras sincronizadas (.lrc)", L"Mostrar letra LRCLIB en la barra de tareas", L"lyrics letras lrc lrclib spotify",
        &cfg::Settings::media_lyrics_mode, { {"left", L"Izq. portada"}, {"popup-only", L"Solo visor"}, {"off", L"Ocultas"} });
    add_i(1, L"Ancho de caja de letras", L"M\u00e1s compacta = prioriza 2 renglones", L"lyrics width ancho letra",
        &cfg::Settings::media_lyrics_width, 100, 280, 12, L" px");
    add_b(1, L"Priorizar 2 renglones", L"Ajusta frases largas verticalmente en la taskbar", L"wrap renglones lineas lyrics",
        &cfg::Settings::media_lyrics_two_lines);
    add_b(1, L"\u00cdcono \u266A junto a la letra", L"Muestra una nota musical delante del verso", L"icono nota music lyrics",
        &cfg::Settings::media_lyrics_icon);
    add_i(1, L"Adelanto de letra", L"Ms que se adelanta la letra para coincidir con la voz", L"offset adelanto sync sincronia delay letra lyrics",
        &cfg::Settings::media_lyrics_offset_ms, -1500, 1500, 50, L" ms");
    add_i(1, L"Ancho m\u00e1ximo de t\u00edtulo", L"Espacio m\u00e1ximo para t\u00edtulos largos sin cortar", L"title width titulo ancho",
        &cfg::Settings::media_title_max_w, 140, 420, 20, L" px");
    add_b(1, L"Mostrar onda de audio (FFT)", L"Visualizador WASAPI en tiempo real", L"wave fft visualizer barras audio",
        &cfg::Settings::media_show_wave);
    add_i(1, L"Cantidad de barras FFT", L"Densidad del visualizador en la taskbar", L"bands barras fft wave",
        &cfg::Settings::media_wave_bands, 6, 10, 1, L"");
    add_b(1, L"Ocultar en pantalla completa", L"Pausa FFT y esconde la pill en juegos/videos", L"fullscreen pantalla completa juegos",
        &cfg::Settings::media_hide_fullscreen);
    add_b(1, L"Crossfade de portada", L"Transici\u00f3n suave entre car\u00e1tulas al cambiar", L"crossfade portada caratula art",
        &cfg::Settings::media_art_crossfade);

    // 2: Volumen & OSD
    add_s(2, L"Estilo barra maestra", L"Dise\u00f1o visual del control de volumen", L"volume volumen style block meter liquid pill slider",
        &cfg::Settings::vol_style, { {"block-meter", L"Liquid"}, {"smooth-pill", L"Pill"}, {"fluent-refined", L"Slider"}, {"minimal-line", L"Line"} });
    add_i(2, L"Paso por pulsaci\u00f3n", L"Porcentaje que sube o baja cada toque", L"step paso incremento volumen",
        &cfg::Settings::vol_step, 1, 10, 1, L"%");
    add_b(2, L"Sonido al ajustar volumen", L"Beep suave de feedback (desactivado por defecto)", L"chime sonido beep feedback",
        &cfg::Settings::vol_chime);
    add_i(2, L"Auto-ocultar volumen", L"Milisegundos antes de cerrar la barra", L"hide timeout ocultar volumen",
        &cfg::Settings::vol_auto_hide_ms, 800, 5000, 200, L" ms");
    add_b(2, L"OSD cambio de salida (F8)", L"Aviso al cambiar entre auriculares y parlantes", L"f8 soundswitch osd salida auriculares parlantes",
        &cfg::Settings::osd_output_device);
    add_s(2, L"Etiqueta de salida", L"Texto corto o nombre completo del dispositivo", L"label etiqueta short full headphones speakers",
        &cfg::Settings::osd_label_mode, { {"short", L"Corta"}, {"full", L"Completa"} });
    add_b(2, L"OSD Caps Lock", L"Muestra candado al activar/desactivar may\u00fasculas", L"caps lock mayusculas osd",
        &cfg::Settings::osd_caps_lock);
    add_b(2, L"OSD Num Lock", L"Aviso de teclado num\u00e9rico", L"num lock numerico osd",
        &cfg::Settings::osd_num_lock);
    add_b(2, L"OSD Scroll Lock", L"Aviso de desplazamiento", L"scroll lock osd",
        &cfg::Settings::osd_scroll_lock);
    add_i(2, L"Duraci\u00f3n del aviso OSD", L"Tiempo visible de los toasts F8 / Lock", L"duration duracion osd toast",
        &cfg::Settings::osd_duration_ms, 700, 3500, 150, L" ms");

    // 3: Spotlight
    add_s(3, L"Estilo de Spotlight", L"Acabado visual del lanzador", L"spotlight style estilo raycast glass airy",
        &cfg::Settings::spot_style, { {"smooth-glass", L"Smooth"}, {"raycast-clean", L"Clean"}, {"apple-airy", L"Airy"} });
    add_b(3, L"Abrir con tecla Win", L"Toque solo en Windows abre Spotlight", L"win key tecla abrir trigger",
        &cfg::Settings::spot_win_key);
    add_b(3, L"B\u00fasqueda Everything IPC", L"Archivos instant\u00e1neos en hilo as\u00edncrono", L"everything files archivos ipc",
        &cfg::Settings::spot_everything);
    add_i(3, L"M\u00e1x. archivos Everything", L"Cantidad m\u00e1xima de resultados de archivo", L"max results everything",
        &cfg::Settings::spot_everything_max, 3, 12, 1, L"");
    add_b(3, L"Calculadora inline", L"Eval\u00faa expresiones (+ - * / ^) y copia con Enter", L"calc calculadora math",
        &cfg::Settings::spot_calc);
    add_b(3, L"Carpeta: Downloads", L"Acceso r\u00e1pido a Descargas", L"downloads descargas carpeta folder", &cfg::Settings::spot_folders_downloads);
    add_b(3, L"Carpeta: Documents", L"Acceso r\u00e1pido a Documentos", L"documents documentos carpeta folder", &cfg::Settings::spot_folders_documents);
    add_b(3, L"Carpeta: Desktop", L"Acceso r\u00e1pido al Escritorio", L"desktop escritorio carpeta folder", &cfg::Settings::spot_folders_desktop);
    add_b(3, L"Carpeta: GitHub", L"Acceso r\u00e1pido a Documents\\Github", L"github git repos carpeta folder", &cfg::Settings::spot_folders_github);
    add_b(3, L"Carpeta: Pictures", L"Acceso r\u00e1pido a Im\u00e1genes", L"pictures imagenes fotos carpeta folder", &cfg::Settings::spot_folders_pictures);
    add_b(3, L"Carpeta: Videos", L"Acceso r\u00e1pido a Videos", L"videos carpeta folder", &cfg::Settings::spot_folders_videos);
    add_b(3, L"Carpeta: Music", L"Acceso r\u00e1pido a M\u00fasica", L"music musica carpeta folder", &cfg::Settings::spot_folders_music);
    add_b(3, L"Carpeta: Home", L"Acceso r\u00e1pido al perfil de usuario", L"home usuario profile carpeta folder", &cfg::Settings::spot_folders_home);
    add_b(3, L"Carpeta: AppData", L"Acceso r\u00e1pido a Roaming AppData", L"appdata roaming carpeta folder", &cfg::Settings::spot_folders_appdata);

    // 4: Cuotas IA
    add_s(4, L"\u00cdconos en bandeja", L"Anillo de progreso o porcentaje num\u00e9rico", L"tray icon ring percent anillo porcentaje",
        &cfg::Settings::cuotas_tray_style, { {"ring", L"Anillo"}, {"percent", L"N\u00famero"} });
    add_b(4, L"Alertas de consumo", L"Notificaci\u00f3n \u00fanica al cruzar umbral o renovar", L"alertas notificacion threshold",
        &cfg::Settings::cuotas_alerts);
    add_i(4, L"Umbral de alerta", L"Porcentaje usado que dispara el aviso", L"alert pct umbral porcentaje",
        &cfg::Settings::cuotas_alert_pct, 50, 99, 5, L"%");
    add_b(4, L"Marca de ritmo (gone)", L"L\u00ednea vertical con tiempo transcurrido de ventana", L"pacing tick ritmo marca",
        &cfg::Settings::cuotas_pacing_tick);
    add_i(4, L"Intervalo OpenCode", L"Segundos entre actualizaciones autom\u00e1ticas", L"refresh interval segundos actualizar",
        &cfg::Settings::cuotas_refresh_sec, 30, 600, 30, L" s");

    // 5: Taskbar Tweaks (Windhawk-free)
    add_b(5, L"Ocultar bot\u00f3n Inicio", L"Equivalente a hide-start-button de Windhawk (XAML TAP)", L"windhawk start inicio ocultar taskbar",
        &cfg::Settings::tb_hide_start);
    add_b(5, L"Ocultar Centro de Control", L"Oculta ControlCenterButton (Wi-Fi/Volumen/Bater\u00eda)", L"windhawk control center ocultar taskbar",
        &cfg::Settings::tb_hide_control_center);
}

static void rebuild_layout() {
    g_rows.clear();
    std::wstring ql = to_lower_w(g_search);
    while (!ql.empty() && ql.front() == L' ') ql.erase(ql.begin());
    while (!ql.empty() && ql.back() == L' ') ql.pop_back();
    bool searching = !ql.empty();

    float y = 14.0f;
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
        float h = (it.kind == CtrlKind::Choice || it.kind == CtrlKind::ColorPreset) ? 84.0f : 62.0f;
        g_rows.push_back({ i, y, h, false, it.sec });
        y += h + 8.0f;
    }
    if (!searching && g_sec == 5) {
        y += 88.0f; // space for Apply / Revert action card
    }
    float view_h = (float)(WIN_H - TOPBAR_H - 12);
    g_scroll_max = std::max(0.0f, y + 14.0f - view_h);
    g_scroll = std::clamp(g_scroll, 0.0f, g_scroll_max);
    g_scroll_vis.target = g_scroll;
}

static void render() {
    if (!g_surf.begin()) return;
    g_surf.clear(0, 0, 0, 0);
    g_hits.clear();

    float r_card = ui::card_radius();
    float r_item = ui::item_radius();
    bool dark = g_theme.dark;
    float fg = g_theme.fg(), sa = g_theme.sec_a();
    float ac_r = g_theme.ar, ac_g = g_theme.ag, ac_b = g_theme.ab;

    g_surf.glass_panel(0, 0, WIN_W, WIN_H, r_card, dark);

    // Sidebar backdrop
    g_surf.fill_round(0, 0, SIDEBAR_W, WIN_H, r_card, dark ? 0.0f : 0.0f, dark ? 0.0f : 0.0f, dark ? 0.0f : 0.0f, dark ? 0.24f : 0.035f);
    g_surf.line(SIDEBAR_W, 0, SIDEBAR_W, WIN_H, 1.0f, fg, fg, fg, ui::ds::DIVIDER_A);

    // Brand header
    g_surf.fill_round(18.0f, 18.0f, 26.0f, 26.0f, 7.0f, ac_r, ac_g, ac_b, 0.22f);
    g_surf.text(L"C+", 18.0f, 18.0f, 26.0f, 26.0f, 11.5f, 800, 1, ac_r, ac_g, ac_b, 1.0f);
    g_surf.text_display(L"cplusplushell", 52.0f, 14.0f, 150.0f, 20.0f, 14.5f, 700, 0, fg, fg, fg, 0.96f);
    g_surf.text(L"Settings \u00b7 C++20", 52.0f, 32.0f, 150.0f, 14.0f, 10.5f, 400, 0, fg, fg, fg, sa);

    // Animated active sidebar indicator
    float nav_top = (float)(TOPBAR_H + 14);
    float nav_h = 38.0f;
    g_nav_y.target = nav_top + g_sec * (nav_h + 4.0f);
    if (g_search.empty()) {
        g_surf.fill_round(12.0f, g_nav_y.value, SIDEBAR_W - 24.0f, nav_h, r_item, ac_r, ac_g, ac_b, dark ? 0.16f : 0.12f);
        g_surf.fill_round(12.0f, g_nav_y.value + 9.0f, 3.0f, nav_h - 18.0f, 1.5f, ac_r, ac_g, ac_b, 1.0f);
    }
    for (int i = 0; i < kSecCount; ++i) {
        float sy = nav_top + i * (nav_h + 4.0f);
        bool act = g_search.empty() && (i == g_sec);
        if (!act && g_hover_sec == i) {
            g_surf.fill_round(12.0f, sy, SIDEBAR_W - 24.0f, nav_h, r_item, fg, fg, fg, dark ? ui::ds::HOVER_DARK : ui::ds::HOVER_LIGHT);
        }
        g_surf.glyph(kSections[i].glyph, 32.0f, sy + nav_h * 0.5f, 15.0f,
            act ? ac_r : fg, act ? ac_g : fg, act ? ac_b : fg, act ? 1.0f : 0.72f);
        g_surf.text(kSections[i].name, 50.0f, sy, SIDEBAR_W - 64.0f, nav_h, 12.5f, act ? 600 : 400, 0,
            fg, fg, fg, act ? 0.98f : 0.80f);
    }

    // Sidebar footer buttons
    float fb_y = WIN_H - 86.0f;
    g_surf.line(16.0f, fb_y - 10.0f, SIDEBAR_W - 16.0f, fb_y - 10.0f, 1.0f, fg, fg, fg, ui::ds::DIVIDER_A);
    auto draw_side_btn = [&](float by, const wchar_t *lbl, int id) {
        bool hov = (g_hover_btn == id);
        g_surf.fill_round(14.0f, by, SIDEBAR_W - 28.0f, 32.0f, r_item, fg, fg, fg, hov ? (dark ? 0.11f : 0.08f) : (dark ? 0.05f : 0.035f));
        g_surf.text(lbl, 14.0f, by, SIDEBAR_W - 28.0f, 32.0f, 11.5f, 500, 1, fg, fg, fg, hov ? 0.96f : 0.78f);
    };
    draw_side_btn(fb_y, L"Restaurar defaults", 3);
    draw_side_btn(fb_y + 38.0f, L"Abrir settings.json", 4);

    // Top bar: Search input + live saved pill + window buttons
    g_surf.line(SIDEBAR_W, TOPBAR_H, WIN_W, TOPBAR_H, 1.0f, fg, fg, fg, ui::ds::DIVIDER_A);
    float sx = SIDEBAR_W + PAD_X, sy = 14.0f, sw = 330.0f, sh = 32.0f;
    g_surf.fill_round(sx, sy, sw, sh, r_item, fg, fg, fg, dark ? 0.07f : 0.045f);
    g_surf.stroke_round(sx + 0.5f, sy + 0.5f, sw - 1.0f, sh - 1.0f, r_item, 1.0f,
        g_search_focus ? ac_r : fg, g_search_focus ? ac_g : fg, g_search_focus ? ac_b : fg,
        g_search_focus ? 0.75f : (dark ? 0.12f : 0.10f));
    g_surf.icon_search(sx + 16.0f, sy + sh * 0.5f, 13.0f, fg, fg, fg, 0.62f);
    if (g_search.empty()) {
        g_surf.text(L"Buscar ajustes en todos los m\u00f3dulos\u2026", sx + 32.0f, sy, sw - 40.0f, sh, 12.0f, 400, 0, fg, fg, fg, sa);
    } else {
        g_surf.text(g_search, sx + 32.0f, sy, sw - 42.0f, sh, 12.0f, 500, 0, fg, fg, fg, 0.96f);
    }

    // Status pill
    ULONGLONG since = GetTickCount64() - g_saved_ms;
    if (g_saved_ms > 0 && since < 3600) {
        std::wstring st = g_tweak_status_msg ? g_status_note : L"Guardado \u00b7 En vivo";
        float pw = g_surf.measure(st, 11.0f, 600) + 18.0f;
        float px = WIN_W - 88.0f - pw;
        g_surf.fill_round(px, 17.0f, pw, 26.0f, 13.0f, ac_r, ac_g, ac_b, 0.18f);
        g_surf.text(st, px, 17.0f, pw, 26.0f, 11.0f, 600, 1, ac_r, ac_g, ac_b, 1.0f);
    }

    // Window minimize / close buttons
    if (g_hover_btn == 2) g_surf.fill_round(WIN_W - 76.0f, 16.0f, 28.0f, 28.0f, 6.0f, fg, fg, fg, 0.09f);
    g_surf.line(WIN_W - 67.0f, 30.0f, WIN_W - 57.0f, 30.0f, 1.3f, fg, fg, fg, 0.78f);
    if (g_hover_btn == 1) g_surf.fill_round(WIN_W - 42.0f, 16.0f, 28.0f, 28.0f, 6.0f, 0.90f, 0.25f, 0.25f, 0.85f);
    g_surf.icon_close(WIN_W - 28.0f, 30.0f, 9.5f, g_hover_btn == 1 ? 1.0f : fg, g_hover_btn == 1 ? 1.0f : fg, g_hover_btn == 1 ? 1.0f : fg, 0.86f);

    // Content viewport clipped
    float cx0 = (float)(SIDEBAR_W + PAD_X);
    float cw = (float)(WIN_W - SIDEBAR_W - PAD_X * 2 - 6);
    float vy0 = (float)TOPBAR_H + 1.0f;
    float vh = (float)(WIN_H - TOPBAR_H - 2);
    g_surf.rt->PushAxisAlignedClip(D2D1::RectF((float)SIDEBAR_W + 1.0f, vy0, (float)WIN_W - 1.0f, (float)WIN_H - 1.0f), D2D1_ANTIALIAS_MODE_ALIASED);

    float sc_off = g_scroll_vis.value;
    bool searching = !g_search.empty();
    if (!searching) {
        float hy = vy0 + 16.0f - sc_off;
        // Shift rows down by section header height
        g_surf.text_display(kSections[g_sec].name, cx0, hy, cw, 26.0f, 19.0f, 700, 0, fg, fg, fg, 0.98f);
        g_surf.text(kSections[g_sec].sub, cx0, hy + 26.0f, cw, 16.0f, 12.0f, 400, 0, fg, fg, fg, sa);
    }
    float base_y = vy0 + (searching ? 6.0f : 56.0f) - sc_off;

    if (g_rows.empty()) {
        g_surf.text(L"No se encontraron ajustes para esa b\u00fasqueda.", cx0, base_y + 40.0f, cw, 32.0f, 13.0f, 500, 1, fg, fg, fg, sa);
    }

    for (size_t ri = 0; ri < g_rows.size(); ++ri) {
        auto &rl = g_rows[ri];
        float ry = base_y + rl.y;
        if (ry + rl.h < vy0 - 20.0f || ry > WIN_H + 20.0f) continue;

        if (rl.is_hdr) {
            g_surf.text(kSections[rl.hdr_sec].name, cx0 + 2.0f, ry + 4.0f, cw, 22.0f, 11.0f, 700, 0, ac_r, ac_g, ac_b, 0.95f);
            continue;
        }
        auto &it = g_items[rl.item_idx];
        bool hov = (g_hover_row == (int)ri);
        g_surf.fill_round(cx0, ry, cw, rl.h, r_item, fg, fg, fg, dark ? (hov ? 0.065f : 0.042f) : (hov ? 0.048f : 0.028f));
        g_surf.stroke_round(cx0 + 0.5f, ry + 0.5f, cw - 1.0f, rl.h - 1.0f, r_item, 1.0f, fg, fg, fg, dark ? 0.08f : 0.07f);

        float text_w = (it.kind == CtrlKind::Choice || it.kind == CtrlKind::ColorPreset) ? (cw - 32.0f) : (cw - 196.0f);
        float ty = (it.kind == CtrlKind::Choice || it.kind == CtrlKind::ColorPreset) ? (ry + 9.0f) : (ry + 11.0f);
        g_surf.text(it.title, cx0 + 14.0f, ty, text_w, 20.0f, 13.0f, 600, 0, fg, fg, fg, 0.96f);
        g_surf.text(it.desc, cx0 + 14.0f, ty + 20.0f, text_w, 16.0f, 11.0f, 400, 0, fg, fg, fg, sa);

        if (it.kind == CtrlKind::Toggle) {
            bool on = it.get_b();
            float tw = 40.0f, th = 22.0f;
            float tx = cx0 + cw - tw - 16.0f;
            float tty = ry + (rl.h - th) * 0.5f;
            g_surf.fill_round(tx, tty, tw, th, 11.0f, on ? ac_r : fg, on ? ac_g : fg, on ? ac_b : fg, on ? 0.95f : (dark ? 0.16f : 0.18f));
            float kx = on ? (tx + tw - 18.0f) : (tx + 4.0f);
            g_surf.fill_circle(kx + 7.0f, tty + 11.0f, 7.0f, 1.0f, 1.0f, 1.0f, 0.98f);
            g_hits.push_back({ rl.item_idx, { (LONG)tx - 6, (LONG)tty - 6, (LONG)(tx + tw + 6), (LONG)(tty + th + 6) }, 0, 0 });
        } else if (it.kind == CtrlKind::Choice) {
            std::string cur = it.get_s();
            float bx = cx0 + 14.0f, by = ry + 52.0f;
            for (int oi = 0; oi < (int)it.opts.size(); ++oi) {
                float ow = g_surf.measure(it.opts[oi].label, 11.0f, 600) + 20.0f;
                bool sel = (cur == it.opts[oi].val);
                g_surf.fill_round(bx, by, ow, 22.0f, 6.0f, sel ? ac_r : fg, sel ? ac_g : fg, sel ? ac_b : fg, sel ? 0.92f : (dark ? 0.08f : 0.06f));
                float tr = sel ? (dark ? 0.05f : 1.0f) : fg;
                g_surf.text(it.opts[oi].label, bx, by, ow, 22.0f, 11.0f, sel ? 700 : 500, 1, tr, tr, tr, sel ? 0.98f : 0.85f);
                g_hits.push_back({ rl.item_idx, { (LONG)bx, (LONG)by, (LONG)(bx + ow), (LONG)(by + 22.0f) }, 1, oi });
                bx += ow + 6.0f;
            }
        } else if (it.kind == CtrlKind::ColorPreset) {
            std::string cur = it.get_s();
            float bx = cx0 + 14.0f, by = ry + 52.0f;
            for (int oi = 0; oi < (int)it.opts.size(); ++oi) {
                unsigned ir = 255, ig = 255, ib = 255;
                sscanf_s(it.opts[oi].val.c_str(), "#%02x%02x%02x", &ir, &ig, &ib);
                bool sel = (_stricmp(cur.c_str(), it.opts[oi].val.c_str()) == 0);
                g_surf.fill_round(bx, by, 58.0f, 22.0f, 6.0f, ir/255.f, ig/255.f, ib/255.f, sel ? 1.0f : 0.72f);
                if (sel) g_surf.stroke_round(bx - 1.5f, by - 1.5f, 61.0f, 25.0f, 7.0f, 1.5f, fg, fg, fg, 0.95f);
                g_hits.push_back({ rl.item_idx, { (LONG)bx, (LONG)by, (LONG)(bx + 58.0f), (LONG)(by + 22.0f) }, 1, oi });
                bx += 66.0f;
            }
        } else if (it.kind == CtrlKind::IntRange) {
            int val = it.get_i();
            float rx = cx0 + cw - 144.0f, ry2 = ry + (rl.h - 26.0f) * 0.5f;
            g_surf.fill_round(rx, ry2, 26.0f, 26.0f, 6.0f, fg, fg, fg, dark ? 0.09f : 0.07f);
            g_surf.text(L"\u2212", rx, ry2, 26.0f, 26.0f, 13.0f, 600, 1, fg, fg, fg, 0.92f);
            g_hits.push_back({ rl.item_idx, { (LONG)rx, (LONG)ry2, (LONG)(rx + 26.0f), (LONG)(ry2 + 26.0f) }, 2, 0 });

            wchar_t lbl[32]; swprintf_s(lbl, L"%d%s", val, it.unit);
            g_surf.text_tabular(lbl, rx + 28.0f, ry2, 72.0f, 26.0f, 12.0f, 600, 1, fg, fg, fg, 0.96f);

            float px = rx + 102.0f;
            g_surf.fill_round(px, ry2, 26.0f, 26.0f, 6.0f, fg, fg, fg, dark ? 0.09f : 0.07f);
            g_surf.text(L"+", px, ry2, 26.0f, 26.0f, 13.0f, 600, 1, fg, fg, fg, 0.92f);
            g_hits.push_back({ rl.item_idx, { (LONG)px, (LONG)ry2, (LONG)(px + 26.0f), (LONG)(ry2 + 26.0f) }, 3, 0 });
        } else if (it.kind == CtrlKind::FloatRange) {
            float val = it.get_f();
            float ratio = std::clamp((val - it.fmin) / (it.fmax - it.fmin), 0.0f, 1.0f);
            float sx2 = cx0 + cw - 178.0f, sw2 = 112.0f, sy2 = ry + rl.h * 0.5f;
            g_surf.fill_round(sx2, sy2 - 2.0f, sw2, 4.0f, 2.0f, fg, fg, fg, ui::ds::TRACK_A);
            g_surf.fill_round(sx2, sy2 - 2.0f, sw2 * ratio, 4.0f, 2.0f, ac_r, ac_g, ac_b, 0.96f);
            g_surf.fill_circle(sx2 + sw2 * ratio, sy2, 6.0f, ac_r, ac_g, ac_b, 1.0f);
            wchar_t lbl[16]; swprintf_s(lbl, L"%d%%", (int)lroundf(val * 100.0f));
            g_surf.text_tabular(lbl, cx0 + cw - 58.0f, ry, 42.0f, rl.h, 12.0f, 600, 2, fg, fg, fg, 0.94f);
            g_hits.push_back({ rl.item_idx, { (LONG)sx2 - 6, (LONG)ry + 12, (LONG)(sx2 + sw2 + 6), (LONG)(ry + rl.h - 12) }, 4, 0 });
        }
    }

    // Extra info & action card on Taskbar Tweaks page
    if (!searching && g_sec == 5) {
        float ay = base_y + (g_rows.empty() ? 14.0f : (g_rows.back().y + g_rows.back().h + 16.0f));
        g_surf.fill_round(cx0, ay, cw, 82.0f, r_item, ac_r, ac_g, ac_b, dark ? 0.08f : 0.06f);
        g_surf.stroke_round(cx0 + 0.5f, ay + 0.5f, cw - 1.0f, 81.0f, r_item, 1.0f, ac_r, ac_g, ac_b, 0.25f);
        g_surf.text(L"Control directo sobre Explorer (XAML TAP)", cx0 + 14.0f, ay + 10.0f, cw - 28.0f, 18.0f, 12.5f, 600, 0, fg, fg, fg, 0.96f);
        g_surf.text(L"Si ya us\u00e1s Windhawk, dej\u00e1 estos toggles apagados para evitar conflictos. Pod\u00e9s aplicar o restaurar la taskbar en cualquier momento.",
            cx0 + 14.0f, ay + 28.0f, cw - 28.0f, 20.0f, 10.5f, 400, 0, fg, fg, fg, sa);
        float bx1 = cx0 + 14.0f, by1 = ay + 50.0f;
        g_surf.fill_round(bx1, by1, 134.0f, 24.0f, 6.0f, ac_r, ac_g, ac_b, g_hover_btn == 6 ? 1.0f : 0.88f);
        float bt = dark ? 0.05f : 1.0f;
        g_surf.text(L"Aplicar a taskbar", bx1, by1, 134.0f, 24.0f, 11.0f, 700, 1, bt, bt, bt, 0.98f);
        g_hits.push_back({ -1, { (LONG)bx1, (LONG)by1, (LONG)(bx1 + 134.0f), (LONG)(by1 + 24.0f) }, 6, 0 });

        float bx2 = bx1 + 144.0f;
        g_surf.fill_round(bx2, by1, 120.0f, 24.0f, 6.0f, fg, fg, fg, g_hover_btn == 7 ? 0.14f : 0.08f);
        g_surf.text(L"Restaurar todo", bx2, by1, 120.0f, 24.0f, 11.0f, 600, 1, fg, fg, fg, 0.92f);
        g_hits.push_back({ -1, { (LONG)bx2, (LONG)by1, (LONG)(bx2 + 120.0f), (LONG)(by1 + 24.0f) }, 7, 0 });
    }

    // Slim scrollbar
    if (g_scroll_max > 2.0f) {
        float track_h = vh - 12.0f;
        float thumb_h = std::max(32.0f, track_h * (vh / (vh + g_scroll_max)));
        float ty = vy0 + 6.0f + (track_h - thumb_h) * (g_scroll_vis.value / g_scroll_max);
        g_surf.fill_round(WIN_W - 8.0f, ty, 4.0f, thumb_h, 2.0f, fg, fg, fg, 0.24f);
    }

    g_surf.rt->PopAxisAlignedClip();
    g_surf.glass_rim(0, 0, WIN_W, WIN_H, r_card, dark);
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
        ui::apply_window_style(g_hwnd, g_theme.dark, WIN_W, WIN_H);
        render();
        return 0;
    }
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(hwnd, &ps); EndPaint(hwnd, &ps); render(); return 0; }
    case WM_TIMER: {
        double now = ui::now_sec();
        float dt = (float)(now - g_last_t); g_last_t = now;
        bool m = g_scroll_vis.step(dt);
        m |= g_nav_y.step(dt);
        render();
        bool keep_status = g_saved_ms > 0 && (GetTickCount64() - g_saved_ms < 3700);
        if (!m && !keep_status) KillTimer(hwnd, 1);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        g_scroll = std::clamp(g_scroll - (d > 0 ? 54.0f : -54.0f), 0.0f, g_scroll_max);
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
            float fb_y = WIN_H - 86.0f;
            if (y >= fb_y && y <= fb_y + 32.0f) nb = 3;
            else if (y >= fb_y + 38.0f && y <= fb_y + 70.0f) nb = 4;
        }
        if (y >= 14 && y <= 46) {
            if (x >= WIN_W - 42 && x <= WIN_W - 14) nb = 1;
            else if (x >= WIN_W - 76 && x <= WIN_W - 48) nb = 2;
        }
        POINT pt{ x, y };
        for (auto &hz : g_hits) {
            if ((hz.action == 6 || hz.action == 7) && PtInRect(&hz.rc, pt)) { nb = hz.action; break; }
        }
        if (x > SIDEBAR_W && y > TOPBAR_H) {
            float base_y = (float)TOPBAR_H + 1.0f + (g_search.empty() ? 56.0f : 6.0f) - g_scroll_vis.value;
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
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        // Window controls
        if (y >= 14 && y <= 46 && x >= WIN_W - 42 && x <= WIN_W - 14) { DestroyWindow(hwnd); return 0; }
        if (y >= 14 && y <= 46 && x >= WIN_W - 76 && x <= WIN_W - 48) { ShowWindow(hwnd, SW_MINIMIZE); return 0; }
        // Search box focus
        float sx = SIDEBAR_W + PAD_X, sw = 330.0f;
        if (x >= sx && x <= sx + sw && y >= 14 && y <= 46) {
            g_search_focus = true; render(); return 0;
        }
        g_search_focus = false;
        // Drag topbar / brand header
        if ((y <= TOPBAR_H && x > SIDEBAR_W + 370 && x < WIN_W - 84) || (y <= TOPBAR_H && x < SIDEBAR_W)) {
            ReleaseCapture();
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        }
        // Sidebar nav
        if (x >= 12 && x <= SIDEBAR_W - 12) {
            float nav_top = (float)(TOPBAR_H + 14);
            for (int i = 0; i < kSecCount; ++i) {
                float sy = nav_top + i * 42.0f;
                if (y >= sy && y <= sy + 38.0f) {
                    g_sec = i; g_search.clear(); g_scroll = 0.0f; g_scroll_vis.snap(0.0f);
                    rebuild_layout();
                    g_last_t = ui::now_sec();
                    SetTimer(hwnd, 1, g_frame_ms, nullptr);
                    render();
                    return 0;
                }
            }
            float fb_y = WIN_H - 86.0f;
            if (y >= fb_y && y <= fb_y + 32.0f) {
                g_cfg = cfg::Settings{};
                save_live(L"Defaults restaurados");
                SetTimer(hwnd, 1, g_frame_ms, nullptr);
                render(); return 0;
            }
            if (y >= fb_y + 38.0f && y <= fb_y + 70.0f) {
                ShellExecuteW(nullptr, nullptr, cfg::file_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return 0;
            }
        }
        // Control hit tests
        POINT pt{ x, y };
        for (auto &hz : g_hits) {
            if (!PtInRect(&hz.rc, pt)) continue;
            if (hz.action == 6) { run_taskbar_tweaks(false); SetTimer(hwnd, 1, g_frame_ms, nullptr); render(); return 0; }
            if (hz.action == 7) { run_taskbar_tweaks(true); SetTimer(hwnd, 1, g_frame_ms, nullptr); render(); return 0; }
            auto &it = g_items[hz.item_idx];
            if (hz.action == 0) it.set_b(!it.get_b());
            else if (hz.action == 1) it.set_s(it.opts[hz.opt_idx].val);
            else if (hz.action == 2) it.set_i(std::max(it.imin, it.get_i() - it.istep));
            else if (hz.action == 3) it.set_i(std::min(it.imax, it.get_i() + it.istep));
            else if (hz.action == 4) { g_drag_item = hz.item_idx; g_drag_rc = hz.rc; SetCapture(hwnd); apply_drag(x); }
            SetTimer(hwnd, 1, g_frame_ms, nullptr);
            render();
            return 0;
        }
        render();
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_drag_item >= 0) { ReleaseCapture(); g_drag_item = -1; }
        return 0;
    case WM_CHAR:
        if (g_search_focus && wp >= 32 && wp != 127) {
            g_search.push_back((wchar_t)wp);
            g_scroll = 0.0f; g_scroll_vis.snap(0.0f);
            rebuild_layout(); render();
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_BACK && g_search_focus && !g_search.empty()) {
            g_search.pop_back(); rebuild_layout(); render();
        } else if (wp == VK_ESCAPE) {
            if (!g_search.empty()) { g_search.clear(); rebuild_layout(); render(); }
            else DestroyWindow(hwnd);
        } else if (wp == 'F' && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) {
            g_search_focus = true; render();
        }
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
            ShowWindow(ex, SW_RESTORE);
            SetForegroundWindow(ex);
        }
        return 0;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_cfg = cfg::get(true);
    g_theme.refresh();
    g_eng.init();
    init_items();
    rebuild_layout();

    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"CplusplushellSettingsWnd";
    RegisterClassW(&wc);

    RECT wa{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + (wa.right - wa.left - WIN_W) / 2;
    int y = wa.top + (wa.bottom - wa.top - WIN_H) / 2;
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"CplusplushellSettingsWnd", L"cplusplushell Settings",
        WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU, x, y, WIN_W, WIN_H, nullptr, nullptr, hi, nullptr);
    ui::apply_window_style(g_hwnd, g_theme.dark, WIN_W, WIN_H);
    g_surf.open(&g_eng, g_hwnd, WIN_W, WIN_H);
    g_frame_ms = ui::refresh_interval_ms();
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    render();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    CoUninitialize();
    CloseHandle(mtx);
    return 0;
}
