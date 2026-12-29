#pragma once
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdint.h>
#include <string>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace cfg {

struct Settings {
    // General / Appearance
    std::string material = "obsidian-flat";     // obsidian-flat | smooth-glass | liquid-glass | acrylic-frost
    float opacity = 0.99f;                      // 0.45 .. 1.00 (used by translucent materials)
    std::string corners = "win11-8";            // win11-8 | smooth-16 | pill-20 | sharp-4
    std::string theme_mode = "system";          // system | dark | light
    std::string accent_mode = "album-shared";   // album-shared | windows | custom
    std::string accent_hex = "#38BDF8";
    std::string motion = "smooth-playful";      // smooth-playful | smooth-calm | snappy

    // Media Pill
    std::string media_popup_style = "cover-bleed";   // cover-bleed | smooth-card | compact-strip
    bool media_auto_popup = false;
    std::string media_popup_anchor = "above-pill";   // above-pill | bottom-left | bottom-right
    std::string media_lyrics_mode = "left";          // left | off | popup-only
    int media_lyrics_width = 176;                    // 100 .. 280
    bool media_lyrics_two_lines = true;
    bool media_lyrics_icon = false;
    int media_lyrics_offset_ms = 350;                // -1500 .. +1500 (positive = show earlier!)
    int media_title_max_w = 340;                     // 140 .. 420
    bool media_show_wave = true;
    int media_wave_bands = 10;                       // 6 .. 16
    bool media_hide_fullscreen = true;
    bool media_art_crossfade = true;

    // Volume Pill & OSD
    std::string vol_style = "block-meter";           // block-meter | smooth-pill | fluent-refined | minimal-line
    int vol_step = 2;                                // 1 .. 10
    bool vol_chime = false;
    int vol_auto_hide_ms = 2000;                     // 800 .. 5000
    bool osd_output_device = true;
    std::string osd_label_mode = "short";            // short | full
    bool osd_caps_lock = true;
    bool osd_num_lock = true;
    bool osd_scroll_lock = true;
    int osd_duration_ms = 1600;                      // 700 .. 3500

    // Spotlight
    std::string spot_style = "smooth-glass";         // smooth-glass | raycast-clean | apple-airy
    bool spot_win_key = true;
    bool spot_everything = true;
    int spot_everything_max = 6;                     // 3 .. 12
    bool spot_calc = true;
    bool spot_folders_downloads = true;
    bool spot_folders_documents = true;
    bool spot_folders_desktop = true;
    bool spot_folders_github = true;
    bool spot_folders_pictures = true;
    bool spot_folders_videos = true;
    bool spot_folders_music = true;
    bool spot_folders_home = true;
    bool spot_folders_appdata = true;

    // Cuotas IA
    std::string cuotas_style = "editorial-clean";    // editorial-clean | smooth-glass | compact-cards
    std::string cuotas_tray_style = "ring";          // ring | percent
    bool cuotas_alerts = true;
    int cuotas_alert_pct = 90;                       // 50 .. 99
    bool cuotas_pacing_tick = true;
    int cuotas_refresh_sec = 120;                    // 30 .. 600

    // Taskbar Tweaks (Windhawk-free optional module)
    bool tb_hide_start = false;
    bool tb_hide_control_center = false;

    void clamp() {
        opacity = std::clamp(opacity, 0.45f, 1.0f);
        media_lyrics_width = std::clamp(media_lyrics_width, 100, 280);
        media_lyrics_offset_ms = std::clamp(media_lyrics_offset_ms, -1500, 1500);
        media_title_max_w = std::clamp(media_title_max_w, 140, 420);
        media_wave_bands = std::clamp(media_wave_bands, 6, 16);
        vol_step = std::clamp(vol_step, 1, 10);
        vol_auto_hide_ms = std::clamp(vol_auto_hide_ms, 800, 5000);
        osd_duration_ms = std::clamp(osd_duration_ms, 700, 3500);
        spot_everything_max = std::clamp(spot_everything_max, 3, 12);
        cuotas_alert_pct = std::clamp(cuotas_alert_pct, 50, 99);
        cuotas_refresh_sec = std::clamp(cuotas_refresh_sec, 30, 600);
    }

    float card_radius() const {
        if (corners == "sharp-4") return 4.0f;
        if (corners == "smooth-16") return 16.0f;
        if (corners == "pill-20") return 20.0f;
        return 8.0f; // win11-8
    }

    float item_radius() const {
        if (corners == "sharp-4") return 3.0f;
        if (corners == "smooth-16") return 10.0f;
        if (corners == "pill-20") return 12.0f;
        return 6.0f;
    }

    float thumb_radius() const {
        if (corners == "sharp-4") return 3.0f;
        if (corners == "smooth-16") return 7.0f;
        if (corners == "pill-20") return 8.0f;
        return 5.0f;
    }

    uint8_t acrylic_alpha() const {
        if (material == "obsidian-flat") return 0;
        if (material == "liquid-glass") return (uint8_t)std::clamp((int)lroundf(opacity * 120.0f), 40, 180);
        if (material == "acrylic-frost") return (uint8_t)std::clamp((int)lroundf(opacity * 200.0f), 90, 235);
        // smooth-glass
        return (uint8_t)std::clamp((int)lroundf(opacity * 165.0f), 70, 225);
    }

    float panel_alpha(bool dark) const {
        if (material == "obsidian-flat") return 1.0f;
        if (material == "liquid-glass") return std::clamp(opacity * (dark ? 0.56f : 0.62f), 0.35f, 0.90f);
        if (material == "acrylic-frost") return std::clamp(opacity * (dark ? 0.78f : 0.84f), 0.45f, 0.95f);
        return std::clamp(opacity * (dark ? 0.70f : 0.76f), 0.40f, 0.92f);
    }

    double motion_open_dur() const {
        if (motion == "snappy") return 0.13;
        if (motion == "smooth-calm") return 0.28;
        return 0.22; // smooth-playful
    }

    double motion_close_dur() const {
        if (motion == "snappy") return 0.10;
        if (motion == "smooth-calm") return 0.20;
        return 0.16;
    }

    bool parse_accent_hex(float &r, float &g, float &b) const {
        unsigned ir = 0, ig = 0, ib = 0;
        if (sscanf_s(accent_hex.c_str(), "#%02x%02x%02x", &ir, &ig, &ib) == 3 ||
            sscanf_s(accent_hex.c_str(), "#%02X%02X%02X", &ir, &ig, &ib) == 3) {
            r = ir / 255.0f; g = ig / 255.0f; b = ib / 255.0f;
            return true;
        }
        return false;
    }
};

inline UINT changed_msg() {
    static UINT s_msg = RegisterWindowMessageW(L"PlasmaSettingsChanged");
    return s_msg;
}

inline std::wstring dir_path() {
    wchar_t ad[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH) == 0) return {};
    std::wstring d = std::wstring(ad) + L"\\PlasmaAudioPill";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

inline std::wstring file_path() {
    std::wstring d = dir_path();
    return d.empty() ? L"" : (d + L"\\settings.json");
}

inline void broadcast_changed() {
    UINT msg = changed_msg();
    if (msg) PostMessageW(HWND_BROADCAST, msg, 0, 0);
}

// ---------- Minimal JSON reader / writer (flat object, zero external deps) ----------
namespace detail {
inline void skip_ws(const std::string &s, size_t &i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}
inline bool parse_str(const std::string &s, size_t &i, std::string &out) {
    skip_ws(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '\\' && i < s.size()) {
            char e = s[i++];
            if (e == '"' || e == '\\' || e == '/') out.push_back(e);
            else if (e == 'n') out.push_back('\n');
            else if (e == 'r') out.push_back('\r');
            else if (e == 't') out.push_back('\t');
            else out.push_back(e);
        } else if (c == '"') {
            return true;
        } else {
            out.push_back(c);
        }
    }
    return false;
}
inline std::string read_raw_val(const std::string &s, size_t &i) {
    skip_ws(s, i);
    size_t st = i;
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != '\n' && s[i] != '\r') ++i;
    std::string v = s.substr(st, i - st);
    while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
    return v;
}
inline std::string esc(const std::string &v) {
    std::string out;
    out.reserve(v.size() + 4);
    for (char c : v) {
        if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(c); }
        else if (c == '\n') out += "\\n";
        else out.push_back(c);
    }
    return out;
}
inline void parse_json(const std::string &text, Settings &cfg) {
    size_t i = 0;
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) i = 3;
    skip_ws(text, i);
    if (i >= text.size() || text[i] != '{') return;
    ++i;
    while (i < text.size()) {
        skip_ws(text, i);
        if (i >= text.size() || text[i] == '}') break;
        if (text[i] == ',') { ++i; continue; }
        std::string key;
        if (!parse_str(text, i, key)) break;
        skip_ws(text, i);
        if (i >= text.size() || text[i] != ':') break;
        ++i;
        skip_ws(text, i);
        std::string sv;
        bool is_str = false;
        if (i < text.size() && text[i] == '"') {
            is_str = parse_str(text, i, sv);
        } else {
            sv = read_raw_val(text, i);
        }
        auto as_bool = [&](bool def) {
            if (sv == "true" || sv == "1") return true;
            if (sv == "false" || sv == "0") return false;
            return def;
        };
        auto as_int = [&](int def) {
            try { return std::stoi(sv); } catch (...) { return def; }
        };
        auto as_flt = [&](float def) {
            try { return std::stof(sv); } catch (...) { return def; }
        };

        if (key == "material" && is_str) cfg.material = sv;
        else if (key == "opacity") cfg.opacity = as_flt(cfg.opacity);
        else if (key == "corners" && is_str) cfg.corners = sv;
        else if (key == "theme_mode" && is_str) cfg.theme_mode = sv;
        else if (key == "accent_mode" && is_str) cfg.accent_mode = sv;
        else if (key == "accent_hex" && is_str) cfg.accent_hex = sv;
        else if (key == "motion" && is_str) cfg.motion = sv;

        else if (key == "media_popup_style" && is_str) cfg.media_popup_style = sv;
        else if (key == "media_auto_popup") cfg.media_auto_popup = as_bool(cfg.media_auto_popup);
        else if (key == "media_popup_anchor" && is_str) cfg.media_popup_anchor = sv;
        else if (key == "media_lyrics_mode" && is_str) cfg.media_lyrics_mode = sv;
        else if (key == "media_lyrics_width") cfg.media_lyrics_width = as_int(cfg.media_lyrics_width);
        else if (key == "media_lyrics_two_lines") cfg.media_lyrics_two_lines = as_bool(cfg.media_lyrics_two_lines);
        else if (key == "media_lyrics_icon") cfg.media_lyrics_icon = as_bool(cfg.media_lyrics_icon);
        else if (key == "media_lyrics_offset_ms") cfg.media_lyrics_offset_ms = as_int(cfg.media_lyrics_offset_ms);
        else if (key == "media_title_max_w") cfg.media_title_max_w = as_int(cfg.media_title_max_w);
        else if (key == "media_show_wave") cfg.media_show_wave = as_bool(cfg.media_show_wave);
        else if (key == "media_wave_bands") cfg.media_wave_bands = as_int(cfg.media_wave_bands);
        else if (key == "media_hide_fullscreen") cfg.media_hide_fullscreen = as_bool(cfg.media_hide_fullscreen);
        else if (key == "media_art_crossfade") cfg.media_art_crossfade = as_bool(cfg.media_art_crossfade);

        else if (key == "vol_style" && is_str) cfg.vol_style = sv;
        else if (key == "vol_step") cfg.vol_step = as_int(cfg.vol_step);
        else if (key == "vol_chime") cfg.vol_chime = as_bool(cfg.vol_chime);
        else if (key == "vol_auto_hide_ms") cfg.vol_auto_hide_ms = as_int(cfg.vol_auto_hide_ms);
        else if (key == "osd_output_device") cfg.osd_output_device = as_bool(cfg.osd_output_device);
        else if (key == "osd_label_mode" && is_str) cfg.osd_label_mode = sv;
        else if (key == "osd_caps_lock") cfg.osd_caps_lock = as_bool(cfg.osd_caps_lock);
        else if (key == "osd_num_lock") cfg.osd_num_lock = as_bool(cfg.osd_num_lock);
        else if (key == "osd_scroll_lock") cfg.osd_scroll_lock = as_bool(cfg.osd_scroll_lock);
        else if (key == "osd_duration_ms") cfg.osd_duration_ms = as_int(cfg.osd_duration_ms);

        else if (key == "spot_style" && is_str) cfg.spot_style = sv;
        else if (key == "spot_win_key") cfg.spot_win_key = as_bool(cfg.spot_win_key);
        else if (key == "spot_everything") cfg.spot_everything = as_bool(cfg.spot_everything);
        else if (key == "spot_everything_max") cfg.spot_everything_max = as_int(cfg.spot_everything_max);
        else if (key == "spot_calc") cfg.spot_calc = as_bool(cfg.spot_calc);
        else if (key == "spot_folders_downloads") cfg.spot_folders_downloads = as_bool(cfg.spot_folders_downloads);
        else if (key == "spot_folders_documents") cfg.spot_folders_documents = as_bool(cfg.spot_folders_documents);
        else if (key == "spot_folders_desktop") cfg.spot_folders_desktop = as_bool(cfg.spot_folders_desktop);
        else if (key == "spot_folders_github") cfg.spot_folders_github = as_bool(cfg.spot_folders_github);
        else if (key == "spot_folders_pictures") cfg.spot_folders_pictures = as_bool(cfg.spot_folders_pictures);
        else if (key == "spot_folders_videos") cfg.spot_folders_videos = as_bool(cfg.spot_folders_videos);
        else if (key == "spot_folders_music") cfg.spot_folders_music = as_bool(cfg.spot_folders_music);
        else if (key == "spot_folders_home") cfg.spot_folders_home = as_bool(cfg.spot_folders_home);
        else if (key == "spot_folders_appdata") cfg.spot_folders_appdata = as_bool(cfg.spot_folders_appdata);

        else if (key == "cuotas_style" && is_str) cfg.cuotas_style = sv;
        else if (key == "cuotas_tray_style" && is_str) cfg.cuotas_tray_style = sv;
        else if (key == "cuotas_alerts") cfg.cuotas_alerts = as_bool(cfg.cuotas_alerts);
        else if (key == "cuotas_alert_pct") cfg.cuotas_alert_pct = as_int(cfg.cuotas_alert_pct);
        else if (key == "cuotas_pacing_tick") cfg.cuotas_pacing_tick = as_bool(cfg.cuotas_pacing_tick);
        else if (key == "cuotas_refresh_sec") cfg.cuotas_refresh_sec = as_int(cfg.cuotas_refresh_sec);

        else if (key == "tb_hide_start") cfg.tb_hide_start = as_bool(cfg.tb_hide_start);
        else if (key == "tb_hide_control_center") cfg.tb_hide_control_center = as_bool(cfg.tb_hide_control_center);
    }
    cfg.clamp();
}

inline std::string serialize_json(const Settings &c) {
    char flt[32];
    sprintf_s(flt, "%.2f", c.opacity);
    auto b = [](bool v) { return v ? "true" : "false"; };
    std::string out = "{\n";
    auto add_s = [&](const char *k, const std::string &v) { out += "  \""; out += k; out += "\": \""; out += esc(v); out += "\",\n"; };
    auto add_b = [&](const char *k, bool v) { out += "  \""; out += k; out += "\": "; out += b(v); out += ",\n"; };
    auto add_i = [&](const char *k, int v) { out += "  \""; out += k; out += "\": "; out += std::to_string(v); out += ",\n"; };
    auto add_f = [&](const char *k, const char *v) { out += "  \""; out += k; out += "\": "; out += v; out += ",\n"; };

    add_s("material", c.material);
    add_f("opacity", flt);
    add_s("corners", c.corners);
    add_s("theme_mode", c.theme_mode);
    add_s("accent_mode", c.accent_mode);
    add_s("accent_hex", c.accent_hex);
    add_s("motion", c.motion);

    add_s("media_popup_style", c.media_popup_style);
    add_b("media_auto_popup", c.media_auto_popup);
    add_s("media_popup_anchor", c.media_popup_anchor);
    add_s("media_lyrics_mode", c.media_lyrics_mode);
    add_i("media_lyrics_width", c.media_lyrics_width);
    add_b("media_lyrics_two_lines", c.media_lyrics_two_lines);
    add_b("media_lyrics_icon", c.media_lyrics_icon);
    add_i("media_lyrics_offset_ms", c.media_lyrics_offset_ms);
    add_i("media_title_max_w", c.media_title_max_w);
    add_b("media_show_wave", c.media_show_wave);
    add_i("media_wave_bands", c.media_wave_bands);
    add_b("media_hide_fullscreen", c.media_hide_fullscreen);
    add_b("media_art_crossfade", c.media_art_crossfade);

    add_s("vol_style", c.vol_style);
    add_i("vol_step", c.vol_step);
    add_b("vol_chime", c.vol_chime);
    add_i("vol_auto_hide_ms", c.vol_auto_hide_ms);
    add_b("osd_output_device", c.osd_output_device);
    add_s("osd_label_mode", c.osd_label_mode);
    add_b("osd_caps_lock", c.osd_caps_lock);
    add_b("osd_num_lock", c.osd_num_lock);
    add_b("osd_scroll_lock", c.osd_scroll_lock);
    add_i("osd_duration_ms", c.osd_duration_ms);

    add_s("spot_style", c.spot_style);
    add_b("spot_win_key", c.spot_win_key);
    add_b("spot_everything", c.spot_everything);
    add_i("spot_everything_max", c.spot_everything_max);
    add_b("spot_calc", c.spot_calc);
    add_b("spot_folders_downloads", c.spot_folders_downloads);
    add_b("spot_folders_documents", c.spot_folders_documents);
    add_b("spot_folders_desktop", c.spot_folders_desktop);
    add_b("spot_folders_github", c.spot_folders_github);
    add_b("spot_folders_pictures", c.spot_folders_pictures);
    add_b("spot_folders_videos", c.spot_folders_videos);
    add_b("spot_folders_music", c.spot_folders_music);
    add_b("spot_folders_home", c.spot_folders_home);
    add_b("spot_folders_appdata", c.spot_folders_appdata);

    add_s("cuotas_style", c.cuotas_style);
    add_s("cuotas_tray_style", c.cuotas_tray_style);
    add_b("cuotas_alerts", c.cuotas_alerts);
    add_i("cuotas_alert_pct", c.cuotas_alert_pct);
    add_b("cuotas_pacing_tick", c.cuotas_pacing_tick);
    add_i("cuotas_refresh_sec", c.cuotas_refresh_sec);

    add_b("tb_hide_start", c.tb_hide_start);
    out += "  \"tb_hide_control_center\": ";
    out += b(c.tb_hide_control_center);
    out += "\n}\n";
    return out;
}
} // namespace detail

inline bool save(const Settings &in, bool notify = true) {
    Settings c = in;
    c.clamp();
    std::wstring path = file_path();
    if (path.empty()) return false;
    std::string text = detail::serialize_json(c);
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
    if (notify) broadcast_changed();
    return true;
}

inline const Settings &get(bool force_reload = false) {
    static Settings s_cfg;
    static FILETIME s_ft{};
    static bool s_loaded = false;
    std::wstring path = file_path();
    if (path.empty()) return s_cfg;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        if (!s_loaded) {
            s_loaded = true;
            save(s_cfg, false); // write default settings.json on first run
        }
        return s_cfg;
    }
    bool changed = force_reload || !s_loaded ||
                   fad.ftLastWriteTime.dwLowDateTime != s_ft.dwLowDateTime ||
                   fad.ftLastWriteTime.dwHighDateTime != s_ft.dwHighDateTime;
    if (changed) {
        HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER sz{};
            if (GetFileSizeEx(hf, &sz) && sz.QuadPart > 0 && sz.QuadPart < 262144) {
                std::string buf((size_t)sz.QuadPart, '\0');
                DWORD rd = 0;
                if (ReadFile(hf, buf.data(), (DWORD)buf.size(), &rd, nullptr)) {
                    Settings next;
                    detail::parse_json(buf, next);
                    s_cfg = next;
                }
            }
            CloseHandle(hf);
            s_ft = fad.ftLastWriteTime;
            s_loaded = true;
        }
    }
    return s_cfg;
}

} // namespace cfg
