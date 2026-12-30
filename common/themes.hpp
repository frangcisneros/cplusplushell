#pragma once
#include "settings.hpp"
#include <winhttp.h>
#include <vector>
#include <string>
#include <cstdio>

namespace themes {

struct ThemePreset {
    std::string id;
    std::wstring name;
    std::wstring author;
    std::wstring desc;
    std::wstring tags;
    std::string category = "audioband"; // audioband | spotify | minimal | plasma | user
    std::string source = "builtin";     // builtin | community | user
    std::wstring file_path;             // populated for user presets

    // Global appearance fields
    std::string material = "obsidian-flat";
    float opacity = 0.99f;
    std::string corners = "win11-8";
    std::string theme_mode = "system";
    std::string accent_mode = "album-shared";
    std::string accent_hex = "#38BDF8";
    std::string motion = "smooth-playful";

    // Media Pill & deeply customizable taskbar fields
    std::string media_popup_style = "cover-bleed";
    std::string media_lyrics_mode = "off";
    bool media_show_wave = false;
    int media_wave_bands = 10;
    std::string media_wave_style = "mirror";
    std::string media_wave_pos = "right";
    int media_wave_width = 50;
    int media_wave_bar_w = 3;
    bool media_wave_peaks = true;
    int media_title_max_w = 210;

    bool media_tb_show_cover = true;
    std::string media_tb_cover_pos = "left";
    int media_tb_cover_size = 32;
    int media_tb_cover_radius = 4;
    bool media_tb_cover_border = true;

    bool media_tb_show_title = true;
    bool media_tb_show_artist = true;
    int media_tb_title_size = 12;
    int media_tb_artist_size = 11;
    int media_tb_time_size = 10;
    std::string media_tb_text_color_mode = "auto";
    std::string media_tb_text_color_hex = "#FFFFFF";

    bool media_tb_show_controls = true;
    std::string media_tb_btn_order = "SPKNRL";
    bool media_tb_btn_shuffle = false;
    bool media_tb_btn_like = false;
    bool media_tb_btn_prev = true;
    bool media_tb_btn_play = true;
    bool media_tb_btn_next = true;
    bool media_tb_btn_repeat = false;
    std::string media_tb_icon_style = "fluent";
    int media_tb_icon_size = 11;
    int media_tb_btn_box_w = 22;
    int media_tb_btn_gap = 2;
    std::string media_tb_icon_color_mode = "auto";
    std::string media_tb_icon_color_hex = "#FFFFFF";
    std::string media_tb_active_color_mode = "global";
    std::string media_tb_active_color_hex = "";

    bool media_tb_show_progress = true;
    bool media_tb_show_time = false;
    std::string media_tb_progress_style = "stacked";
    int media_tb_progress_width = 120;
    int media_tb_progress_h = 3;
    bool media_tb_progress_thumb = true;
    std::string media_tb_prog_fg_mode = "global";
    std::string media_tb_prog_fg_hex = "";
    std::string media_tb_prog_bg_mode = "auto";
    std::string media_tb_prog_bg_hex = "";

    std::string media_tb_wave_color_mode = "global";
    std::string media_tb_wave_color_hex = "#38BDF8";
    std::string media_tb_lyrics_color_mode = "global";
    std::string media_tb_lyrics_color_hex = "#38BDF8";

    int media_tb_height = 44;
    int media_tb_padding_x = 6;
    int media_tb_section_gap = 8;
    std::string media_tb_bg_mode = "transparent";
    std::string media_tb_bg_hex = "#18191E";
    float media_tb_bg_opacity = 0.85f;
    bool media_tb_border = false;

    std::string vol_style = "block-meter";
    std::string spot_style = "smooth-glass";
};

inline std::wstring w_from_u8(const std::string &s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

inline std::string u8_from_w(const std::wstring &w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::wstring themes_dir() {
    std::wstring d = cfg::dir_path();
    if (d.empty()) return {};
    std::wstring td = d + L"\\themes";
    CreateDirectoryW(td.c_str(), nullptr);
    return td;
}

inline std::wstring community_cache_path() {
    std::wstring d = themes_dir();
    return d.empty() ? L"" : (d + L"\\community_cache.json");
}

inline void apply_theme(cfg::Settings &c, const ThemePreset &t) {
    c.active_theme = t.id;
    c.material = t.material;
    c.opacity = t.opacity;
    c.corners = t.corners;
    c.theme_mode = t.theme_mode;
    c.accent_mode = t.accent_mode;
    c.accent_hex = t.accent_hex;
    c.motion = t.motion;

    c.media_popup_style = t.media_popup_style;
    c.media_lyrics_mode = t.media_lyrics_mode;
    c.media_show_wave = t.media_show_wave;
    c.media_wave_bands = t.media_wave_bands;
    c.media_wave_style = t.media_wave_style;
    c.media_wave_pos = t.media_wave_pos;
    c.media_wave_width = t.media_wave_width;
    c.media_wave_bar_w = t.media_wave_bar_w;
    c.media_wave_peaks = t.media_wave_peaks;
    c.media_title_max_w = t.media_title_max_w;

    c.media_tb_show_cover = t.media_tb_show_cover;
    c.media_tb_cover_pos = t.media_tb_cover_pos;
    c.media_tb_cover_size = t.media_tb_cover_size;
    c.media_tb_cover_radius = t.media_tb_cover_radius;
    c.media_tb_cover_border = t.media_tb_cover_border;

    c.media_tb_show_title = t.media_tb_show_title;
    c.media_tb_show_artist = t.media_tb_show_artist;
    c.media_tb_title_size = t.media_tb_title_size;
    c.media_tb_artist_size = t.media_tb_artist_size;
    c.media_tb_time_size = t.media_tb_time_size;
    c.media_tb_text_color_mode = t.media_tb_text_color_mode;
    c.media_tb_text_color_hex = t.media_tb_text_color_hex;

    c.media_tb_show_controls = t.media_tb_show_controls;
    c.media_tb_btn_order = t.media_tb_btn_order;
    c.media_tb_btn_shuffle = t.media_tb_btn_shuffle;
    c.media_tb_btn_like = t.media_tb_btn_like;
    c.media_tb_btn_prev = t.media_tb_btn_prev;
    c.media_tb_btn_play = t.media_tb_btn_play;
    c.media_tb_btn_next = t.media_tb_btn_next;
    c.media_tb_btn_repeat = t.media_tb_btn_repeat;
    c.media_tb_icon_style = t.media_tb_icon_style;
    c.media_tb_icon_size = t.media_tb_icon_size;
    c.media_tb_btn_box_w = t.media_tb_btn_box_w;
    c.media_tb_btn_gap = t.media_tb_btn_gap;
    c.media_tb_icon_color_mode = t.media_tb_icon_color_mode;
    c.media_tb_icon_color_hex = t.media_tb_icon_color_hex;
    c.media_tb_active_color_mode = !t.media_tb_active_color_hex.empty() && t.media_tb_active_color_mode == "global" ? "custom" : t.media_tb_active_color_mode;
    c.media_tb_active_color_hex = t.media_tb_active_color_hex;

    c.media_tb_show_progress = t.media_tb_show_progress;
    c.media_tb_show_time = t.media_tb_show_time;
    c.media_tb_progress_style = t.media_tb_progress_style;
    c.media_tb_progress_width = t.media_tb_progress_width;
    c.media_tb_progress_h = t.media_tb_progress_h;
    c.media_tb_progress_thumb = t.media_tb_progress_thumb;
    c.media_tb_prog_fg_mode = !t.media_tb_prog_fg_hex.empty() && t.media_tb_prog_fg_mode == "global" ? "custom" : t.media_tb_prog_fg_mode;
    c.media_tb_prog_fg_hex = t.media_tb_prog_fg_hex;
    c.media_tb_prog_bg_mode = !t.media_tb_prog_bg_hex.empty() && t.media_tb_prog_bg_mode == "auto" ? "custom" : t.media_tb_prog_bg_mode;
    c.media_tb_prog_bg_hex = t.media_tb_prog_bg_hex;

    c.media_tb_wave_color_mode = t.media_tb_wave_color_mode;
    c.media_tb_wave_color_hex = t.media_tb_wave_color_hex;
    c.media_tb_lyrics_color_mode = t.media_tb_lyrics_color_mode;
    c.media_tb_lyrics_color_hex = t.media_tb_lyrics_color_hex;

    c.media_tb_height = t.media_tb_height;
    c.media_tb_padding_x = t.media_tb_padding_x;
    c.media_tb_section_gap = t.media_tb_section_gap;
    c.media_tb_bg_mode = t.media_tb_bg_mode;
    c.media_tb_bg_hex = t.media_tb_bg_hex;
    c.media_tb_bg_opacity = t.media_tb_bg_opacity;
    c.media_tb_border = t.media_tb_border;

    c.vol_style = t.vol_style;
    c.spot_style = t.spot_style;
    c.clamp();
}

inline ThemePreset from_settings(const cfg::Settings &c, const std::string &id,
                                 const std::wstring &name, const std::wstring &author,
                                 const std::wstring &desc, const std::wstring &tags) {
    ThemePreset t;
    t.id = id; t.name = name; t.author = author; t.desc = desc; t.tags = tags;
    t.category = "user"; t.source = "user";
    t.material = c.material; t.opacity = c.opacity; t.corners = c.corners;
    t.theme_mode = c.theme_mode; t.accent_mode = c.accent_mode; t.accent_hex = c.accent_hex; t.motion = c.motion;
    t.media_popup_style = c.media_popup_style; t.media_lyrics_mode = c.media_lyrics_mode;
    t.media_show_wave = c.media_show_wave; t.media_wave_bands = c.media_wave_bands;
    t.media_wave_style = c.media_wave_style; t.media_wave_pos = c.media_wave_pos;
    t.media_wave_width = c.media_wave_width; t.media_wave_bar_w = c.media_wave_bar_w; t.media_wave_peaks = c.media_wave_peaks;
    t.media_title_max_w = c.media_title_max_w;
    t.media_tb_show_cover = c.media_tb_show_cover; t.media_tb_cover_pos = c.media_tb_cover_pos;
    t.media_tb_cover_size = c.media_tb_cover_size; t.media_tb_cover_radius = c.media_tb_cover_radius; t.media_tb_cover_border = c.media_tb_cover_border;
    t.media_tb_show_title = c.media_tb_show_title; t.media_tb_show_artist = c.media_tb_show_artist;
    t.media_tb_title_size = c.media_tb_title_size; t.media_tb_artist_size = c.media_tb_artist_size;
    t.media_tb_time_size = c.media_tb_time_size; t.media_tb_text_color_mode = c.media_tb_text_color_mode; t.media_tb_text_color_hex = c.media_tb_text_color_hex;
    t.media_tb_show_controls = c.media_tb_show_controls; t.media_tb_btn_order = c.media_tb_btn_order;
    t.media_tb_btn_shuffle = c.media_tb_btn_shuffle; t.media_tb_btn_like = c.media_tb_btn_like;
    t.media_tb_btn_prev = c.media_tb_btn_prev; t.media_tb_btn_play = c.media_tb_btn_play;
    t.media_tb_btn_next = c.media_tb_btn_next; t.media_tb_btn_repeat = c.media_tb_btn_repeat;
    t.media_tb_icon_style = c.media_tb_icon_style; t.media_tb_icon_size = c.media_tb_icon_size;
    t.media_tb_btn_box_w = c.media_tb_btn_box_w; t.media_tb_btn_gap = c.media_tb_btn_gap;
    t.media_tb_icon_color_mode = c.media_tb_icon_color_mode; t.media_tb_icon_color_hex = c.media_tb_icon_color_hex;
    t.media_tb_active_color_mode = c.media_tb_active_color_mode; t.media_tb_active_color_hex = c.media_tb_active_color_hex;
    t.media_tb_show_progress = c.media_tb_show_progress; t.media_tb_show_time = c.media_tb_show_time;
    t.media_tb_progress_style = c.media_tb_progress_style; t.media_tb_progress_width = c.media_tb_progress_width;
    t.media_tb_progress_h = c.media_tb_progress_h; t.media_tb_progress_thumb = c.media_tb_progress_thumb;
    t.media_tb_prog_fg_mode = c.media_tb_prog_fg_mode; t.media_tb_prog_fg_hex = c.media_tb_prog_fg_hex;
    t.media_tb_prog_bg_mode = c.media_tb_prog_bg_mode; t.media_tb_prog_bg_hex = c.media_tb_prog_bg_hex;
    t.media_tb_wave_color_mode = c.media_tb_wave_color_mode; t.media_tb_wave_color_hex = c.media_tb_wave_color_hex;
    t.media_tb_lyrics_color_mode = c.media_tb_lyrics_color_mode; t.media_tb_lyrics_color_hex = c.media_tb_lyrics_color_hex;
    t.media_tb_height = c.media_tb_height; t.media_tb_padding_x = c.media_tb_padding_x; t.media_tb_section_gap = c.media_tb_section_gap;
    t.media_tb_bg_mode = c.media_tb_bg_mode; t.media_tb_bg_hex = c.media_tb_bg_hex; t.media_tb_bg_opacity = c.media_tb_bg_opacity; t.media_tb_border = c.media_tb_border;
    t.vol_style = c.vol_style; t.spot_style = c.spot_style;
    return t;
}

// Helper to set enabled buttons cleanly from an order string (e.g. "SPKNR", "LSPKNR", "PKN", "")
inline void set_btns(ThemePreset &t, const std::string &order) {
    t.media_tb_show_controls = !order.empty();
    t.media_tb_btn_order = order.empty() ? "SPKNRL" : order;
    t.media_tb_btn_shuffle = order.find('S') != std::string::npos;
    t.media_tb_btn_prev    = order.find('P') != std::string::npos;
    t.media_tb_btn_play    = order.find('K') != std::string::npos;
    t.media_tb_btn_next    = order.find('N') != std::string::npos;
    t.media_tb_btn_repeat  = order.find('R') != std::string::npos;
    t.media_tb_btn_like    = order.find('L') != std::string::npos;
}

// Full collection: Plasma presets + ALL 37 official AudioBand/CommunityProfiles presets!
inline std::vector<ThemePreset> builtin_themes() {
    std::vector<ThemePreset> out;
    auto push = [&](ThemePreset &&t) { out.push_back(std::move(t)); };

    // ==================== 1. PLASMA & FEATURED ====================
    {
        ThemePreset t;
        t.id = "plasma-classic"; t.name = L"Plasma Classic"; t.author = L"cplusplushell"; t.category = "plasma";
        t.desc = L"Original: letras sincronizadas, onda FFT de 10 bandas y visor cover-bleed";
        t.tags = L"Default \u00b7 Letras \u00b7 FFT";
        t.media_lyrics_mode = "left"; t.media_show_wave = true; t.media_title_max_w = 340;
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 5;
        t.media_tb_show_title = true; t.media_tb_show_artist = true;
        set_btns(t, ""); t.media_tb_show_progress = false; t.media_tb_show_time = false;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-barebones"; t.name = L"BareBones"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Iconico de AudioBand: portada, 5 controles outline arriba y barra blanca/negra con tiempos";
        t.tags = L"AudioBand \u00b7 Compacto \u00b7 Tiempos";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#FFFFFF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 34; t.media_tb_cover_radius = 5; t.media_tb_cover_border = false;
        t.media_tb_show_title = false; t.media_tb_show_artist = false;
        set_btns(t, "SPKNR"); t.media_tb_icon_style = "outline"; t.media_tb_icon_size = 13; t.media_tb_btn_box_w = 24; t.media_tb_btn_gap = 3;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 72; t.media_tb_progress_h = 4; t.media_tb_progress_thumb = false;
        t.media_tb_prog_fg_hex = "#FFFFFF"; t.media_tb_prog_bg_hex = "#000000"; t.media_tb_time_size = 12;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "audioband-classic"; t.name = L"AudioBand Classic + Like"; t.author = L"AudioBand Style"; t.category = "audioband";
        t.desc = L"Sin letras ni niveles: portada, t\u00edtulo, Shuffle/Prev/Play/Next/Me gusta y barrita con tiempos";
        t.tags = L"Controles \u00b7 Me gusta \u00b7 Tiempos";
        t.theme_mode = "dark"; t.accent_mode = "album-shared";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 5;
        t.media_tb_show_title = true; t.media_tb_show_artist = true; t.media_title_max_w = 210;
        set_btns(t, "SPKNL"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 11; t.media_tb_btn_box_w = 22;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 136; t.media_tb_progress_h = 3; t.media_tb_progress_thumb = true;
        push(std::move(t));
    }

    // ==================== 2. AUDIOBAND OFFICIAL PROFILES ====================
    {
        ThemePreset t;
        t.id = "ab-default"; t.name = L"AudioBand Default"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Perfil cl\u00e1sico de AudioBand: azul DodgerBlue, 5 controles SPKNR, portada y barra con tiempos";
        t.tags = L"AudioBand \u00b7 Azul \u00b7 Cl\u00e1sico";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_pos = "center"; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 200;
        set_btns(t, "SPKNR"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 13; t.media_tb_btn_box_w = 24;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 130; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        t.media_tb_time_size = 11;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-default-compact"; t.name = L"Default (Compact)"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Versi\u00f3n compacta del perfil Default de AudioBand ocupando menos barra";
        t.tags = L"AudioBand \u00b7 Compacto";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 13; t.media_tb_artist_size = 11; t.media_title_max_w = 130;
        set_btns(t, "SPKNR"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 11; t.media_tb_btn_box_w = 20;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 64; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        t.media_tb_time_size = 11;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-default-clean"; t.name = L"Default Clean"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Versi\u00f3n simplificada con acento cian #1ECEFF y controles RSPKN al frente";
        t.tags = L"AudioBand \u00b7 Cian \u00b7 Limpio";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1ECEFF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 34; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 200;
        set_btns(t, "RSPKN"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 14; t.media_tb_btn_box_w = 25;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 130; t.media_tb_progress_h = 3; t.media_tb_prog_fg_hex = "#1ECEFF"; t.media_tb_prog_bg_hex = "#696969";
        t.media_tb_time_size = 11;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-bigbuttons"; t.name = L"BigButtons"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Tres botones grandes (Atr\u00e1s, Play, Adelante) imposibles de errar + barra gruesa de 5 px";
        t.tags = L"AudioBand \u00b7 Botones grandes";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 180;
        set_btns(t, "PKN"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 16; t.media_tb_btn_box_w = 32; t.media_tb_btn_gap = 4;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 180; t.media_tb_progress_h = 5; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        t.media_tb_time_size = 12;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-blue-bar"; t.name = L"Blue Bar"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Caja gris oscura #2A2A2A, sin portada, t\u00edtulo grande 15 px, Play + Me gusta y barra azul superior";
        t.tags = L"AudioBand \u00b7 Barra superior";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = false; t.media_tb_show_title = true; t.media_tb_show_artist = false;
        t.media_tb_title_size = 15; t.media_title_max_w = 180;
        set_btns(t, "KL"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 12;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 3; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        t.media_tb_height = 34; t.media_tb_bg_mode = "custom"; t.media_tb_bg_hex = "#2A2A2A"; t.media_tb_bg_opacity = 0.95f;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-3-line"; t.name = L"3 Line"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Portada cuadrada 38 px, barra roja superior de 2 px, controles NSKP y tiempos";
        t.tags = L"AudioBand \u00b7 Rojo \u00b7 Barra arriba";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#FF3B30";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 38; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 11; t.media_title_max_w = 160;
        set_btns(t, "NSKP"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 12;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 2; t.media_tb_prog_fg_hex = "#FF0000"; t.media_tb_prog_bg_hex = "#B5B5B5";
        t.media_tb_time_size = 11;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-dynamic-bar"; t.name = L"Dynamic Bar"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Perfil ancho con portada 38 px, barra de progreso superior azul, controles NKPSL y tiempos";
        t.tags = L"AudioBand \u00b7 Ancho \u00b7 Barra arriba";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 38; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 220;
        set_btns(t, "NKPSL"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 14; t.media_tb_btn_box_w = 26;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#FFFFFF";
        t.media_tb_time_size = 12;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-qt-pie"; t.name = L"Qt Pie"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"El cl\u00e1sico tema rosa #FF6790 de AudioBand con barra violeta gruesa de 8 px y 6 controles";
        t.tags = L"AudioBand \u00b7 Rosa \u00b7 Violeta";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#7A28CB";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 36; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 13; t.media_tb_artist_size = 11; t.media_title_max_w = 150;
        set_btns(t, "PSKLNR"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 12;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 120; t.media_tb_progress_h = 7; t.media_tb_progress_thumb = false;
        t.media_tb_prog_fg_hex = "#7A28CB"; t.media_tb_prog_bg_hex = "#1D1E2C"; t.media_tb_time_size = 11;
        t.media_tb_bg_mode = "custom"; t.media_tb_bg_hex = "#FF6790"; t.media_tb_bg_opacity = 0.92f;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-show-everything"; t.name = L"Show Me EVERYTHING"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Muestra TODO a la vez: portada, t\u00edtulo largo, 6 botones LPKNSR, barra blanca y tiempos";
        t.tags = L"AudioBand \u00b7 Completo";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#FFFFFF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 28; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 10; t.media_title_max_w = 240;
        set_btns(t, "LPKNSR"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 11; t.media_tb_btn_box_w = 20;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 180; t.media_tb_progress_h = 3; t.media_tb_prog_fg_hex = "#FFFFFF"; t.media_tb_prog_bg_hex = "#4D4D4D";
        t.media_tb_time_size = 9;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-simplecompact"; t.name = L"SimpleCompact"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Simple y directo: portada a la derecha, t\u00edtulo grande 14 px, LPKN y barra azul";
        t.tags = L"AudioBand \u00b7 Portada der.";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_pos = "right"; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 3;
        t.media_tb_show_title = true; t.media_tb_show_artist = false; t.media_tb_title_size = 14; t.media_title_max_w = 190;
        set_btns(t, "LPKN"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 14; t.media_tb_btn_box_w = 25;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 96; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        t.media_tb_time_size = 11;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-super-mini"; t.name = L"Super Mini Album Art"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Compacto con 5 botones KNPRS, portada a la derecha y texto peque\u00f1o de 11 px";
        t.tags = L"AudioBand \u00b7 Mini";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_pos = "right"; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 11; t.media_tb_artist_size = 10; t.media_title_max_w = 130;
        set_btns(t, "KNPRS"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 12; t.media_tb_btn_box_w = 20;
        t.media_tb_show_progress = false; t.media_tb_show_time = false;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-super-super-mini"; t.name = L"SUPER Super Mini Art"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Ultra denso con 6 botones KLNPSR, barrita superior de 4 px y portada mini";
        t.tags = L"AudioBand \u00b7 6 botones";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_pos = "right"; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 10; t.media_tb_artist_size = 10; t.media_title_max_w = 120;
        set_btns(t, "KLNPSR"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 11; t.media_tb_btn_box_w = 19; t.media_tb_btn_gap = 1;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 3; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-tall-narrow"; t.name = L"Tall & Narrow"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Portada redondeada, 6 botones LSRNKP grandes, barra blanca superior y tiempos";
        t.tags = L"AudioBand \u00b7 Blanco \u00b7 6 botones";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#FFFFFF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 4;
        t.media_tb_show_title = true; t.media_tb_show_artist = false; t.media_tb_title_size = 12; t.media_title_max_w = 140;
        set_btns(t, "LSRNKP"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 14; t.media_tb_btn_box_w = 22;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked-inv";
        t.media_tb_progress_width = 130; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#FFFFFF"; t.media_tb_prog_bg_hex = "#444444";
        t.media_tb_time_size = 11;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-essentials"; t.name = L"Essentials"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Solo lo esencial: portada, t\u00edtulo/artista y botones grandes Play + Siguiente";
        t.tags = L"AudioBand \u00b7 Esencial";
        t.theme_mode = "dark"; t.accent_mode = "album-shared";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 200;
        set_btns(t, "KN"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 15; t.media_tb_btn_box_w = 28;
        t.media_tb_show_progress = false; t.media_tb_show_time = false;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-essentials-2"; t.name = L"Essentials 2"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Essentials + bot\u00f3n Me gusta verde Spotify junto a Play y Siguiente";
        t.tags = L"AudioBand \u00b7 Me gusta";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1DB954";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 200;
        set_btns(t, "LKN"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 15; t.media_tb_btn_box_w = 26;
        t.media_tb_active_color_hex = "#1DB954";
        t.media_tb_show_progress = false; t.media_tb_show_time = false;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-windows11"; t.name = L"Windows 11"; t.author = L"AudioBand"; t.category = "audioband";
        t.desc = L"Dise\u00f1ado para barra de Windows 11: sin portada, controles PKN grandes y barra terracota";
        t.tags = L"Win11 \u00b7 Limpio";
        t.theme_mode = "system"; t.material = "acrylic-frost"; t.opacity = 0.88f; t.accent_mode = "custom"; t.accent_hex = "#B55A48";
        t.media_tb_show_cover = false; t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 10; t.media_title_max_w = 190;
        set_btns(t, "PKN"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 14; t.media_tb_btn_box_w = 26;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "bottom";
        t.media_tb_progress_h = 3; t.media_tb_prog_fg_hex = "#B55A48"; t.media_tb_prog_bg_hex = "#808080";
        t.media_tb_height = 44; t.vol_style = "fluent-refined";
        push(std::move(t));
    }

    // ==================== 3. SPOTIFY PROFILES (FROM AUDIOBAND) ====================
    {
        ThemePreset t;
        t.id = "ab-canonical-spotify"; t.name = L"Canonical Spotify"; t.author = L"AudioBand"; t.category = "spotify";
        t.desc = L"R\u00e9plica fiel de Spotify Desktop: fondo oscuro transl\u00facido, Play en c\u00edrculo, LSPKNR y barra blanca";
        t.tags = L"Spotify \u00b7 C\u00e1psula \u00b7 Fiel";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1DB954";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 34; t.media_tb_cover_radius = 4;
        t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 10; t.media_title_max_w = 175;
        set_btns(t, "LSPKNR"); t.media_tb_icon_style = "pill-play"; t.media_tb_icon_size = 12; t.media_tb_btn_box_w = 24;
        t.media_tb_active_color_hex = "#1DB954";
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 180; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#FFFFFF"; t.media_tb_prog_bg_hex = "#535353";
        t.media_tb_time_size = 10; t.media_tb_bg_mode = "custom"; t.media_tb_bg_hex = "#000000"; t.media_tb_bg_opacity = 0.55f;
        t.media_popup_style = "smooth-card"; t.vol_style = "smooth-pill";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-spotify"; t.name = L"Spotify Green"; t.author = L"AudioBand"; t.category = "spotify";
        t.desc = L"Esquema verde #1DB954 enfocado en Me gusta, 6 controles LSPKNR y barra verde ancha";
        t.tags = L"Spotify \u00b7 Verde #1DB954";
        t.theme_mode = "dark"; t.corners = "pill-20"; t.accent_mode = "custom"; t.accent_hex = "#1DB954";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 34; t.media_tb_cover_radius = 4;
        t.media_tb_show_title = true; t.media_tb_title_size = 13; t.media_tb_artist_size = 12; t.media_title_max_w = 190;
        set_btns(t, "LSPKNR"); t.media_tb_icon_style = "pill-play"; t.media_tb_icon_size = 12; t.media_tb_btn_box_w = 24;
        t.media_tb_active_color_hex = "#1DB954";
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 160; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#1DB954"; t.media_tb_prog_bg_hex = "#898989";
        t.media_tb_time_size = 11; t.vol_style = "smooth-pill";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-spotify-mini"; t.name = L"Spotify Mini"; t.author = L"AudioBand"; t.category = "spotify";
        t.desc = L"Versi\u00f3n compacta estilo Spotify con 6 controles SPKNRL, barra gris plata y tiempos";
        t.tags = L"Spotify \u00b7 Mini \u00b7 Plata";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1DB954";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 11; t.media_title_max_w = 175;
        set_btns(t, "SPKNRL"); t.media_tb_icon_style = "pill-play"; t.media_tb_icon_size = 11; t.media_tb_btn_box_w = 22;
        t.media_tb_active_color_hex = "#1DB954";
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 96; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#BBBBBB"; t.media_tb_prog_bg_hex = "#535353";
        t.media_tb_time_size = 11;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-spotify-style"; t.name = L"Spotify Style"; t.author = L"AudioBand"; t.category = "spotify";
        t.desc = L"Estilo Spotify cl\u00e1sico con 5 controles SPKNR, portada cuadrada 32 px y tiempos grandes 13 px";
        t.tags = L"Spotify \u00b7 Cl\u00e1sico";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1DB954";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 180;
        set_btns(t, "SPKNR"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 12; t.media_tb_btn_box_w = 22;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 96; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#BBBBBB"; t.media_tb_prog_bg_hex = "#535353";
        t.media_tb_time_size = 13;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-spotify-refined"; t.name = L"Spotify Style Refined"; t.author = L"AudioBand"; t.category = "spotify";
        t.desc = L"Alineaci\u00f3n refinada con Me gusta y alta legibilidad tanto en tema claro como oscuro";
        t.tags = L"Spotify \u00b7 Refinado \u00b7 Claro/Oscuro";
        t.theme_mode = "system"; t.accent_mode = "custom"; t.accent_hex = "#1DB954";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 3;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 180;
        set_btns(t, "SPKNRL"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 12; t.media_tb_btn_box_w = 22;
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 96; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#BBBBBB"; t.media_tb_prog_bg_hex = "#535353";
        t.media_tb_time_size = 12;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-compact-spotify-red"; t.name = L"Compact Spotify (Red)"; t.author = L"AudioBand"; t.category = "spotify";
        t.desc = L"Interfaz compacta estilo Spotify con barra superior roja #E64848 y 6 controles NKPSLR";
        t.tags = L"Spotify \u00b7 Rojo \u00b7 Compacto";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#E64848";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 38; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 13; t.media_tb_artist_size = 11; t.media_title_max_w = 150;
        set_btns(t, "NKPSLR"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 12; t.media_tb_btn_box_w = 21;
        t.media_tb_active_color_hex = "#E64848";
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 3; t.media_tb_prog_fg_hex = "#E64848"; t.media_tb_prog_bg_hex = "#808080";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-bubblegum-green"; t.name = L"Bubblegum Green"; t.author = L"AudioBand"; t.category = "spotify";
        t.desc = L"Botones grandes, barra rosa chicle #FF8AE6 y estados activos en rosa + verde Spotify";
        t.tags = L"Spotify \u00b7 Rosa chicle";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#FF8AE6";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 180;
        set_btns(t, "SPKNR"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 14; t.media_tb_btn_box_w = 25;
        t.media_tb_active_color_hex = "#FF8AE6";
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 104; t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#FF8AE6"; t.media_tb_prog_bg_hex = "#535353";
        t.media_tb_time_size = 13;
        push(std::move(t));
    }

    // ==================== 4. MINIMAL & COMPACT (FROM AUDIOBAND) ====================
    {
        ThemePreset t;
        t.id = "ab-compact"; t.name = L"Compact"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Compacto cl\u00e1sico: portada chica 26 px, t\u00edtulo, PKN y l\u00ednea azul inferior de 2 px";
        t.tags = L"Minimal \u00b7 Compacto";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 26; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 11; t.media_title_max_w = 160;
        set_btns(t, "PKN"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 11; t.media_tb_btn_box_w = 20;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "bottom";
        t.media_tb_progress_h = 2; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-compact-pause"; t.name = L"Compact Pause"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Solo la portada + bot\u00f3n de pausa y barra roja fina arriba (ocupa poqu\u00edsimo lugar)";
        t.tags = L"Minimal \u00b7 Solo pausa";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#FF3B30";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 36; t.media_tb_cover_radius = 4;
        t.media_tb_show_title = false; t.media_tb_show_artist = false;
        set_btns(t, "K"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 14; t.media_tb_btn_box_w = 26;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 2; t.media_tb_prog_fg_hex = "#FF0000"; t.media_tb_prog_bg_hex = "#B5B5B5";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-ultracompact"; t.name = L"Ultracompact"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"M\u00ednima ocupaci\u00f3n: portada, t\u00edtulo corto, 3 botones NKP compactos y barrita inferior";
        t.tags = L"Minimal \u00b7 Ultra chico";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 28; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_show_artist = false; t.media_tb_title_size = 11; t.media_title_max_w = 110;
        set_btns(t, "NKP"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 10; t.media_tb_btn_box_w = 18; t.media_tb_btn_gap = 1;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "bottom";
        t.media_tb_progress_h = 2; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        t.media_tb_height = 34;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-minimal"; t.name = L"Minimal"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Sin portada ni botones extra: t\u00edtulo, Play y una l\u00ednea de progreso sutil de 1 px arriba";
        t.tags = L"Minimal \u00b7 1px";
        t.theme_mode = "dark"; t.corners = "sharp-4"; t.accent_mode = "custom"; t.accent_hex = "#FFFFFF";
        t.media_tb_show_cover = false; t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 11; t.media_title_max_w = 180;
        set_btns(t, "K"); t.media_tb_icon_style = "outline"; t.media_tb_icon_size = 11;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 1; t.media_tb_progress_thumb = false; t.media_tb_prog_fg_hex = "#FFFFFF";
        t.media_popup_style = "compact-strip"; t.vol_style = "minimal-line";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-minimal-rust"; t.name = L"Minimal Rust"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Caja gris #2A2A2A, texto compacto 10 px, 3 botones PKN chicos y l\u00ednea \u00f3xido #B05152";
        t.tags = L"Minimal \u00b7 Rust \u00b7 #B05152";
        t.theme_mode = "dark"; t.corners = "sharp-4"; t.accent_mode = "custom"; t.accent_hex = "#B05152";
        t.media_tb_show_cover = false; t.media_tb_show_title = true; t.media_tb_title_size = 10; t.media_tb_artist_size = 10; t.media_title_max_w = 180;
        set_btns(t, "PKN"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 9; t.media_tb_btn_box_w = 18;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 2; t.media_tb_progress_thumb = false; t.media_tb_prog_fg_hex = "#B05152"; t.media_tb_prog_bg_hex = "#9496A3";
        t.media_tb_height = 34; t.media_tb_bg_mode = "custom"; t.media_tb_bg_hex = "#2A2A2A"; t.media_tb_bg_opacity = 0.94f;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-minimal-extralong"; t.name = L"MinimalButExtraLong"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Minimal extendido hasta 360 px para t\u00edtulos largu\u00edsimos + portada y barra azul oscura";
        t.tags = L"Minimal \u00b7 T\u00edtulo largo";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#0052A3";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 11; t.media_title_max_w = 340;
        set_btns(t, "K"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 11;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 2; t.media_tb_prog_fg_hex = "#0052A3";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-minimalmod"; t.name = L"MinimalMod"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Variante de Minimal sin portada con barra gruesa de 6 px azul en el borde superior";
        t.tags = L"Minimal \u00b7 Barra 6px";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = false; t.media_tb_show_title = true; t.media_tb_title_size = 11; t.media_tb_artist_size = 10; t.media_title_max_w = 150;
        set_btns(t, "K"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 11;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 5; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-minimalmod2"; t.name = L"MinimalMod 2"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"MinimalMod con portada cuadrada, texto 12 px y barra de 4 px arriba";
        t.tags = L"Minimal \u00b7 Portada";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#1E90FF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 11; t.media_title_max_w = 160;
        set_btns(t, "K"); t.media_tb_icon_style = "fluent"; t.media_tb_icon_size = 11;
        t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 4; t.media_tb_prog_fg_hex = "#1E90FF"; t.media_tb_prog_bg_hex = "#696969";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-minimalsquare"; t.name = L"MinimalSquare"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Portada cuadrada protagonista 38 px + Play y Siguiente grandes sin barra de progreso";
        t.tags = L"Minimal \u00b7 Cuadrado";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#FF3B30";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 38; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 11; t.media_title_max_w = 130;
        set_btns(t, "KN"); t.media_tb_icon_style = "filled"; t.media_tb_icon_size = 14; t.media_tb_btn_box_w = 24;
        t.media_tb_show_progress = false; t.media_tb_show_time = false;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-no-controls"; t.name = L"No Controls"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Solo portada a la derecha y t\u00edtulo/artista limpios sin botones ni barra";
        t.tags = L"Minimal \u00b7 Sin botones";
        t.theme_mode = "dark"; t.accent_mode = "album-shared";
        t.media_tb_show_cover = true; t.media_tb_cover_pos = "right"; t.media_tb_cover_size = 30; t.media_tb_cover_radius = 3;
        t.media_tb_show_title = true; t.media_tb_title_size = 14; t.media_tb_artist_size = 12; t.media_title_max_w = 210;
        set_btns(t, ""); t.media_tb_show_progress = false; t.media_tb_show_time = false;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-titles-only"; t.name = L"TitlesAndNothingElse"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Solo t\u00edtulo y artista con l\u00ednea blanca fina de 2 px arriba, nada m\u00e1s";
        t.tags = L"Minimal \u00b7 Solo texto";
        t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#FFFFFF";
        t.media_tb_show_cover = false; t.media_tb_show_title = true; t.media_tb_title_size = 11; t.media_tb_artist_size = 11; t.media_title_max_w = 320;
        set_btns(t, ""); t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 2; t.media_tb_progress_thumb = false; t.media_tb_prog_fg_hex = "#FFFFFF";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-win-blend"; t.name = L"Win Blend"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"Se funde con la taskbar: portada mini 22 px, texto 12 px y barra celeste #73FAFF arriba";
        t.tags = L"Minimal \u00b7 Celeste";
        t.theme_mode = "system"; t.accent_mode = "custom"; t.accent_hex = "#73FAFF";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 22; t.media_tb_cover_radius = 4;
        t.media_tb_show_title = true; t.media_tb_title_size = 12; t.media_tb_artist_size = 11; t.media_title_max_w = 160;
        set_btns(t, ""); t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "top";
        t.media_tb_progress_h = 2; t.media_tb_progress_thumb = false; t.media_tb_prog_fg_hex = "#73FAFF"; t.media_tb_prog_bg_hex = "#696969";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "ab-idle"; t.name = L"Idle (Solo Portada)"; t.author = L"AudioBand"; t.category = "minimal";
        t.desc = L"\u00danicamente la portada del \u00e1lbum en la taskbar (clic para abrir el visor completo)";
        t.tags = L"Minimal \u00b7 Solo portada";
        t.theme_mode = "system"; t.accent_mode = "album-shared";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 34; t.media_tb_cover_radius = 6;
        t.media_tb_show_title = false; t.media_tb_show_artist = false;
        set_btns(t, ""); t.media_tb_show_progress = false; t.media_tb_show_time = false;
        push(std::move(t));
    }

    // ==================== 5. PLASMA / EXTRA CREATIVE PRESETS ====================
    {
        ThemePreset t;
        t.id = "audioband-inline"; t.name = L"AudioBand Horizontal"; t.author = L"cplusplushell"; t.category = "plasma";
        t.desc = L"Una sola fila horizontal: portada, t\u00edtulo, botones y barrita con tiempos a la derecha";
        t.tags = L"En l\u00ednea \u00b7 Horizontal";
        t.material = "smooth-glass"; t.opacity = 0.90f; t.theme_mode = "dark"; t.accent_mode = "album-shared";
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 5;
        t.media_tb_show_title = true; t.media_title_max_w = 180;
        set_btns(t, "SPKNL"); t.media_tb_show_progress = true; t.media_tb_show_time = true;
        t.media_tb_progress_style = "inline"; t.media_tb_progress_width = 116;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "studio-pro"; t.name = L"Studio Pro (Letras + Deck)"; t.author = L"cplusplushell"; t.category = "plasma";
        t.desc = L"Letras sincronizadas a la izquierda, portada, botones y barra con tiempos";
        t.tags = L"Letras \u00b7 Controles \u00b7 Pro";
        t.material = "smooth-glass"; t.opacity = 0.92f; t.corners = "smooth-16"; t.theme_mode = "dark"; t.accent_mode = "album-shared";
        t.media_lyrics_mode = "left"; t.media_show_wave = false; t.media_title_max_w = 190;
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 6;
        t.media_tb_show_title = true;
        set_btns(t, "SPKNL"); t.media_tb_show_progress = true; t.media_tb_show_time = true;
        t.media_tb_progress_style = "stacked"; t.media_tb_progress_width = 136;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "cyber-neon"; t.name = L"Cyber Neon"; t.author = L"cplusplushell"; t.category = "plasma";
        t.desc = L"Acento ne\u00f3n rosa #F43F5E, esquinas afiladas, controles completos y onda FFT";
        t.tags = L"Ne\u00f3n \u00b7 FFT \u00b7 Full";
        t.corners = "sharp-4"; t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#F43F5E";
        t.media_show_wave = true; t.media_wave_bands = 10; t.media_title_max_w = 185;
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 2;
        t.media_tb_show_title = true;
        set_btns(t, "SPKNL"); t.media_tb_icon_style = "filled"; t.media_tb_active_color_hex = "#F43F5E";
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 124; t.media_tb_prog_fg_hex = "#F43F5E";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "vinyl-circle"; t.name = L"Vinyl Circle"; t.author = L"cplusplushell"; t.category = "plasma";
        t.desc = L"Portada circular estilo vinilo (radio 20 px), Play en c\u00e1psula y cristal l\u00edquido";
        t.tags = L"Circular \u00b7 Glass \u00b7 Elegante";
        t.material = "liquid-glass"; t.opacity = 0.80f; t.corners = "pill-20"; t.theme_mode = "system"; t.accent_mode = "album-shared";
        t.media_show_wave = false; t.media_title_max_w = 190;
        t.media_tb_show_cover = true; t.media_tb_cover_size = 34; t.media_tb_cover_radius = 20;
        t.media_tb_show_title = true;
        set_btns(t, "SPKNL"); t.media_tb_icon_style = "pill-play";
        t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_progress_width = 132; t.media_tb_bg_mode = "pill"; t.media_tb_border = true;
        t.vol_style = "smooth-pill"; t.spot_style = "apple-airy";
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "viz-monstercat"; t.name = L"Monstercat Visualizer"; t.author = L"Rainmeter Style"; t.category = "plasma";
        t.desc = L"Ic\u00f3nico espectro Monstercat de 16 bandas con topes de pico, controles y progreso";
        t.tags = L"Monstercat \u00b7 16 bandas \u00b7 Picos";
        t.theme_mode = "dark"; t.accent_mode = "album-shared";
        t.media_show_wave = true; t.media_wave_style = "monstercat"; t.media_wave_bands = 16; t.media_wave_width = 88; t.media_wave_bar_w = 3; t.media_wave_peaks = true;
        t.media_tb_show_cover = true; t.media_tb_cover_size = 34; t.media_tb_cover_radius = 4;
        t.media_tb_show_title = true; t.media_title_max_w = 180;
        set_btns(t, "SPKNL"); t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked"; t.media_tb_progress_width = 110;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "viz-cava-ambient"; t.name = L"Cava Wave Ambient"; t.author = L"Cavasik Style"; t.category = "plasma";
        t.desc = L"Onda fluida Cavasik iluminando el fondo de la pill + portada vinilo y controles";
        t.tags = L"Cava \u00b7 Onda fondo \u00b7 Vinilo";
        t.material = "smooth-glass"; t.corners = "pill-20"; t.theme_mode = "dark"; t.accent_mode = "album-shared";
        t.media_show_wave = true; t.media_wave_style = "wave"; t.media_wave_pos = "behind"; t.media_wave_bands = 14;
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 20;
        t.media_tb_show_title = true; t.media_title_max_w = 190;
        set_btns(t, "SPKNL"); t.media_tb_icon_style = "pill-play"; t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_bg_mode = "pill"; t.media_tb_border = true;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "viz-winamp-led"; t.name = L"Retro LED EQ"; t.author = L"Winamp / Cava"; t.category = "plasma";
        t.desc = L"Ecualizador LED segmentado en bloques + picos blancos, esquinas rectas y barra \u00e1mbar";
        t.tags = L"LED \u00b7 Bloques \u00b7 Retro";
        t.corners = "sharp-4"; t.theme_mode = "dark"; t.accent_mode = "custom"; t.accent_hex = "#FABD2F";
        t.media_show_wave = true; t.media_wave_style = "blocks"; t.media_wave_bands = 12; t.media_wave_width = 76; t.media_wave_bar_w = 4; t.media_wave_peaks = true;
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 0;
        t.media_tb_show_title = true; t.media_title_max_w = 175;
        set_btns(t, "SPKNR"); t.media_tb_icon_style = "filled"; t.media_tb_show_progress = true; t.media_tb_show_time = true; t.media_tb_progress_style = "stacked";
        t.media_tb_bg_mode = "custom"; t.media_tb_bg_hex = "#18191E"; t.media_tb_border = true;
        push(std::move(t));
    }
    {
        ThemePreset t;
        t.id = "viz-visbubble"; t.name = L"VisBubble Ring"; t.author = L"Rainmeter Style"; t.category = "plasma";
        t.desc = L"Espectro radial circular VisBubble latiendo al ritmo + portada y botones compactos";
        t.tags = L"Anillo \u00b7 Radial \u00b7 Compacto";
        t.theme_mode = "dark"; t.accent_mode = "album-shared";
        t.media_show_wave = true; t.media_wave_style = "ring"; t.media_wave_bands = 14; t.media_wave_width = 46;
        t.media_tb_show_cover = true; t.media_tb_cover_size = 32; t.media_tb_cover_radius = 16;
        t.media_tb_show_title = true; t.media_title_max_w = 170;
        set_btns(t, "PKNL"); t.media_tb_icon_style = "outline"; t.media_tb_show_progress = true; t.media_tb_show_time = false; t.media_tb_progress_style = "bottom";
        push(std::move(t));
    }

    return out;
}

// ---------- JSON serialization & parsing for ThemePreset ----------
namespace detail {

inline bool parse_theme_object(const std::string &text, size_t &i, ThemePreset &t) {
    cfg::detail::skip_ws(text, i);
    if (i >= text.size() || text[i] != '{') return false;
    ++i;
    while (i < text.size()) {
        cfg::detail::skip_ws(text, i);
        if (i >= text.size()) return false;
        if (text[i] == '}') { ++i; return !t.id.empty() || !t.name.empty(); }
        if (text[i] == ',') { ++i; continue; }
        std::string key;
        if (!cfg::detail::parse_str(text, i, key)) return false;
        cfg::detail::skip_ws(text, i);
        if (i >= text.size() || text[i] != ':') return false;
        ++i;
        cfg::detail::skip_ws(text, i);
        std::string sv;
        bool is_str = false;
        if (i < text.size() && text[i] == '"') is_str = cfg::detail::parse_str(text, i, sv);
        else sv = cfg::detail::read_raw_val(text, i);

        auto as_bool = [&](bool def) { return (sv == "true" || sv == "1") ? true : ((sv == "false" || sv == "0") ? false : def); };
        auto as_int = [&](int def) { try { return std::stoi(sv); } catch (...) { return def; } };
        auto as_flt = [&](float def) { try { return std::stof(sv); } catch (...) { return def; } };

        if (key == "id" && is_str) t.id = sv;
        else if (key == "name" && is_str) t.name = w_from_u8(sv);
        else if (key == "author" && is_str) t.author = w_from_u8(sv);
        else if (key == "desc" && is_str) t.desc = w_from_u8(sv);
        else if (key == "tags" && is_str) t.tags = w_from_u8(sv);
        else if (key == "category" && is_str) t.category = sv;
        else if (key == "material" && is_str) t.material = sv;
        else if (key == "opacity") t.opacity = std::clamp(as_flt(t.opacity), 0.45f, 1.0f);
        else if (key == "corners" && is_str) t.corners = sv;
        else if (key == "theme_mode" && is_str) t.theme_mode = sv;
        else if (key == "accent_mode" && is_str) t.accent_mode = sv;
        else if (key == "accent_hex" && is_str) t.accent_hex = sv;
        else if (key == "motion" && is_str) t.motion = sv;
        else if (key == "media_popup_style" && is_str) t.media_popup_style = sv;
        else if (key == "media_lyrics_mode" && is_str) t.media_lyrics_mode = sv;
        else if (key == "media_show_wave") t.media_show_wave = as_bool(t.media_show_wave);
        else if (key == "media_wave_bands") t.media_wave_bands = std::clamp(as_int(t.media_wave_bands), 6, 16);
        else if (key == "media_wave_style" && is_str) t.media_wave_style = sv;
        else if (key == "media_wave_pos" && is_str) t.media_wave_pos = sv;
        else if (key == "media_wave_width") t.media_wave_width = std::clamp(as_int(t.media_wave_width), 32, 120);
        else if (key == "media_wave_bar_w") t.media_wave_bar_w = std::clamp(as_int(t.media_wave_bar_w), 2, 6);
        else if (key == "media_wave_peaks") t.media_wave_peaks = as_bool(t.media_wave_peaks);
        else if (key == "media_title_max_w") t.media_title_max_w = std::clamp(as_int(t.media_title_max_w), 100, 420);
        else if (key == "media_tb_show_cover") t.media_tb_show_cover = as_bool(t.media_tb_show_cover);
        else if (key == "media_tb_cover_pos" && is_str) t.media_tb_cover_pos = sv;
        else if (key == "media_tb_cover_size") t.media_tb_cover_size = std::clamp(as_int(t.media_tb_cover_size), 18, 40);
        else if (key == "media_tb_cover_radius") t.media_tb_cover_radius = std::clamp(as_int(t.media_tb_cover_radius), 0, 20);
        else if (key == "media_tb_cover_border") t.media_tb_cover_border = as_bool(t.media_tb_cover_border);
        else if (key == "media_tb_show_title") t.media_tb_show_title = as_bool(t.media_tb_show_title);
        else if (key == "media_tb_show_artist") t.media_tb_show_artist = as_bool(t.media_tb_show_artist);
        else if (key == "media_tb_title_size") t.media_tb_title_size = std::clamp(as_int(t.media_tb_title_size), 9, 18);
        else if (key == "media_tb_artist_size") t.media_tb_artist_size = std::clamp(as_int(t.media_tb_artist_size), 8, 16);
        else if (key == "media_tb_time_size") t.media_tb_time_size = std::clamp(as_int(t.media_tb_time_size), 8, 15);
        else if (key == "media_tb_text_color_mode" && is_str) t.media_tb_text_color_mode = sv;
        else if (key == "media_tb_text_color_hex" && is_str) t.media_tb_text_color_hex = sv;
        else if (key == "media_tb_show_controls") t.media_tb_show_controls = as_bool(t.media_tb_show_controls);
        else if (key == "media_tb_btn_order" && is_str) t.media_tb_btn_order = sv;
        else if (key == "media_tb_btn_shuffle") t.media_tb_btn_shuffle = as_bool(t.media_tb_btn_shuffle);
        else if (key == "media_tb_btn_like") t.media_tb_btn_like = as_bool(t.media_tb_btn_like);
        else if (key == "media_tb_btn_prev") t.media_tb_btn_prev = as_bool(t.media_tb_btn_prev);
        else if (key == "media_tb_btn_play") t.media_tb_btn_play = as_bool(t.media_tb_btn_play);
        else if (key == "media_tb_btn_next") t.media_tb_btn_next = as_bool(t.media_tb_btn_next);
        else if (key == "media_tb_btn_repeat") t.media_tb_btn_repeat = as_bool(t.media_tb_btn_repeat);
        else if (key == "media_tb_icon_style" && is_str) t.media_tb_icon_style = sv;
        else if (key == "media_tb_icon_size") t.media_tb_icon_size = std::clamp(as_int(t.media_tb_icon_size), 8, 20);
        else if (key == "media_tb_btn_box_w") t.media_tb_btn_box_w = std::clamp(as_int(t.media_tb_btn_box_w), 16, 36);
        else if (key == "media_tb_btn_gap") t.media_tb_btn_gap = std::clamp(as_int(t.media_tb_btn_gap), 0, 12);
        else if (key == "media_tb_icon_color_mode" && is_str) t.media_tb_icon_color_mode = sv;
        else if (key == "media_tb_icon_color_hex" && is_str) t.media_tb_icon_color_hex = sv;
        else if (key == "media_tb_active_color_mode" && is_str) t.media_tb_active_color_mode = sv;
        else if (key == "media_tb_active_color_hex" && is_str) t.media_tb_active_color_hex = sv;
        else if (key == "media_tb_show_progress") t.media_tb_show_progress = as_bool(t.media_tb_show_progress);
        else if (key == "media_tb_show_time") t.media_tb_show_time = as_bool(t.media_tb_show_time);
        else if (key == "media_tb_progress_style" && is_str) t.media_tb_progress_style = sv;
        else if (key == "media_tb_progress_width") t.media_tb_progress_width = std::clamp(as_int(t.media_tb_progress_width), 44, 280);
        else if (key == "media_tb_progress_h") t.media_tb_progress_h = std::clamp(as_int(t.media_tb_progress_h), 1, 10);
        else if (key == "media_tb_progress_thumb") t.media_tb_progress_thumb = as_bool(t.media_tb_progress_thumb);
        else if (key == "media_tb_prog_fg_mode" && is_str) t.media_tb_prog_fg_mode = sv;
        else if (key == "media_tb_prog_fg_hex" && is_str) t.media_tb_prog_fg_hex = sv;
        else if (key == "media_tb_prog_bg_mode" && is_str) t.media_tb_prog_bg_mode = sv;
        else if (key == "media_tb_prog_bg_hex" && is_str) t.media_tb_prog_bg_hex = sv;
        else if (key == "media_tb_wave_color_mode" && is_str) t.media_tb_wave_color_mode = sv;
        else if (key == "media_tb_wave_color_hex" && is_str) t.media_tb_wave_color_hex = sv;
        else if (key == "media_tb_lyrics_color_mode" && is_str) t.media_tb_lyrics_color_mode = sv;
        else if (key == "media_tb_lyrics_color_hex" && is_str) t.media_tb_lyrics_color_hex = sv;
        else if (key == "media_tb_height") t.media_tb_height = std::clamp(as_int(t.media_tb_height), 28, 46);
        else if (key == "media_tb_padding_x") t.media_tb_padding_x = std::clamp(as_int(t.media_tb_padding_x), 2, 18);
        else if (key == "media_tb_section_gap") t.media_tb_section_gap = std::clamp(as_int(t.media_tb_section_gap), 4, 20);
        else if (key == "media_tb_bg_mode" && is_str) t.media_tb_bg_mode = sv;
        else if (key == "media_tb_bg_hex" && is_str) t.media_tb_bg_hex = sv;
        else if (key == "media_tb_bg_opacity") t.media_tb_bg_opacity = std::clamp(as_flt(t.media_tb_bg_opacity), 0.15f, 1.0f);
        else if (key == "media_tb_border") t.media_tb_border = as_bool(t.media_tb_border);
        else if (key == "vol_style" && is_str) t.vol_style = sv;
        else if (key == "spot_style" && is_str) t.spot_style = sv;
    }
    return false;
}

inline std::vector<ThemePreset> parse_theme_list(const std::string &text, const std::string &src_tag) {
    std::vector<ThemePreset> out;
    size_t i = 0;
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) i = 3;
    cfg::detail::skip_ws(text, i);
    if (i >= text.size()) return out;
    if (text[i] == '{') {
        size_t arr = text.find('[');
        if (arr != std::string::npos && arr < 120) {
            i = arr;
        } else {
            ThemePreset t;
            if (parse_theme_object(text, i, t)) {
                t.source = src_tag;
                if (src_tag == "user") t.category = "user";
                if (t.name.empty()) t.name = w_from_u8(t.id);
                out.push_back(std::move(t));
            }
            return out;
        }
    }
    if (text[i] != '[') return out;
    ++i;
    while (i < text.size()) {
        cfg::detail::skip_ws(text, i);
        if (i >= text.size() || text[i] == ']') break;
        if (text[i] == ',') { ++i; continue; }
        ThemePreset t;
        if (!parse_theme_object(text, i, t)) break;
        t.source = src_tag;
        if (src_tag == "user") t.category = "user";
        if (t.name.empty()) t.name = w_from_u8(t.id);
        out.push_back(std::move(t));
    }
    return out;
}

inline std::string serialize_theme(const ThemePreset &t) {
    char flt[32]; sprintf_s(flt, "%.2f", t.opacity);
    char flt_bg[32]; sprintf_s(flt_bg, "%.2f", t.media_tb_bg_opacity);
    auto b = [](bool v) { return v ? "true" : "false"; };
    std::string out = "{\n";
    auto add_s = [&](const char *k, const std::string &v) { out += "  \""; out += k; out += "\": \""; out += cfg::detail::esc(v); out += "\",\n"; };
    auto add_b = [&](const char *k, bool v) { out += "  \""; out += k; out += "\": "; out += b(v); out += ",\n"; };
    auto add_i = [&](const char *k, int v) { out += "  \""; out += k; out += "\": "; out += std::to_string(v); out += ",\n"; };
    auto add_f = [&](const char *k, const char *v) { out += "  \""; out += k; out += "\": "; out += v; out += ",\n"; };

    add_s("id", t.id); add_s("name", u8_from_w(t.name)); add_s("author", u8_from_w(t.author));
    add_s("desc", u8_from_w(t.desc)); add_s("tags", u8_from_w(t.tags)); add_s("category", t.category);
    add_s("material", t.material); add_f("opacity", flt); add_s("corners", t.corners);
    add_s("theme_mode", t.theme_mode); add_s("accent_mode", t.accent_mode); add_s("accent_hex", t.accent_hex); add_s("motion", t.motion);
    add_s("media_popup_style", t.media_popup_style); add_s("media_lyrics_mode", t.media_lyrics_mode);
    add_b("media_show_wave", t.media_show_wave); add_i("media_wave_bands", t.media_wave_bands);
    add_s("media_wave_style", t.media_wave_style); add_s("media_wave_pos", t.media_wave_pos);
    add_i("media_wave_width", t.media_wave_width); add_i("media_wave_bar_w", t.media_wave_bar_w); add_b("media_wave_peaks", t.media_wave_peaks);
    add_i("media_title_max_w", t.media_title_max_w);
    add_b("media_tb_show_cover", t.media_tb_show_cover); add_s("media_tb_cover_pos", t.media_tb_cover_pos);
    add_i("media_tb_cover_size", t.media_tb_cover_size); add_i("media_tb_cover_radius", t.media_tb_cover_radius); add_b("media_tb_cover_border", t.media_tb_cover_border);
    add_b("media_tb_show_title", t.media_tb_show_title); add_b("media_tb_show_artist", t.media_tb_show_artist);
    add_i("media_tb_title_size", t.media_tb_title_size); add_i("media_tb_artist_size", t.media_tb_artist_size);
    add_i("media_tb_time_size", t.media_tb_time_size); add_s("media_tb_text_color_mode", t.media_tb_text_color_mode); add_s("media_tb_text_color_hex", t.media_tb_text_color_hex);
    add_b("media_tb_show_controls", t.media_tb_show_controls); add_s("media_tb_btn_order", t.media_tb_btn_order);
    add_b("media_tb_btn_shuffle", t.media_tb_btn_shuffle); add_b("media_tb_btn_like", t.media_tb_btn_like);
    add_b("media_tb_btn_prev", t.media_tb_btn_prev); add_b("media_tb_btn_play", t.media_tb_btn_play);
    add_b("media_tb_btn_next", t.media_tb_btn_next); add_b("media_tb_btn_repeat", t.media_tb_btn_repeat);
    add_s("media_tb_icon_style", t.media_tb_icon_style); add_i("media_tb_icon_size", t.media_tb_icon_size);
    add_i("media_tb_btn_box_w", t.media_tb_btn_box_w); add_i("media_tb_btn_gap", t.media_tb_btn_gap);
    add_s("media_tb_icon_color_mode", t.media_tb_icon_color_mode); add_s("media_tb_icon_color_hex", t.media_tb_icon_color_hex);
    add_s("media_tb_active_color_mode", t.media_tb_active_color_mode); add_s("media_tb_active_color_hex", t.media_tb_active_color_hex);
    add_b("media_tb_show_progress", t.media_tb_show_progress); add_b("media_tb_show_time", t.media_tb_show_time);
    add_s("media_tb_progress_style", t.media_tb_progress_style); add_i("media_tb_progress_width", t.media_tb_progress_width);
    add_i("media_tb_progress_h", t.media_tb_progress_h); add_b("media_tb_progress_thumb", t.media_tb_progress_thumb);
    add_s("media_tb_prog_fg_mode", t.media_tb_prog_fg_mode); add_s("media_tb_prog_fg_hex", t.media_tb_prog_fg_hex);
    add_s("media_tb_prog_bg_mode", t.media_tb_prog_bg_mode); add_s("media_tb_prog_bg_hex", t.media_tb_prog_bg_hex);
    add_s("media_tb_wave_color_mode", t.media_tb_wave_color_mode); add_s("media_tb_wave_color_hex", t.media_tb_wave_color_hex);
    add_s("media_tb_lyrics_color_mode", t.media_tb_lyrics_color_mode); add_s("media_tb_lyrics_color_hex", t.media_tb_lyrics_color_hex);
    add_i("media_tb_height", t.media_tb_height); add_i("media_tb_padding_x", t.media_tb_padding_x); add_i("media_tb_section_gap", t.media_tb_section_gap);
    add_s("media_tb_bg_mode", t.media_tb_bg_mode); add_s("media_tb_bg_hex", t.media_tb_bg_hex); add_f("media_tb_bg_opacity", flt_bg); add_b("media_tb_border", t.media_tb_border);
    add_s("vol_style", t.vol_style);
    out += "  \"spot_style\": \"" + cfg::detail::esc(t.spot_style) + "\"\n}\n";
    return out;
}

inline std::string read_file_str(const std::wstring &path) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER sz{};
    std::string buf;
    if (GetFileSizeEx(hf, &sz) && sz.QuadPart > 0 && sz.QuadPart < 1024 * 1024) {
        buf.resize((size_t)sz.QuadPart);
        DWORD rd = 0;
        if (!ReadFile(hf, buf.data(), (DWORD)buf.size(), &rd, nullptr)) buf.clear();
        else buf.resize(rd);
    }
    CloseHandle(hf);
    return buf;
}

inline bool write_file_str(const std::wstring &path, const std::string &text) {
    std::wstring tmp = path + L".tmp";
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(hf, text.data(), (DWORD)text.size(), &wr, nullptr);
    CloseHandle(hf);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

} // namespace detail

inline std::vector<ThemePreset> load_user_themes() {
    std::vector<ThemePreset> out;
    std::wstring dir = themes_dir();
    if (dir.empty()) return out;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*.json").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (_wcsicmp(fd.cFileName, L"community_cache.json") == 0) continue;
        std::wstring fp = dir + L"\\" + fd.cFileName;
        std::string txt = detail::read_file_str(fp);
        auto parsed = detail::parse_theme_list(txt, "user");
        for (auto &t : parsed) { t.file_path = fp; t.category = "user"; out.push_back(std::move(t)); }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

inline bool save_user_theme(const ThemePreset &t) {
    std::wstring dir = themes_dir();
    if (dir.empty()) return false;
    std::wstring fname = w_from_u8(t.id) + L".json";
    return detail::write_file_str(dir + L"\\" + fname, detail::serialize_theme(t));
}

inline bool delete_user_theme(const ThemePreset &t) {
    if (t.source != "user" || t.file_path.empty()) return false;
    return DeleteFileW(t.file_path.c_str()) != FALSE;
}

inline std::vector<ThemePreset> load_community_cache() {
    std::wstring p = community_cache_path();
    if (p.empty()) return {};
    std::string txt = detail::read_file_str(p);
    if (txt.empty()) return {};
    return detail::parse_theme_list(txt, "community");
}

inline std::vector<ThemePreset> fetch_community_themes(bool &ok_out) {
    ok_out = false;
    std::string body;
    HINTERNET hSess = WinHttpOpen(L"cplusplushell/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (hSess) {
        WinHttpSetTimeouts(hSess, 4000, 4000, 5000, 5000);
        HINTERNET hConn = WinHttpConnect(hSess, L"raw.githubusercontent.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (hConn) {
            HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET",
                L"/frangcisneros/cplusplushell/main/themes/catalog.json",
                nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE);
            if (hReq) {
                if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                    WinHttpReceiveResponse(hReq, nullptr)) {
                    DWORD status = 0, sz = sizeof(status);
                    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sz, nullptr);
                    if (status == 200) {
                        DWORD avail = 0;
                        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0 && body.size() < 512 * 1024) {
                            size_t off = body.size();
                            body.resize(off + avail);
                            DWORD rd = 0;
                            if (WinHttpReadData(hReq, body.data() + off, avail, &rd)) body.resize(off + rd);
                            else { body.resize(off); break; }
                        }
                    }
                }
                WinHttpCloseHandle(hReq);
            }
            WinHttpCloseHandle(hConn);
        }
        WinHttpCloseHandle(hSess);
    }
    if (body.empty()) return {};
    auto parsed = detail::parse_theme_list(body, "community");
    if (!parsed.empty()) {
        ok_out = true;
        std::wstring cp = community_cache_path();
        if (!cp.empty()) detail::write_file_str(cp, body);
    }
    return parsed;
}

inline std::vector<ThemePreset> load_all_themes() {
    std::vector<ThemePreset> all = builtin_themes();
    auto user = load_user_themes();
    for (auto &t : user) all.push_back(std::move(t));
    auto comm = load_community_cache();
    for (auto &t : comm) {
        bool dup = false;
        for (const auto &e : all) if (e.id == t.id) { dup = true; break; }
        if (!dup) all.push_back(std::move(t));
    }
    // Always sort all themes alphabetically (case-insensitive)
    std::sort(all.begin(), all.end(), [](const ThemePreset &a, const ThemePreset &b) {
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return all;
}

} // namespace themes
