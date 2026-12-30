#include "../common/d2d.hpp"
#include "../common/modules.hpp"
#include <powrprof.h>
#include <propkey.h>
#include <shlguid.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <cwctype>
#include <unordered_set>
#include <thread>
#include <mutex>
#include <atomic>

namespace {

static constexpr int SPOT_W = 660;
static constexpr int SPOT_INPUT_H = 60;
static constexpr int SPOT_ROW_H = 46;
static constexpr int MAX_RESULTS = 7;
static constexpr int ADMIN_BTN_W = 30;
static constexpr int ADMIN_BTN_H = 30;
static constexpr int ADMIN_BTN_RIGHT = 16;

struct AppEntry { std::wstring name, lower, path; bool running = false; };
enum class ItemKind { App, Calc, Sys, Uri, File };
struct SpotItem {
    ItemKind kind = ItemKind::App;
    int sys_code = 0; // 1=shutdown,2=sleep,3=restart,4=lock
    bool running = false;
    bool is_folder = false;
    uint64_t hl_mask = 0;
    std::wstring title, subtitle, target;
};

struct SettingsDef { const wchar_t *label, *desc, *uri; std::vector<const wchar_t *> aliases; };
static const SettingsDef kSettings[] = {
    { L"Settings", L"Windows Settings", L"ms-settings:", { L"settings", L"configuracion", L"ajustes" } },
    { L"Display", L"Resolution, scale, monitors", L"ms-settings:display", { L"display", L"pantalla", L"monitor" } },
    { L"Sound", L"Output, input, volume", L"ms-settings:sound", { L"sound", L"sonido", L"audio" } },
    { L"Network & internet", L"Wi-Fi, Ethernet, VPN", L"ms-settings:network", { L"network", L"red", L"wifi", L"internet", L"vpn" } },
    { L"Bluetooth & devices", L"Mouse, keyboard, headsets", L"ms-settings:bluetooth", { L"bluetooth", L"dispositivos", L"mouse", L"keyboard" } },
    { L"Personalization", L"Themes, wallpaper, colors", L"ms-settings:personalization", { L"personalization", L"tema", L"wallpaper", L"fondo" } },
    { L"Installed apps", L"Uninstall programs", L"ms-settings:appsfeatures", { L"apps", L"aplicaciones", L"uninstall", L"desinstalar" } },
    { L"Windows Update", L"Check for updates", L"ms-settings:windowsupdate", { L"update", L"actualizaciones" } },
    { L"Power & sleep", L"Battery & screen", L"ms-settings:powersleep", { L"power", L"energia", L"battery", L"bateria" } },
    { L"Storage", L"Disk space & cleanup", L"ms-settings:storagesense", { L"storage", L"almacenamiento", L"disco" } },
    { L"Privacy & security", L"Permissions & security", L"ms-settings:privacy", { L"privacy", L"privacidad", L"security", L"seguridad" } },
    { L"About", L"Device specifications", L"ms-settings:about", { L"about", L"acerca", L"sistema" } },
};
struct SysDef { int code; const wchar_t *label, *desc; std::vector<const wchar_t *> aliases; };
static const SysDef kSys[] = {
    { 1, L"Shut down", L"Turn off PC", { L"shutdown", L"shut down", L"apagar", L"power off" } },
    { 2, L"Sleep", L"Suspend PC", { L"sleep", L"suspender", L"suspend" } },
    { 3, L"Restart", L"Reboot PC", { L"restart", L"reiniciar", L"reboot" } },
    { 4, L"Lock", L"Lock session", { L"lock", L"bloquear" } },
};

// Quick access folders (user selection: all 9 common folders!)
struct FolderEntry { std::wstring label, path; std::vector<const wchar_t *> aliases; };
static std::vector<FolderEntry> g_folders;
static std::wstring known_folder_path(REFKNOWNFOLDERID fid) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(fid, 0, nullptr, &p)) && p) { out = p; CoTaskMemFree(p); }
    return out;
}
static void init_folders() {
    g_folders.clear();
    const auto &sc = cfg::get();
    auto add = [&](bool on, const wchar_t *label, const std::wstring &path, std::vector<const wchar_t *> aliases) {
        if (on && !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
            g_folders.push_back({ label, path, std::move(aliases) });
    };
    std::wstring docs = known_folder_path(FOLDERID_Documents);
    std::wstring prof = known_folder_path(FOLDERID_Profile);
    add(sc.spot_folders_downloads, L"Downloads", known_folder_path(FOLDERID_Downloads), { L"downloads", L"descargas", L"down" });
    add(sc.spot_folders_documents, L"Documents", docs, { L"documents", L"documentos", L"docs" });
    add(sc.spot_folders_desktop, L"Desktop", known_folder_path(FOLDERID_Desktop), { L"desktop", L"escritorio" });
    add(sc.spot_folders_github, L"GitHub", docs.empty() ? (prof + L"\\Documents\\Github") : (docs + L"\\Github"), { L"github", L"git", L"repos", L"codigo" });
    add(sc.spot_folders_pictures, L"Pictures", known_folder_path(FOLDERID_Pictures), { L"pictures", L"imagenes", L"fotos", L"img" });
    add(sc.spot_folders_videos, L"Videos", known_folder_path(FOLDERID_Videos), { L"videos", L"peliculas" });
    add(sc.spot_folders_music, L"Music", known_folder_path(FOLDERID_Music), { L"music", L"musica" });
    add(sc.spot_folders_home, L"Home", prof, { L"home", L"inicio", L"usuario", L"profile" });
    add(sc.spot_folders_appdata, L"AppData", known_folder_path(FOLDERID_RoamingAppData), { L"appdata", L"roaming" });
}

static std::wstring to_lower(const std::wstring &s) {
    std::wstring o = s;
    for (auto &c : o) c = (wchar_t)towlower(c);
    return o;
}
static bool is_sep(wchar_t c) {
    return c == L' ' || c == L'-' || c == L'_' || c == L'.' || c == L'(' || c == L')' || c == L'/' || c == L'\\';
}
static bool word_prefix(const std::wstring &text, const std::wstring &q) {
    if (q.empty()) return false;
    if (text.rfind(q, 0) == 0) return true;
    bool at = true;
    for (size_t i = 0; i < text.size(); ++i) {
        if (at && !is_sep(text[i]) && text.compare(i, q.size(), q) == 0) return true;
        at = is_sep(text[i]);
    }
    return false;
}
static bool acronym_match(const std::wstring &name, const std::wstring &q, uint64_t &hl) {
    if (q.size() < 2) return false;
    for (wchar_t c : q) if (!iswalnum(c)) return false;
    size_t qi = 0; bool at = true; uint64_t mask = 0;
    for (size_t i = 0; i < name.size(); ++i) {
        wchar_t c = name[i];
        if (at && !is_sep(c)) {
            if (qi < q.size() && c == q[qi]) {
                if (i < 64) mask |= (1ULL << i);
                if (++qi == q.size()) { hl |= mask; return true; }
            } else return false;
            at = false;
        } else if (is_sep(c)) at = true;
    }
    if (qi == q.size()) { hl |= mask; return true; }
    return false;
}
static uint64_t span_mask(size_t pos, size_t len) {
    if (pos >= 64 || len == 0) return 0;
    size_t clen = std::min(len, 64 - pos);
    return (clen >= 64 ? ~0ULL : ((1ULL << clen) - 1ULL)) << pos;
}
static bool score_token(const std::wstring &name, const std::wstring &q, int &out, uint64_t &hl) {
    if (q.empty()) return false;
    if (name == q) { out = 1000; hl |= span_mask(0, name.size()); return true; }
    if (name.rfind(q, 0) == 0) { out = 850 - (int)name.size(); hl |= span_mask(0, q.size()); return true; }
    bool at = true;
    for (size_t i = 0; i < name.size(); ++i) {
        if (at && !is_sep(name[i]) && name.compare(i, q.size(), q) == 0) {
            out = 700 - (int)i - (int)name.size(); hl |= span_mask(i, q.size()); return true;
        }
        at = is_sep(name[i]);
    }
    if (acronym_match(name, q, hl)) { out = 550 - (int)name.size(); return true; }
    if (q.size() >= 3) {
        auto pos = name.find(q);
        if (pos != std::wstring::npos) { out = 400 - (int)pos * 2 - (int)name.size(); hl |= span_mask(pos, q.size()); return true; }
    }
    return false;
}
static bool score_app(const std::wstring &name, const std::wstring &q, int &out, uint64_t &hl) {
    std::vector<std::wstring> toks;
    std::wstring cur;
    for (wchar_t c : q) {
        if (c == L' ') { if (!cur.empty()) { toks.push_back(cur); cur.clear(); } }
        else cur.push_back(c);
    }
    if (!cur.empty()) toks.push_back(cur);
    if (toks.empty()) return false;
    int sum = 0; hl = 0;
    for (auto &t : toks) { int sc = 0; if (!score_token(name, t, sc, hl)) return false; sum += sc; }
    out = sum / (int)toks.size();
    return true;
}

// Inline calculator (+ - * / ^ parentheses)
struct Calc {
    std::wstring s; size_t p = 0; bool ok = true;
    double parse_add() {
        double v = parse_mul();
        while (ok && p < s.size() && (s[p] == L'+' || s[p] == L'-')) {
            wchar_t op = s[p++]; double r = parse_mul();
            v = op == L'+' ? v + r : v - r;
        }
        return v;
    }
    double parse_mul() {
        double v = parse_pow();
        while (ok && p < s.size() && (s[p] == L'*' || s[p] == L'/')) {
            wchar_t op = s[p++]; double r = parse_pow();
            if (op == L'*') v *= r;
            else if (fabs(r) > 1e-12) v /= r;
            else { ok = false; return 0; }
        }
        return v;
    }
    double parse_pow() {
        double b = parse_atom();
        if (ok && p < s.size() && s[p] == L'^') { ++p; return pow(b, parse_pow()); }
        return b;
    }
    double parse_atom() {
        if (!ok || p >= s.size()) { ok = false; return 0; }
        if (s[p] == L'-') { ++p; return -parse_atom(); }
        if (s[p] == L'(') {
            ++p; double v = parse_add();
            if (!ok || p >= s.size() || s[p] != L')') { ok = false; return 0; }
            ++p; return v;
        }
        size_t st = p;
        while (p < s.size() && (iswdigit(s[p]) || s[p] == L'.')) ++p;
        if (p == st) { ok = false; return 0; }
        return _wtof(s.substr(st, p - st).c_str());
    }
};
static bool eval_calc(const std::wstring &in, std::wstring &out) {
    std::wstring c; bool has_op = false;
    for (wchar_t ch : in) {
        if (!iswspace(ch)) {
            c.push_back(ch);
            if (ch == L'+' || ch == L'-' || ch == L'*' || ch == L'/' || ch == L'^') has_op = true;
        }
    }
    if (!has_op || c.empty()) return false;
    Calc calc{ c };
    double v = calc.parse_add();
    if (!calc.ok || calc.p != c.size() || !isfinite(v)) return false;
    wchar_t buf[64];
    if (fabs(v - round(v)) < 1e-9 && fabs(v) < 1e15) swprintf_s(buf, L"%lld", (long long)llround(v));
    else {
        swprintf_s(buf, L"%.6f", v);
        std::wstring w(buf);
        while (!w.empty() && w.back() == L'0') w.pop_back();
        if (!w.empty() && w.back() == L'.') w.pop_back();
        out = w; return true;
    }
    out = buf; return true;
}

// ---------- App state ----------
static ui::D2DEngine g_eng;
static ui::Surface g_surf;
static ui::Theme g_theme;
static HWND g_hwnd = nullptr;
static HHOOK g_hook = nullptr;
static bool g_win_down = false, g_win_dirty = false;
static std::vector<AppEntry> g_apps;
static std::wstring g_query;
static std::vector<SpotItem> g_results;
static int g_selected = 0, g_hover_admin = -1;
static int g_base_x = 0, g_base_y = 0;
static bool g_visible = false, g_closing = false, g_has_sel = false;
static ui::FluentTransition g_open_tr;
static ui::Spring g_height = ui::Spring::critical((float)SPOT_INPUT_H, 26.0f);
static ui::Spring g_sel_y = ui::Spring::follow((float)(SPOT_INPUT_H + 8));
static ui::Spring g_caret_x = ui::Spring::critical(0.0f, 30.0f);
static ui::Spring g_res_fade = ui::Spring::critical(0.0f, 26.0f);
static UINT g_frame_ms = 8;
static double g_last_t = 0.0;
static int g_last_win_y = -99999, g_last_win_h = -1, g_last_alpha = -1;

static void scan_dir(const std::wstring &dir, std::unordered_set<std::wstring> &seen, int depth) {
    if (depth > 4) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.') continue;
        std::wstring full = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) scan_dir(full, seen, depth + 1);
        else {
            std::wstring fn = fd.cFileName;
            if (fn.size() > 4 && _wcsicmp(fn.c_str() + fn.size() - 4, L".lnk") == 0) {
                std::wstring stem = fn.substr(0, fn.size() - 4);
                std::wstring low = to_lower(stem);
                if (low.find(L"uninstall") != std::wstring::npos || low.find(L"desinstalar") != std::wstring::npos || low.find(L"readme") != std::wstring::npos) continue;
                if (seen.insert(low).second) g_apps.push_back({ stem, low, full });
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
static bool looks_like_aumid(const std::wstring &id) {
    return id.find(L'!') != std::wstring::npos && id.find(L'_') != std::wstring::npos;
}
static void scan_uwp_apps(std::unordered_set<std::wstring> &seen) {
    IShellItem *folder = nullptr;
    if (FAILED(SHCreateItemFromParsingName(L"shell:AppsFolder", nullptr, IID_PPV_ARGS(&folder))) || !folder) return;
    IEnumShellItems *en = nullptr;
    if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&en))) && en) {
        IShellItem *child = nullptr;
        while (en->Next(1, &child, nullptr) == S_OK && child) {
            std::wstring aumid, title;
            IShellItem2 *it2 = nullptr;
            if (SUCCEEDED(child->QueryInterface(IID_PPV_ARGS(&it2))) && it2) {
                LPWSTR id = nullptr;
                if (SUCCEEDED(it2->GetString(PKEY_AppUserModel_ID, &id)) && id) { aumid = id; CoTaskMemFree(id); }
                it2->Release();
            }
            LPWSTR disp = nullptr;
            if (SUCCEEDED(child->GetDisplayName(SIGDN_NORMALDISPLAY, &disp)) && disp) { title = disp; CoTaskMemFree(disp); }
            if (looks_like_aumid(aumid) && !title.empty()) {
                std::wstring low = to_lower(title);
                if (low.find(L"uninstall") == std::wstring::npos && low.find(L"desinstalar") == std::wstring::npos && seen.insert(low).second) {
                    g_apps.push_back({ title, low, L"shell:AppsFolder\\" + aumid, false });
                }
            }
            child->Release();
        }
        en->Release();
    }
    folder->Release();
}
static void refresh_running_flags() {
    std::unordered_set<std::wstring> procs;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{ sizeof(pe) };
        if (Process32FirstW(snap, &pe)) {
            do {
                std::wstring n = to_lower(pe.szExeFile);
                if (n.size() > 4 && n.substr(n.size() - 4) == L".exe") n.resize(n.size() - 4);
                procs.insert(n);
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
    for (auto &a : g_apps) {
        a.running = procs.count(a.lower) > 0;
        if (!a.running && a.lower.find(L' ') != std::wstring::npos) {
            std::wstring compact;
            for (wchar_t c : a.lower) if (!is_sep(c)) compact.push_back(c);
            a.running = procs.count(compact) > 0;
        }
    }
}
static void index_apps() {
    if (!g_apps.empty()) return;
    std::unordered_set<std::wstring> seen;
    wchar_t buf[MAX_PATH];
    if (GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH) > 0)
        scan_dir(std::wstring(buf) + L"\\Microsoft\\Windows\\Start Menu\\Programs", seen, 0);
    if (GetEnvironmentVariableW(L"ProgramData", buf, MAX_PATH) > 0)
        scan_dir(std::wstring(buf) + L"\\Microsoft\\Windows\\Start Menu\\Programs", seen, 0);
    scan_uwp_apps(seen);
    std::sort(g_apps.begin(), g_apps.end(), [](const AppEntry &a, const AppEntry &b) { return a.lower < b.lower; });
}

// ---------- Everything IPC file search (ported from fursonek/smooth everything.rs) ----------
namespace ev_ipc {
    static constexpr ULONG_PTR IS_DB_LOADED = 401;
    static constexpr ULONG_PTR QUERY2W = 18;
    static constexpr uint32_t FULL_PATH_AND_NAME = 4;
    static constexpr uint32_t DATE_MODIFIED_DESCENDING = 14;
    static constexpr DWORD TIMEOUT_MS = 220;

    static thread_local bool t_got_reply = false;
    static thread_local HWND t_expected_sender = nullptr;
    static thread_local std::vector<uint8_t> t_reply;

    static LRESULT CALLBACK reply_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_COPYDATA && lp != 0) {
            const auto *cds = reinterpret_cast<const COPYDATASTRUCT *>(lp);
            if (cds->dwData == (ULONG_PTR)(uint32_t)(uintptr_t)h && cds->lpData && cds->cbData <= 1024 * 1024 &&
                (HWND)wp == t_expected_sender) {
                const auto *b = reinterpret_cast<const uint8_t *>(cds->lpData);
                t_reply.assign(b, b + cds->cbData);
                t_got_reply = true;
                return 1;
            }
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    static bool send_chk(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        DWORD_PTR res = 0;
        return SendMessageTimeoutW(h, msg, wp, lp, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, TIMEOUT_MS, &res) != 0 && res != 0;
    }

    static uint32_t rd_u32(const std::vector<uint8_t> &d, size_t at) {
        uint32_t v = 0;
        if (at + 4 <= d.size()) memcpy(&v, d.data() + at, 4);
        return v;
    }

    struct Hit { std::wstring name, path, parent; bool folder = false; };

    static std::vector<Hit> search(const std::wstring &query, size_t max_hits) {
        std::vector<Hit> out;
        if (max_hits == 0 || query.size() < 3) return out;
        if (query.find_first_of(L"\\/?*") != std::wstring::npos) return out;

        HWND server = FindWindowW(L"EVERYTHING_TASKBAR_NOTIFICATION", nullptr);
        if (!server) server = FindWindowW(L"EVERYTHING_TASKBAR_NOTIFICATION_(1.5a)", nullptr);
        if (!server || !send_chk(server, WM_USER, IS_DB_LOADED, 0)) return out;

        // Quote every word so Everything treats it literally.
        std::wstring filter;
        std::wstring cur;
        for (wchar_t c : query) {
            if (iswspace(c)) {
                if (!cur.empty()) { if (!filter.empty()) filter += L' '; filter += L'"' + cur + L'"'; cur.clear(); }
            } else if (c != L'"') {
                cur.push_back(c);
            }
        }
        if (!cur.empty()) { if (!filter.empty()) filter += L' '; filter += L'"' + cur + L'"'; }
        if (filter.empty()) return out;
        filter += L" !\"$Recycle.Bin\" !\"\\AppData\\Local\\Temp\\\" !\"\\node_modules\\\" !\"\\.git\\\"";

        static bool reg = false;
        HINSTANCE hi = GetModuleHandleW(nullptr);
        if (!reg) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = reply_proc;
            wc.hInstance = hi;
            wc.lpszClassName = L"PlasmaEverythingReply";
            RegisterClassW(&wc);
            reg = true;
        }
        HWND h = CreateWindowExW(0, L"PlasmaEverythingReply", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hi, nullptr);
        if (!h) return out;

        uint32_t id = (uint32_t)(uintptr_t)h;
        uint32_t hdr[7] = { id, id, 0, 0, (uint32_t)max_hits, FULL_PATH_AND_NAME, DATE_MODIFIED_DESCENDING };
        std::vector<uint8_t> payload(sizeof(hdr) + (filter.size() + 1) * sizeof(wchar_t));
        memcpy(payload.data(), hdr, sizeof(hdr));
        memcpy(payload.data() + sizeof(hdr), filter.c_str(), (filter.size() + 1) * sizeof(wchar_t));

        COPYDATASTRUCT cds{};
        cds.dwData = QUERY2W;
        cds.cbData = (DWORD)payload.size();
        cds.lpData = payload.data();

        t_got_reply = false;
        t_expected_sender = server;
        t_reply.clear();
        if (send_chk(server, WM_COPYDATA, (WPARAM)h, (LPARAM)&cds)) {
            ULONGLONG deadline = GetTickCount64() + TIMEOUT_MS;
            while (!t_got_reply) {
                MSG m{};
                PeekMessageW(&m, h, 0, 0, PM_NOREMOVE);
                if (t_got_reply) break;
                ULONGLONG now = GetTickCount64();
                if (now >= deadline) break;
                DWORD wait = MsgWaitForMultipleObjectsEx(0, nullptr, (DWORD)(deadline - now), QS_SENDMESSAGE, MWMO_INPUTAVAILABLE);
                if (wait != WAIT_OBJECT_0) break;
            }
        }
        DestroyWindow(h);
        if (!t_got_reply || t_reply.size() < 20) return out;

        uint32_t count = rd_u32(t_reply, 4);
        if (count > max_hits || rd_u32(t_reply, 12) != FULL_PATH_AND_NAME) return out;
        size_t table_end = 20 + (size_t)count * 8;
        if (table_end > t_reply.size()) return out;

        for (uint32_t i = 0; i < count; ++i) {
            uint32_t flags = rd_u32(t_reply, 20 + i * 8);
            uint32_t off = rd_u32(t_reply, 20 + i * 8 + 4);
            if (off < table_end || off + 4 > t_reply.size()) break;
            uint32_t len = rd_u32(t_reply, off);
            size_t bytes = ((size_t)len + 1) * 2;
            if (off + 4 + bytes > t_reply.size()) break;
            const auto *ws = reinterpret_cast<const wchar_t *>(t_reply.data() + off + 4);
            if (ws[len] != L'\0') continue;
            std::wstring path(ws, len);
            if (path.size() < 3 || path[1] != L':') continue;
            auto sl = path.rfind(L'\\');
            if (sl == std::wstring::npos || sl + 1 >= path.size()) continue;
            std::wstring name = path.substr(sl + 1);
            std::wstring parent = path.substr(0, sl);
            if (parent.size() > 38) parent = L"\u2026" + parent.substr(parent.size() - 37);
            out.push_back({ std::move(name), std::move(path), std::move(parent), (flags & 1) != 0 });
        }
        return out;
    }
}

// Async Everything worker so typing & animations NEVER hitch or drift out of sync.
static std::mutex g_ev_mtx;
static std::wstring g_ev_req_q;
static std::atomic<uint64_t> g_ev_req_gen{0};
static std::atomic<bool> g_ev_stop{false};
static HANDLE g_ev_wake = nullptr;
static std::vector<ev_ipc::Hit> g_ev_hits;
static uint64_t g_ev_hits_gen = 0;

static void ev_worker() {
    uint64_t done = 0;
    while (!g_ev_stop.load()) {
        if (g_ev_wake) WaitForSingleObject(g_ev_wake, INFINITE);
        if (g_ev_stop.load()) break;
        uint64_t gen = g_ev_req_gen.load();
        if (gen == 0 || gen == done) continue;
        std::wstring q;
        {
            std::lock_guard<std::mutex> lk(g_ev_mtx);
            q = g_ev_req_q;
        }
        auto hits = ev_ipc::search(q, (uint32_t)std::clamp(cfg::get().spot_everything_max, 3, 12));
        if (g_ev_req_gen.load() == gen) {
            std::lock_guard<std::mutex> lk(g_ev_mtx);
            g_ev_hits = std::move(hits);
            g_ev_hits_gen = gen;
            done = gen;
            if (g_hwnd) PostMessageW(g_hwnd, WM_USER + 43, (WPARAM)gen, 0);
        }
    }
}

static void refresh_results(bool merge_ev = false) {
    g_results.clear();
    std::wstring ql = to_lower(g_query);
    while (!ql.empty() && ql.front() == L' ') ql.erase(ql.begin());
    while (!ql.empty() && ql.back() == L' ') ql.pop_back();
    if (ql.empty()) {
        g_ev_req_gen.fetch_add(1);
        g_selected = 0; g_hover_admin = -1;
        return;
    }

    std::wstring cv;
    bool is_calc = cfg::get().spot_calc && eval_calc(g_query, cv);
    if (is_calc) {
        g_results.push_back({ ItemKind::Calc, 0, false, false, 0, g_query + L"  =  " + cv, L"Enter to copy", cv });
    }
    // Quick entry to open cplusplushell Settings window in-process
    if (word_prefix(L"cplusplushell settings ajustes config personalizar", ql)) {
        g_results.push_back({ ItemKind::Uri, 0, false, false, 0, L"cplusplushell Settings", L"Personalizar m\u00f3dulos", L"cph:settings" });
    }
    for (auto &sd : kSys) {
        for (auto *a : sd.aliases) if (word_prefix(a, ql)) {
            g_results.push_back({ ItemKind::Sys, sd.code, false, false, 0, sd.label, sd.desc, L"" }); break;
        }
    }
    init_folders();
    for (auto &fe : g_folders) {
        bool m = word_prefix(to_lower(fe.label), ql);
        if (!m) for (auto *a : fe.aliases) if (word_prefix(a, ql)) { m = true; break; }
        if (m) {
            g_results.push_back({ ItemKind::File, 0, false, true, 0, fe.label, L"Carpeta", fe.path });
            if ((int)g_results.size() >= MAX_RESULTS) break;
        }
    }
    int sa = 0;
    for (auto &st : kSettings) {
        bool m = word_prefix(to_lower(st.label), ql);
        if (!m) for (auto *a : st.aliases) if (word_prefix(a, ql)) { m = true; break; }
        if (m) {
            g_results.push_back({ ItemKind::Uri, 0, false, false, 0, st.label, st.desc, st.uri });
            if (++sa >= 3 || (int)g_results.size() >= MAX_RESULTS) break;
        }
    }
    struct ScoredApp { int score; uint64_t hl; const AppEntry *e; };
    std::vector<ScoredApp> scored;
    for (auto &e : g_apps) { int sc = 0; uint64_t hl = 0; if (score_app(e.lower, ql, sc, hl)) scored.push_back({ sc, hl, &e }); }
    std::sort(scored.begin(), scored.end(), [](const ScoredApp &a, const ScoredApp &b) {
        return a.score != b.score ? a.score > b.score : a.e->lower < b.e->lower;
    });
    for (auto &p : scored) {
        if ((int)g_results.size() >= MAX_RESULTS) break;
        g_results.push_back({ ItemKind::App, 0, p.e->running, false, p.hl, p.e->name, L"App", p.e->path });
    }
    // Non-blocking Everything file search (queue async; append hits when WM_USER+43 arrives).
    if (cfg::get().spot_everything && !is_calc && ql.size() >= 3 && (int)g_results.size() < MAX_RESULTS) {
        if (merge_ev) {
            std::lock_guard<std::mutex> lk(g_ev_mtx);
            if (g_ev_hits_gen == g_ev_req_gen.load()) {
                for (auto &hit : g_ev_hits) {
                    if ((int)g_results.size() >= MAX_RESULTS) break;
                    g_results.push_back({ ItemKind::File, 0, false, hit.folder, 0, hit.name, hit.parent, hit.path });
                }
            }
        } else {
            {
                std::lock_guard<std::mutex> lk(g_ev_mtx);
                g_ev_req_q = ql;
            }
            g_ev_req_gen.fetch_add(1);
            if (g_ev_wake) SetEvent(g_ev_wake);
        }
    }
    if (g_selected >= (int)g_results.size()) g_selected = 0;
    g_hover_admin = -1;
}

static float target_h() {
    return g_results.empty() ? (float)SPOT_INPUT_H : (float)(SPOT_INPUT_H + 8 + (int)g_results.size() * SPOT_ROW_H + 10);
}
static int row_at(int y) {
    int top = SPOT_INPUT_H + 8;
    if (y < top) return -1;
    int idx = (y - top) / SPOT_ROW_H;
    return (idx >= 0 && idx < (int)g_results.size()) ? idx : -1;
}
static bool hit_admin(int x, int y, int idx) {
    int bx = SPOT_W - ADMIN_BTN_RIGHT - ADMIN_BTN_W;
    int by = SPOT_INPUT_H + 8 + idx * SPOT_ROW_H + (SPOT_ROW_H - 2 - ADMIN_BTN_H) / 2;
    return x >= bx - 2 && x <= bx + ADMIN_BTN_W + 2 && y >= by - 2 && y <= by + ADMIN_BTN_H + 2;
}
static void copy_clip(const std::wstring &t) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    size_t bytes = (t.size() + 1) * 2;
    if (HGLOBAL m = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void *p = GlobalLock(m)) { memcpy(p, t.c_str(), bytes); GlobalUnlock(m); SetClipboardData(CF_UNICODETEXT, m); }
    }
    CloseClipboard();
}
static void launch_item(const SpotItem &it, bool as_admin) {
    if (it.kind == ItemKind::App || it.kind == ItemKind::File) {
        ShellExecuteW(nullptr, (it.kind == ItemKind::App && as_admin) ? L"runas" : nullptr, it.target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (it.kind == ItemKind::Calc) {
        copy_clip(it.target);
    } else if (it.kind == ItemKind::Uri) {
        if (it.target == L"cph:settings") cph_open_settings();
        else ShellExecuteW(nullptr, nullptr, it.target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (it.kind == ItemKind::Sys) {
        if (it.sys_code == 1) ShellExecuteW(nullptr, nullptr, L"shutdown.exe", L"/s /t 0", nullptr, SW_HIDE);
        else if (it.sys_code == 2) SetSuspendState(0, 0, 0);
        else if (it.sys_code == 3) ShellExecuteW(nullptr, nullptr, L"shutdown.exe", L"/r /t 0", nullptr, SW_HIDE);
        else if (it.sys_code == 4) LockWorkStation();
    }
}

static void render_frame() {
    if (!g_visible) return;
    int h = std::max(SPOT_INPUT_H, (int)lroundf(g_height.value));
    float op = std::clamp(g_open_tr.progress, 0.0f, 1.0f);
    float rf = std::clamp(g_res_fade.value, 0.0f, 1.0f);
    int dy = (int)lroundf(-14.0f * (1.0f - op));
    int wy = g_base_y + dy;
    BYTE alpha = (BYTE)std::clamp((int)lroundf(op * 255.0f), 0, 255);
    if (alpha != g_last_alpha) { SetLayeredWindowAttributes(g_hwnd, 0, alpha, LWA_ALPHA); g_last_alpha = alpha; }
    if (wy != g_last_win_y || h != g_last_win_h) {
        SetWindowPos(g_hwnd, nullptr, g_base_x, wy, SPOT_W, h, SWP_NOZORDER | SWP_NOACTIVATE);
        g_last_win_y = wy; g_last_win_h = h;
    }

    g_surf.resize(SPOT_W, h);
    if (!g_surf.begin()) return;
    g_surf.clear(0, 0, 0, 0);

    // Smooth layered glass surface over real Windows 11 DWM Acrylic
    float r_card = ui::card_radius();
    g_surf.glass_panel(0, 0, (float)SPOT_W, (float)h, r_card, g_theme.dark);
    if (cfg::get().spot_style == "apple-airy") {
        float fg0 = g_theme.fg();
        g_surf.fill_round_grad_v(0, 0, (float)SPOT_W, (float)SPOT_INPUT_H, r_card, fg0, fg0, fg0, g_theme.dark ? 0.04f : 0.06f, fg0, fg0, fg0, 0.0f);
    }

    float fg = g_theme.fg(), sa = g_theme.sec_a();
    g_surf.icon_search(30.0f, SPOT_INPUT_H * 0.5f, 20.0f, fg, fg, fg, 0.65f);
    float tx = 56.0f, tw = SPOT_W - tx - 24.0f;
    if (g_query.empty()) {
        g_surf.text_display(L"Search apps or calculate\u2026", tx, 0, tw, SPOT_INPUT_H, 19.0f, 400, 0, fg, fg, fg, sa);
    } else {
        g_surf.text_display(g_query, tx, 0, tw, SPOT_INPUT_H, 19.0f, 400, 0, fg, fg, fg, 0.98f);
        float cx = tx + std::min(g_caret_x.value, tw - 2.0f) + 1.5f;
        g_surf.fill_round(cx, 18.0f, 2.0f, SPOT_INPUT_H - 36.0f, 1.0f, g_theme.ar, g_theme.ag, g_theme.ab, 1.0f);
    }

    if (!g_results.empty() && rf > 0.01f && h > SPOT_INPUT_H + 6) {
        g_surf.line(ui::ds::SP_LG, (float)SPOT_INPUT_H, SPOT_W - ui::ds::SP_LG, (float)SPOT_INPUT_H, ui::ds::BORDER_W, fg, fg, fg, ui::ds::DIVIDER_A * rf);
        if (g_sel_y.value < h - 6) {
            float sc = g_theme.dark ? 1.0f : 0.0f;
            g_surf.fill_round(ui::ds::SP_SM, g_sel_y.value, SPOT_W - 16.0f, SPOT_ROW_H - 2.0f, ui::ds::R_ITEM, sc, sc, sc, (g_theme.dark ? ui::ds::SEL_DARK : ui::ds::SEL_LIGHT) * rf);
            g_surf.stroke_round(ui::ds::SP_SM + 0.5f, g_sel_y.value + 0.5f, SPOT_W - 17.0f, SPOT_ROW_H - 3.0f, ui::ds::R_ITEM, ui::ds::BORDER_W, fg, fg, fg, (g_theme.dark ? 0.08f : 0.05f) * rf);
        }
        for (int i = 0; i < (int)g_results.size(); ++i) {
            float y = (float)(SPOT_INPUT_H + 8 + i * SPOT_ROW_H);
            if (y > h - 4) break;
            auto &r = g_results[i];
            if (r.kind == ItemKind::Calc) {
                g_surf.fill_round(22.0f, y + 10.0f, 24.0f, 24.0f, 6.0f, g_theme.ar, g_theme.ag, g_theme.ab, 0.22f * rf);
                g_surf.text(L"=", 22.0f, y + 10.0f, 24.0f, 24.0f, 15.0f, 600, 1, g_theme.ar, g_theme.ag, g_theme.ab, rf);
                g_surf.text(r.title, 56.0f, y, SPOT_W - 198.0f, SPOT_ROW_H - 2.0f, 14.5f, 600, 0, fg, fg, fg, rf);
                g_surf.text(r.subtitle, SPOT_W - 150.0f, y, 128.0f, SPOT_ROW_H - 2.0f, 11.5f, 400, 2, fg, fg, fg, sa * rf);
            } else if (r.kind == ItemKind::Sys) {
                float br = r.sys_code == 1 ? 0.84f : g_theme.ar, bg = r.sys_code == 1 ? 0.23f : g_theme.ag, bb = r.sys_code == 1 ? 0.29f : g_theme.ab;
                g_surf.fill_round(22.0f, y + 10.0f, 24.0f, 24.0f, 6.0f, br, bg, bb, 0.24f * rf);
                if (r.sys_code == 1) g_surf.icon_power(34.0f, y + 22.0f, 14.5f, br, bg, bb, rf);
                else if (r.sys_code == 2) g_surf.icon_sleep(34.0f, y + 22.0f, 14.5f, br, bg, bb, rf);
                else if (r.sys_code == 3) g_surf.icon_restart(34.0f, y + 22.0f, 14.5f, br, bg, bb, rf);
                else g_surf.icon_lock(34.0f, y + 22.0f, 14.5f, br, bg, bb, rf);
                g_surf.text(r.title, 56.0f, y, SPOT_W - 238.0f, SPOT_ROW_H - 2.0f, 14.5f, 500, 0, fg, fg, fg, rf);
                g_surf.text(r.subtitle, SPOT_W - 190.0f, y, 168.0f, SPOT_ROW_H - 2.0f, 11.5f, 400, 2, fg, fg, fg, sa * rf);
            } else if (r.kind == ItemKind::Uri) {
                g_surf.fill_round(22.0f, y + 10.0f, 24.0f, 24.0f, 6.0f, g_theme.ar, g_theme.ag, g_theme.ab, 0.22f * rf);
                g_surf.icon_gear(34.0f, y + 22.0f, 15.0f, g_theme.ar, g_theme.ag, g_theme.ab, rf);
                g_surf.text(r.title, 56.0f, y, SPOT_W - 248.0f, SPOT_ROW_H - 2.0f, 14.5f, 500, 0, fg, fg, fg, rf);
                g_surf.text(r.subtitle, SPOT_W - 220.0f, y, 198.0f, SPOT_ROW_H - 2.0f, 11.5f, 400, 2, fg, fg, fg, sa * rf);
            } else if (r.kind == ItemKind::File) {
                if (!g_surf.draw_icon(r.target, 22.0f, y + 10.0f, 24.0f, rf)) {
                    g_surf.icon_file(34.0f, y + 22.0f, 16.0f, r.is_folder,
                        r.is_folder ? g_theme.ar : fg, r.is_folder ? g_theme.ag : fg, r.is_folder ? g_theme.ab : fg, 0.88f * rf);
                }
                g_surf.text(r.title, 56.0f, y, SPOT_W - 200.0f, SPOT_ROW_H - 2.0f, 14.0f, r.is_folder ? 600 : 500, 0, fg, fg, fg, rf);
                // Smooth category chip pill for folders / files
                std::wstring chip = r.is_folder ? L"Carpeta" : L"Archivo";
                float cw = g_surf.measure(chip, 10.5f, 600) + 14.0f;
                float cx = SPOT_W - 20.0f - cw;
                g_surf.fill_round(cx, y + 12.0f, cw, 20.0f, 6.0f,
                    r.is_folder ? g_theme.ar : fg, r.is_folder ? g_theme.ag : fg, r.is_folder ? g_theme.ab : fg,
                    (r.is_folder ? 0.16f : 0.08f) * rf);
                g_surf.text(chip, cx, y + 12.0f, cw, 20.0f, 10.5f, 600, 1,
                    r.is_folder ? g_theme.ar : fg, r.is_folder ? g_theme.ag : fg, r.is_folder ? g_theme.ab : fg, 0.92f * rf);
            } else {
                g_surf.draw_icon(r.target, 22.0f, y + 10.0f, 24.0f, rf);
                if (r.running) {
                    g_surf.fill_circle(34.0f, y + 37.5f, 2.0f, g_theme.ar, g_theme.ag, g_theme.ab, 0.95f * rf);
                }
                float bx = (float)(SPOT_W - ADMIN_BTN_RIGHT - ADMIN_BTN_W);
                float by = y + (SPOT_ROW_H - 2.0f - ADMIN_BTN_H) * 0.5f;
                bool hov = (g_hover_admin == i), sel = (g_selected == i);
                bool is_uwp = (r.target.rfind(L"shell:", 0) == 0);
                float hw = sel ? (is_uwp ? 60.0f : 110.0f) : 44.0f;
                const wchar_t *hint = is_uwp ? L"App" : (hov ? L"Run as admin" : (sel ? L"Admin" : L"App"));
                float title_w = (is_uwp ? (SPOT_W - 24.0f) : (bx - 10.0f)) - 56.0f - hw - 8.0f;
                g_surf.text_highlight(r.title, r.hl_mask, 56.0f, y, title_w, SPOT_ROW_H - 2.0f, 14.5f, 500, 0,
                    fg, fg, fg, rf, g_theme.ar, g_theme.ag, g_theme.ab, rf);
                if (!is_uwp) {
                    g_surf.text(hint, bx - 10.0f - hw, y, hw, SPOT_ROW_H - 2.0f, 11.5f, 400, 2,
                        hov ? g_theme.ar : fg, hov ? g_theme.ag : fg, hov ? g_theme.ab : fg, (hov ? 1.0f : sa) * rf);
                    float pa = hov ? 0.34f : (sel ? 0.14f : 0.06f);
                    g_surf.fill_round(bx, by, (float)ADMIN_BTN_W, (float)ADMIN_BTN_H, 6.0f,
                        hov ? g_theme.ar : fg, hov ? g_theme.ag : fg, hov ? g_theme.ab : fg, pa * rf);
                    g_surf.icon_shield(bx + ADMIN_BTN_W * 0.5f, by + ADMIN_BTN_H * 0.5f, 15.0f,
                        hov ? g_theme.ar : fg, hov ? g_theme.ag : fg, hov ? g_theme.ab : fg,
                        (hov ? 1.0f : (sel ? 0.95f : 0.65f)) * rf);
                } else if (r.kind == ItemKind::File) {
                if (!g_surf.draw_icon(r.target, 22.0f, y + 10.0f, 24.0f, rf)) {
                    g_surf.icon_file(34.0f, y + 22.0f, 16.0f, r.is_folder,
                        r.is_folder ? g_theme.ar : fg, r.is_folder ? g_theme.ag : fg, r.is_folder ? g_theme.ab : fg, 0.88f * rf);
                }
                g_surf.text(r.title, 56.0f, y, SPOT_W - 200.0f, SPOT_ROW_H - 2.0f, 14.0f, r.is_folder ? 600 : 500, 0, fg, fg, fg, rf);
                // Smooth category chip pill for folders / files
                std::wstring chip = r.is_folder ? L"Carpeta" : L"Archivo";
                float cw = g_surf.measure(chip, 10.5f, 600) + 14.0f;
                float cx = SPOT_W - 20.0f - cw;
                g_surf.fill_round(cx, y + 12.0f, cw, 20.0f, 6.0f,
                    r.is_folder ? g_theme.ar : fg, r.is_folder ? g_theme.ag : fg, r.is_folder ? g_theme.ab : fg,
                    (r.is_folder ? 0.16f : 0.08f) * rf);
                g_surf.text(chip, cx, y + 12.0f, cw, 20.0f, 10.5f, 600, 1,
                    r.is_folder ? g_theme.ar : fg, r.is_folder ? g_theme.ag : fg, r.is_folder ? g_theme.ab : fg, 0.92f * rf);
            } else {
                    g_surf.text(hint, SPOT_W - 24.0f - hw, y, hw, SPOT_ROW_H - 2.0f, 11.5f, 400, 2, fg, fg, fg, sa * rf);
                }
            }
        }
    }

    g_surf.glass_rim(0, 0, (float)SPOT_W, (float)h, ui::card_radius(), g_theme.dark);
    g_surf.end();
}

static void start_close() {
    if (!g_visible || g_closing) return;
    g_closing = true;
    g_last_t = ui::now_sec();
    g_open_tr.close(g_last_t);
    SetTimer(g_hwnd, 1, g_frame_ms, nullptr);
}
static void toggle_open() {
    if (g_visible && !g_closing) { start_close(); return; }
    index_apps();
    refresh_running_flags();
    g_theme.refresh();
    g_frame_ms = ui::refresh_interval_ms();
    g_query.clear(); g_results.clear(); g_selected = 0; g_hover_admin = -1; g_has_sel = false;
    POINT pt; GetCursorPos(&pt);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    g_base_x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - SPOT_W) / 2;
    g_base_y = mi.rcWork.top + (int)((mi.rcWork.bottom - mi.rcWork.top) * 0.20f);
    ui::apply_window_style(g_hwnd, g_theme.dark, SPOT_W, SPOT_INPUT_H);
    g_surf.open(&g_eng, g_hwnd, SPOT_W, SPOT_INPUT_H);
    double now = ui::now_sec();
    g_open_tr.snap(0.0f); g_open_tr.open(now);
    g_height.snap((float)SPOT_INPUT_H);
    g_caret_x.snap(0.0f);
    g_res_fade.snap(0.0f);
    g_visible = true; g_closing = false;
    g_last_alpha = 0; g_last_win_y = g_base_y - 14; g_last_win_h = SPOT_INPUT_H;
    SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);
    SetWindowPos(g_hwnd, HWND_TOPMOST, g_base_x, g_last_win_y, SPOT_W, SPOT_INPUT_H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetForegroundWindow(g_hwnd);
    SetFocus(g_hwnd);
    g_last_t = now;
    SetTimer(g_hwnd, 1, g_frame_ms, nullptr);
}
static void kick() { g_last_t = ui::now_sec(); SetTimer(g_hwnd, 1, g_frame_ms, nullptr); }

static void tap_noop() {
    INPUT inp[2] = {};
    inp[0].type = INPUT_KEYBOARD; inp[0].ki.wVk = 0xE8;
    inp[1].type = INPUT_KEYBOARD; inp[1].ki.wVk = 0xE8; inp[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inp, sizeof(INPUT));
}
static LRESULT CALLBACK hook_proc(int code, WPARAM wp, LPARAM lp) {
    if (code >= 0 && cfg::get().mod_spotlight_enabled) {
        auto *kb = (KBDLLHOOKSTRUCT *)lp;
        if (!(kb->flags & LLKHF_INJECTED)) {
            bool down = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);
            bool up = (wp == WM_KEYUP || wp == WM_SYSKEYUP);
            if (kb->vkCode == VK_LWIN || kb->vkCode == VK_RWIN) {
                if (down) {
                    if (!g_win_down) { g_win_down = true; g_win_dirty = false; }
                } else if (up && g_win_down) {
                    g_win_down = false;
                    bool other = (GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000) || (GetAsyncKeyState(VK_SHIFT) & 0x8000);
                    if (!g_win_dirty && !other && cfg::get().spot_win_key) { tap_noop(); PostMessageW(g_hwnd, WM_USER + 42, 0, 0); }
                }
            } else if (down && g_win_down) g_win_dirty = true;
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == cfg::changed_msg()) {
        const auto &sc = cfg::get(true);
        g_theme.refresh();
        ui::apply_window_style(g_hwnd, g_theme.dark, SPOT_W, g_last_win_h > 0 ? g_last_win_h : SPOT_INPUT_H);
        if (!sc.mod_spotlight_enabled) {
            if (g_visible) { g_visible = g_closing = false; ShowWindow(g_hwnd, SW_HIDE); }
            return 0;
        }
        if (g_visible) render_frame();
        return 0;
    }
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_USER + 42: if (cfg::get().mod_spotlight_enabled) toggle_open(); return 0;
    case WM_USER + 43:
        if (g_visible && !g_closing && (uint64_t)wp == g_ev_req_gen.load()) {
            refresh_results(true);
            kick();
        }
        return 0;
    case WM_TIMER: {
        double now = ui::now_sec();
        float dt = (float)(now - g_last_t); g_last_t = now;
        g_height.target = target_h();
        g_res_fade.target = g_results.empty() ? 0.0f : 1.0f;
        g_caret_x.target = g_query.empty() ? 0.0f : g_surf.measure_display(g_query, 19.0f, 400);
        if (!g_results.empty()) {
            float tsy = (float)(SPOT_INPUT_H + 8 + g_selected * SPOT_ROW_H);
            if (!g_has_sel) { g_sel_y.snap(tsy); g_has_sel = true; } else g_sel_y.target = tsy;
        } else g_has_sel = false;
        bool m = g_open_tr.step(now);
        m |= g_height.step(dt);
        m |= g_sel_y.step(dt);
        m |= g_caret_x.step(dt);
        m |= g_res_fade.step_norm(dt);
        if (g_closing && !m && g_open_tr.progress <= 0.004f) {
            g_visible = g_closing = false;
            g_last_win_y = -99999; g_last_win_h = -1; g_last_alpha = -1;
            ShowWindow(hwnd, SW_HIDE);
            g_surf.close_rt();
            KillTimer(hwnd, 1);
            return 0;
        }
        render_frame();
        if (!m) KillTimer(hwnd, 1);
        return 0;
    }
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (!g_visible) return 0;
        if (wp == VK_ESCAPE) {
            if (!g_query.empty()) { g_query.clear(); refresh_results(); kick(); }
            else start_close();
        } else if (wp == VK_BACK) {
            if (!g_query.empty()) { g_query.pop_back(); refresh_results(); kick(); }
        } else if (wp == VK_UP && !g_results.empty()) {
            g_selected = (g_selected == 0) ? (int)g_results.size() - 1 : g_selected - 1; kick();
        } else if (wp == VK_DOWN && !g_results.empty()) {
            g_selected = (g_selected + 1) % (int)g_results.size(); kick();
        } else if (wp == VK_RETURN && !g_results.empty()) {
            bool admin = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000);
            launch_item(g_results[g_selected], admin); start_close();
        }
        return 0;
    case WM_CHAR:
        if (g_visible && wp >= 32 && wp != 127) { g_query.push_back((wchar_t)wp); refresh_results(); kick(); }
        return 0;
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        int r = row_at(y), nh = -1; bool ch = false;
        if (r >= 0) {
            if (r != g_selected) { g_selected = r; ch = true; }
            if (g_results[r].kind == ItemKind::App && g_results[r].target.rfind(L"shell:", 0) != 0 && hit_admin(x, y, r)) nh = r;
        }
        if (nh != g_hover_admin) { g_hover_admin = nh; ch = true; }
        if (ch) kick();
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        int r = row_at(y);
        if (r >= 0) {
            bool is_uwp = (g_results[r].target.rfind(L"shell:", 0) == 0);
            bool admin = !is_uwp && ((g_results[r].kind == ItemKind::App && hit_admin(x, y, r)) ||
                ((GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000)));
            launch_item(g_results[r], admin); start_close();
        }
        return 0;
    }
    case WM_RBUTTONUP: {
        int y = (short)HIWORD(lp);
        int r = row_at(y);
        if (r >= 0) {
            g_selected = r; render_frame();
            HMENU m = CreatePopupMenu();
            AppendMenuW(m, MF_STRING, 1, L"Open");
            if (g_results[r].kind == ItemKind::App && g_results[r].target.rfind(L"shell:", 0) != 0)
                AppendMenuW(m, MF_STRING, 2, L"Run as administrator");
            else if (g_results[r].kind == ItemKind::File)
                AppendMenuW(m, MF_STRING, 3, L"Open file location");
            POINT pt; GetCursorPos(&pt);
            int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
            DestroyMenu(m);
            if (cmd == 1) { launch_item(g_results[r], false); start_close(); }
            else if (cmd == 2) { launch_item(g_results[r], true); start_close(); }
            else if (cmd == 3) {
                std::wstring arg = L"/select,\"" + g_results[r].target + L"\"";
                ShellExecuteW(nullptr, nullptr, L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
                start_close();
            }
        }
        return 0;
    }
    case WM_ACTIVATE: if (LOWORD(wp) == WA_INACTIVE && g_visible && !g_closing) start_close(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int run_spotlight_module(HINSTANCE hi) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_theme.refresh();
    g_eng.init();

    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"CppSpotlightWnd";
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED,
        L"CppSpotlightWnd", L"Spotlight", WS_POPUP, -32000, -32000, SPOT_W, SPOT_INPUT_H, nullptr, nullptr, hi, nullptr);
    ui::dark_frame(g_hwnd, g_theme.dark);
    ui::round_corners(g_hwnd, true);
    ui::disable_dwm_transitions(g_hwnd);
    ui::apply_acrylic(g_hwnd, g_theme.dark, 0);
    SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);

    g_open_tr.open_dur = 0.16;
    g_open_tr.close_dur = 0.12;
    g_ev_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::thread tev(ev_worker);
    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, hook_proc, hi, 0);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    g_ev_stop.store(true);
    if (g_ev_wake) SetEvent(g_ev_wake);
    tev.join();
    if (g_ev_wake) CloseHandle(g_ev_wake);
    if (g_hook) UnhookWindowsHookEx(g_hook);
    CoUninitialize();
    return 0;
}
