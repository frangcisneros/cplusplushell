#include "../common/d2d.hpp"
#include "../common/modules.hpp"
#include <winhttp.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <array>
#include <sstream>
#include <ctime>
#include <cwctype>

namespace {

// ---------- Dynamic winsqlite3.dll loader (zero bundled SQLite) ----------
struct sqlite3;
struct sqlite3_stmt;
namespace sql {
    static constexpr int OK = 0;
    static constexpr int ROW = 100;
    static constexpr int OPEN_READONLY = 0x00000001;
    static constexpr int OPEN_READWRITE = 0x00000002;
    static constexpr int OPEN_CREATE = 0x00000004;
    static constexpr int OPEN_NOMUTEX = 0x00008000;
    using dtor_fn = void(*)(void*);
    static inline dtor_fn TRANSIENT = reinterpret_cast<dtor_fn>(-1);

    struct Api {
        HMODULE mod = nullptr;
        int (*open_v2)(const char*, sqlite3**, int, const char*) = nullptr;
        int (*close)(sqlite3*) = nullptr;
        int (*busy_timeout)(sqlite3*, int) = nullptr;
        int (*exec)(sqlite3*, const char*, int(*)(void*,int,char**,char**), void*, char**) = nullptr;
        int (*prepare_v2)(sqlite3*, const char*, int, sqlite3_stmt**, const char**) = nullptr;
        int (*step)(sqlite3_stmt*) = nullptr;
        int (*finalize)(sqlite3_stmt*) = nullptr;
        int (*bind_text)(sqlite3_stmt*, int, const char*, int, dtor_fn) = nullptr;
        int (*bind_double)(sqlite3_stmt*, int, double) = nullptr;
        int (*bind_int64)(sqlite3_stmt*, int, int64_t) = nullptr;
        const unsigned char* (*column_text)(sqlite3_stmt*, int) = nullptr;
        double (*column_double)(sqlite3_stmt*, int) = nullptr;
        int64_t (*column_int64)(sqlite3_stmt*, int) = nullptr;

        bool init() {
            if (mod) return open_v2 != nullptr;
            mod = LoadLibraryW(L"winsqlite3.dll");
            if (!mod) return false;
            auto load = [&](auto &fn, const char *name) {
                fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(mod, name));
            };
            load(open_v2, "sqlite3_open_v2");
            load(close, "sqlite3_close");
            load(busy_timeout, "sqlite3_busy_timeout");
            load(exec, "sqlite3_exec");
            load(prepare_v2, "sqlite3_prepare_v2");
            load(step, "sqlite3_step");
            load(finalize, "sqlite3_finalize");
            load(bind_text, "sqlite3_bind_text");
            load(bind_double, "sqlite3_bind_double");
            load(bind_int64, "sqlite3_bind_int64");
            load(column_text, "sqlite3_column_text");
            load(column_double, "sqlite3_column_double");
            load(column_int64, "sqlite3_column_int64");
            return open_v2 && close && exec && prepare_v2 && step && finalize;
        }
    };
    static Api api;
}

// ---------- UTF-8 / Time helpers ----------
static std::string to_utf8(const std::wstring &w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring to_wide(const std::string &s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
static std::wstring env_var(const wchar_t *name) {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH * 2);
    return n > 0 ? std::wstring(buf, n) : std::wstring{};
}
static void ensure_dir_recursive(const std::wstring &dir) {
    size_t pos = 0;
    while ((pos = dir.find_first_of(L"\\/", pos + 1)) != std::wstring::npos) {
        std::wstring sub = dir.substr(0, pos);
        if (sub.size() > 2) CreateDirectoryW(sub.c_str(), nullptr);
    }
    CreateDirectoryW(dir.c_str(), nullptr);
}
static int64_t now_unix() {
    FILETIME ft{}; GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui; ui.LowPart = ft.dwLowDateTime; ui.HighPart = ft.dwHighDateTime;
    return (int64_t)(ui.QuadPart / 10000000ULL - 11644473600ULL);
}
static double now_unix_f() {
    FILETIME ft{}; GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui; ui.LowPart = ft.dwLowDateTime; ui.HighPart = ft.dwHighDateTime;
    return (double)ui.QuadPart / 10000000.0 - 11644473600.0;
}
static bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }
static int days_in_month(int y, int m) {
    static constexpr int d[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    if (m == 2 && is_leap(y)) return 29;
    return (m >= 1 && m <= 12) ? d[m - 1] : 30;
}
// Convert civil UTC date/time to Unix epoch (Howard Hinnant's exact formula).
static int64_t civil_to_unix(int y, int m, int d, int hh, int mm, int ss) {
    int yr = y - (m <= 2 ? 1 : 0);
    int era = (yr >= 0 ? yr : yr - 399) / 400;
    int yoe = yr - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = (int64_t)era * 146097 + doe - 719468;
    return days * 86400LL + hh * 3600LL + mm * 60LL + ss;
}
// Parse RFC3339 / ISO8601 UTC or +/-HH:MM timestamp to Unix seconds.
static int64_t parse_iso_utc(const std::string &s) {
    int y = 0, mo = 0, d = 0, hh = 0, mm = 0, ss = 0;
    if (sscanf_s(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &hh, &mm, &ss) < 5) return 0;
    if (y < 1971 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    int64_t ts = civil_to_unix(y, mo, d, hh, mm, ss);
    // Check optional timezone offset after time portion (skip fractional seconds)
    size_t tp = s.find('T');
    if (tp != std::string::npos) {
        size_t zp = s.find_first_of("Z+-", tp + 8);
        if (zp != std::string::npos && (s[zp] == '+' || s[zp] == '-')) {
            int sign = (s[zp] == '+') ? 1 : -1;
            int oh = 0, om = 0;
            if (sscanf_s(s.c_str() + zp + 1, "%2d:%2d", &oh, &om) >= 1)
                ts -= sign * (oh * 3600LL + om * 60LL);
        }
    }
    return ts > 86400 ? ts : 0;
}
static std::string fmt_iso_utc(int64_t ts) {
    if (ts <= 0) return {};
    time_t tt = (time_t)ts;
    struct tm tmv{};
    gmtime_s(&tmv, &tt);
    char b[32];
    sprintf_s(b, "%04d-%02d-%02dT%02d:%02d:%02dZ", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    return b;
}
static struct tm to_local_tm(int64_t ts) {
    time_t tt = (time_t)ts;
    struct tm tmv{};
    localtime_s(&tmv, &tt);
    return tmv;
}
static const wchar_t *kMonthsEs[12] = { L"ene",L"feb",L"mar",L"abr",L"may",L"jun",L"jul",L"ago",L"sep",L"oct",L"nov",L"dic" };
static const wchar_t *kMonthsTick[12] = { L"ENE",L"FEB",L"MAR",L"ABR",L"MAY",L"JUN",L"JUL",L"AGO",L"SEP",L"OCT",L"NOV",L"DIC" };

static std::wstring fmt_long_date(int64_t ts) {
    if (ts <= 0) return L"\u2014";
    auto l = to_local_tm(ts);
    wchar_t b[48];
    swprintf_s(b, L"%d %s %d", l.tm_mday, kMonthsEs[l.tm_mon % 12], l.tm_year + 1900);
    return b;
}
static std::wstring fmt_tick(double ts) {
    if (ts <= 0) return L"\u2014";
    auto l = to_local_tm((int64_t)ts);
    wchar_t b[24];
    swprintf_s(b, L"%d %s", l.tm_mday, kMonthsTick[l.tm_mon % 12]);
    return b;
}
static std::wstring fmt_when(int64_t ts) {
    if (ts <= 0) return L"\u2014";
    auto l = to_local_tm(ts);
    wchar_t b[32];
    swprintf_s(b, L"%02d/%02d %02d:%02d", l.tm_mday, l.tm_mon + 1, l.tm_hour, l.tm_min);
    return b;
}
static std::wstring fmt_until(int64_t ts) {
    if (ts <= 0) return L"\u2014";
    int64_t left = ts - now_unix();
    if (left <= 0) return L"ahora";
    int64_t m = left / 60;
    wchar_t b[32];
    if (m >= 1440) swprintf_s(b, L"%lldd %lldh", m / 1440, (m % 1440) / 60);
    else if (m >= 60) swprintf_s(b, L"%lldh %lldm", m / 60, m % 60);
    else swprintf_s(b, L"%lldm", m);
    return b;
}
static std::wstring fmt_ago(int64_t ts) {
    if (ts <= 0) return L"sin datos";
    int64_t s = std::max<int64_t>(0, now_unix() - ts);
    if (s < 60) return L"reci\u00e9n";
    wchar_t b[32];
    if (s < 3600) { swprintf_s(b, L"hace %lld min", s / 60); return b; }
    swprintf_s(b, L"hace %lld h", s / 3600);
    return b;
}

// ---------- Tiny JSON helpers ----------
static bool json_str_at(const std::string &j, size_t start, size_t end, const char *key, std::string &out) {
    std::string pat = std::string("\"") + key + "\"";
    size_t p = j.find(pat, start);
    if (p == std::string::npos || p >= end) return false;
    p = j.find(':', p + pat.size());
    if (p == std::string::npos || p >= end) return false;
    while (++p < end && (j[p] == ' ' || j[p] == '\t' || j[p] == '\r' || j[p] == '\n'));
    if (p >= end || j[p] != '"') return false;
    ++p;
    out.clear();
    while (p < end) {
        char c = j[p++];
        if (c == '"') return true;
        if (c == '\\' && p < end) {
            char e = j[p++];
            if (e == 'n') out.push_back('\n');
            else if (e == 'r') out.push_back('\r');
            else if (e == 't') out.push_back('\t');
            else out.push_back(e);
        } else out.push_back(c);
    }
    return false;
}
static bool json_num_at(const std::string &j, size_t start, size_t end, const char *key, double &out) {
    std::string pat = std::string("\"") + key + "\"";
    size_t p = j.find(pat, start);
    if (p == std::string::npos || p >= end) return false;
    p = j.find(':', p + pat.size());
    if (p == std::string::npos || p >= end) return false;
    while (++p < end && (j[p] == ' ' || j[p] == '\t'));
    if (p >= end || (!isdigit((unsigned char)j[p]) && j[p] != '-' && j[p] != '.')) return false;
    out = strtod(j.c_str() + p, nullptr);
    return isfinite(out);
}
static bool json_find_obj(const std::string &j, size_t start, size_t end, const char *key, size_t &os, size_t &oe) {
    std::string pat = std::string("\"") + key + "\"";
    size_t p = j.find(pat, start);
    if (p == std::string::npos || p >= end) return false;
    p = j.find('{', p + pat.size());
    if (p == std::string::npos || p >= end) return false;
    int depth = 0; bool in_s = false;
    for (size_t i = p; i < end; ++i) {
        char c = j[i];
        if (in_s) { if (c == '\\') ++i; else if (c == '"') in_s = false; }
        else {
            if (c == '"') in_s = true;
            else if (c == '{') ++depth;
            else if (c == '}' && --depth == 0) { os = p; oe = i + 1; return true; }
        }
    }
    return false;
}

// ---------- Catalog & state ----------
enum class Src { Oc, Agy };
struct Meta {
    const char *id;
    Src src;
    const wchar_t *name;
    const char *hist_provider;
    const char *hist_group;
    const char *hist_window;
    int64_t len_s;
};
static constexpr Meta kCatalog[7] = {
    { "oc-5h",    Src::Oc,  L"5 horas",              "opencode",    "OpenCode Go",           "5 horas",   5 * 3600 },
    { "oc-week",  Src::Oc,  L"semanal",              "opencode",    "OpenCode Go",           "semanal",   7 * 86400 },
    { "oc-month", Src::Oc,  L"mensual",              "opencode",    "OpenCode Go",           "mensual",   30 * 86400 },
    { "ag-gew",   Src::Agy, L"gemini \u00b7 semanal","antigravity", "Gemini Models",         "Weekly",    7 * 86400 },
    { "ag-ge5",   Src::Agy, L"gemini \u00b7 5 h",    "antigravity", "Gemini Models",         "Five Hour", 5 * 3600 },
    { "ag-cw",    Src::Agy, L"claude & gpt \u00b7 sem","antigravity","Claude and GPT models","Weekly",    7 * 86400 },
    { "ag-c5",    Src::Agy, L"claude & gpt \u00b7 5 h","antigravity","Claude and GPT models","Five Hour", 5 * 3600 },
};
static constexpr int kCatCount = 7;

static int find_cat(const std::string &id) {
    for (int i = 0; i < kCatCount; ++i) if (id == kCatalog[i].id) return i;
    return -1;
}
static const wchar_t *src_name(Src s) { return s == Src::Oc ? L"OpenCode Go" : L"Antigravity"; }

struct QuotaVal {
    bool valid = false;
    int pct = 0; // remaining 0..100
    int64_t reset = 0;
};
struct ChartData {
    float used = 0.0f, predicted = 0.0f, daily = 0.0f;
    double start = 0.0, end = 0.0, now = 0.0;
    std::vector<std::pair<double, float>> pts;
    double runout_at = 0.0;
    bool has_runout = false;
    std::wstring error;
};
struct AlertInfo { std::wstring title, body; };

static std::mutex g_mtx;
static std::string g_slots[2] = { "oc-month", "ag-gew" };
static QuotaVal g_vals[kCatCount]{};
static bool g_had_used[kCatCount]{};
static float g_prev_used[kCatCount]{};
static int64_t g_updated_at = 0;
static std::wstring g_error;
static int g_pending_refresh = 0;
static ULONGLONG g_refresh_start_ms = 0;
static std::vector<AlertInfo> g_alert_queue;

static HANDLE g_wake_oc = nullptr, g_wake_ag = nullptr;
static std::atomic<bool> g_stop{false};
static std::atomic<uint64_t> g_refresh_gen{1};
static HWND g_hwnd = nullptr, g_hover_hwnd = nullptr;

// ---------- Config & history ----------
static std::wstring config_dir() {
    auto ad = env_var(L"APPDATA");
    std::wstring d = ad + L"\\cuotas-ia-bar";
    ensure_dir_recursive(d);
    return d;
}
static std::wstring config_path() { return config_dir() + L"\\config.json"; }
static std::wstring history_path() {
    auto home = env_var(L"USERPROFILE");
    std::wstring d = home + L"\\.local\\state\\cuotas-ia";
    ensure_dir_recursive(d);
    return d + L"\\history.db";
}
static void load_config() {
    HANDLE hf = CreateFileW(config_path().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return;
    DWORD sz = GetFileSize(hf, nullptr);
    if (sz > 0 && sz < 16 * 1024) {
        std::string txt(sz, '\0'); DWORD rd = 0;
        ReadFile(hf, txt.data(), sz, &rd, nullptr);
        auto lb = txt.find('['), rb = txt.find(']', lb == std::string::npos ? 0 : lb);
        if (lb != std::string::npos && rb != std::string::npos) {
            int idx = 0; size_t p = lb;
            while (idx < 2 && (p = txt.find('"', p)) != std::string::npos && p < rb) {
                auto q = txt.find('"', p + 1);
                if (q == std::string::npos || q > rb) break;
                std::string id = txt.substr(p + 1, q - p - 1);
                if (find_cat(id) >= 0) g_slots[idx++] = id;
                p = q + 1;
            }
        }
    }
    CloseHandle(hf);
}
static void save_config() {
    std::string j;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        j = "{\n  \"slots\": [\n    \"" + g_slots[0] + "\",\n    \"" + g_slots[1] + "\"\n  ]\n}\n";
    }
    HANDLE hf = CreateFileW(config_path().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD wr = 0; WriteFile(hf, j.data(), (DWORD)j.size(), &wr, nullptr);
        CloseHandle(hf);
    }
}
static void record_sample(int ci, int pct, int64_t reset) {
    if (!sql::api.init()) return;
    const auto &m = kCatalog[ci];
    sqlite3 *db = nullptr;
    std::string path = to_utf8(history_path());
    if (sql::api.open_v2(path.c_str(), &db, sql::OPEN_READWRITE | sql::OPEN_CREATE | sql::OPEN_NOMUTEX, nullptr) != sql::OK || !db) return;
    if (sql::api.busy_timeout) sql::api.busy_timeout(db, 3000);
    sql::api.exec(db, "CREATE TABLE IF NOT EXISTS samples (provider TEXT, grp TEXT, window TEXT, ts REAL, remaining INTEGER, resets_at TEXT, PRIMARY KEY(provider, grp, window, ts))", nullptr, nullptr, nullptr);
    sqlite3_stmt *st = nullptr;
    if (sql::api.prepare_v2(db, "INSERT OR REPLACE INTO samples(provider, grp, window, ts, remaining, resets_at) VALUES (?1, ?2, ?3, ?4, ?5, ?6)", -1, &st, nullptr) == sql::OK && st) {
        std::string rs = fmt_iso_utc(reset);
        sql::api.bind_text(st, 1, m.hist_provider, -1, sql::TRANSIENT);
        sql::api.bind_text(st, 2, m.hist_group, -1, sql::TRANSIENT);
        sql::api.bind_text(st, 3, m.hist_window, -1, sql::TRANSIENT);
        sql::api.bind_double(st, 4, now_unix_f());
        sql::api.bind_int64(st, 5, (int64_t)pct);
        sql::api.bind_text(st, 6, rs.c_str(), -1, sql::TRANSIENT);
        sql::api.step(st);
        sql::api.finalize(st);
    }
    sql::api.close(db);
}
static int64_t period_start(const char *window, int64_t end_ts) {
    std::string w = window;
    for (auto &c : w) c = (char)tolower((unsigned char)c);
    if (w.find("five hour") != std::string::npos || w.find("5 hora") != std::string::npos || w.find("5 hour") != std::string::npos)
        return end_ts - 5 * 3600LL;
    if (w.find("week") != std::string::npos || w.find("semanal") != std::string::npos)
        return end_ts - 7 * 86400LL;
    if (w.find("month") != std::string::npos || w.find("mensual") != std::string::npos) {
        time_t tt = (time_t)end_ts; struct tm d{}; gmtime_s(&d, &tt);
        int yr = d.tm_year + 1900, mo = d.tm_mon + 1;
        if (mo == 1) { --yr; mo = 12; } else --mo;
        int day = std::min(d.tm_mday, days_in_month(yr, mo));
        return civil_to_unix(yr, mo, day, d.tm_hour, d.tm_min, d.tm_sec);
    }
    return 0;
}
// Elapsed time fraction (0..1) from fursonek/smooth Window::gone()
static float window_gone_frac(int ci, int64_t reset) {
    if (reset <= 0) return -1.0f;
    int64_t start = period_start(kCatalog[ci].hist_window, reset);
    int64_t now = now_unix();
    if (start <= 0 || reset <= start) return -1.0f;
    int64_t left = reset - now;
    int64_t len = reset - start;
    if (left <= 0 || left > len) return -1.0f;
    return std::clamp(1.0f - (float)left / (float)len, 0.0f, 1.0f);
}
static ChartData build_chart(int ci, const QuotaVal &val) {
    ChartData c;
    double now = now_unix_f();
    c.now = now;
    c.used = std::max(0.0f, 100.0f - (float)val.pct);
    c.predicted = c.used;
    if (val.reset <= 0) {
        c.start = c.end = now;
        c.error = L"Sin fecha de reinicio";
        return c;
    }
    int64_t start_ts = period_start(kCatalog[ci].hist_window, val.reset);
    if (start_ts <= 0) {
        c.start = now; c.end = (double)val.reset;
        c.error = L"Sin fecha de reinicio";
        return c;
    }
    if ((double)start_ts > now) start_ts = (int64_t)now - (val.reset - start_ts);
    double start_f = (double)start_ts, end_f = (double)val.reset;
    c.start = start_f; c.end = end_f;

    if (sql::api.init()) {
        sqlite3 *db = nullptr;
        std::string path = to_utf8(history_path());
        if (sql::api.open_v2(path.c_str(), &db, sql::OPEN_READONLY | sql::OPEN_NOMUTEX, nullptr) == sql::OK && db) {
            if (sql::api.busy_timeout) sql::api.busy_timeout(db, 2000);
            sqlite3_stmt *st = nullptr;
            if (sql::api.prepare_v2(db, "SELECT ts, remaining FROM samples WHERE provider=?1 AND grp=?2 AND window=?3 AND ts>=?4 AND ts<=?5 ORDER BY ts", -1, &st, nullptr) == sql::OK && st) {
                const auto &m = kCatalog[ci];
                sql::api.bind_text(st, 1, m.hist_provider, -1, sql::TRANSIENT);
                sql::api.bind_text(st, 2, m.hist_group, -1, sql::TRANSIENT);
                sql::api.bind_text(st, 3, m.hist_window, -1, sql::TRANSIENT);
                sql::api.bind_double(st, 4, start_f - 5.0);
                sql::api.bind_double(st, 5, now + 5.0);
                while (sql::api.step(st) == sql::ROW) {
                    double ts = sql::api.column_double(st, 0);
                    int64_t rem = sql::api.column_int64(st, 1);
                    if (ts >= start_f - 1.0 && ts <= now + 1.0)
                        c.pts.push_back({ ts, std::clamp(100.0f - (float)rem, 0.0f, 150.0f) });
                }
                sql::api.finalize(st);
            }
            sql::api.close(db);
        }
    }
    if (c.pts.empty() || c.pts.front().first > start_f + std::max(60.0, 0.005 * (end_f - start_f)))
        c.pts.insert(c.pts.begin(), { start_f, 0.0f });
    if (c.pts.empty() || c.pts.back().first < now - 1.0)
        c.pts.push_back({ now, c.used });
    if (c.pts.size() > 360) {
        std::vector<std::pair<double, float>> s;
        double step = (double)c.pts.size() / 360.0;
        for (int i = 0; i < 360; ++i) s.push_back(c.pts[(size_t)(i * step)]);
        s.push_back(c.pts.back());
        c.pts = std::move(s);
    }

    double elapsed_s = std::max(0.0, now - start_f);
    double total_s = std::max(1.0, end_f - start_f);
    double elapsed_d = elapsed_s / 86400.0;
    double total_d = total_s / 86400.0;
    // Ignore the first 5% of a window for burn-rate projection (smooth's Window::runs_out guard).
    bool enough_time = elapsed_s > total_s / 20.0 && c.used > 1.0f;
    if (elapsed_d >= total_d) { c.daily = (float)(c.used / total_d); c.predicted = c.used; }
    else if (elapsed_d > 0.001) { double d = c.used / elapsed_d; c.daily = (float)d; c.predicted = enough_time ? (float)(d * total_d) : c.used; }
    if (c.used >= 100.0f) { c.has_runout = true; c.runout_at = now; }
    else if (enough_time && c.predicted > 100.0f && c.daily > 0.0f) {
        double days_left = (100.0 - c.used) / c.daily;
        c.has_runout = true;
        c.runout_at = std::min(end_f, now + days_left * 86400.0);
    }
    return c;
}

// ---------- Data fetchers ----------
struct FetchRow { int ci; int pct; int64_t reset; };

static std::string read_opencode_token(std::wstring &err_out) {
    if (!sql::api.init()) { err_out = L"falta winsqlite3.dll"; return {}; }
    std::string dbp = to_utf8(env_var(L"USERPROFILE") + L"\\.local\\share\\opencode\\opencode.db");
    sqlite3 *db = nullptr;
    if (sql::api.open_v2(dbp.c_str(), &db, sql::OPEN_READONLY | sql::OPEN_NOMUTEX, nullptr) != sql::OK || !db) {
        err_out = L"no se pudo abrir opencode.db"; return {};
    }
    std::string raw;
    sqlite3_stmt *st = nullptr;
    if (sql::api.prepare_v2(db, "SELECT value FROM credential WHERE integration_id = 'opencode' AND active = 1 ORDER BY time_updated DESC LIMIT 1", -1, &st, nullptr) == sql::OK && st) {
        if (sql::api.step(st) == sql::ROW) {
            if (auto *txt = sql::api.column_text(st, 0)) raw = reinterpret_cast<const char *>(txt);
        }
        sql::api.finalize(st);
    }
    sql::api.close(db);
    if (raw.empty()) { err_out = L"sin credencial de OpenCode"; return {}; }
    std::string tok;
    if (!json_str_at(raw, 0, raw.size(), "access", tok) && !json_str_at(raw, 0, raw.size(), "key", tok)) {
        err_out = L"credencial sin token"; return {};
    }
    return tok;
}

static bool fetch_opencode(std::vector<FetchRow> &out, std::wstring &err_out) {
    out.clear();
    std::string tok = read_opencode_token(err_out);
    if (tok.empty()) return false;

    std::string body;
    DWORD status = 0;
    HINTERNET hs = WinHttpOpen(L"cuotas-ia/0.3", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!hs) { err_out = L"WinHttpOpen fall\u00f3"; return false; }
    WinHttpSetTimeouts(hs, 5000, 5000, 6000, 8000);
    HINTERNET hc = WinHttpConnect(hs, L"opencode.ai", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (hc) {
        HINTERNET hr = WinHttpOpenRequest(hc, L"GET", L"/zen/go/v1/usage", nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE);
        if (hr) {
            std::wstring hdr = L"Authorization: Bearer " + to_wide(tok) + L"\r\nAccept: application/json\r\n";
            if (WinHttpSendRequest(hr, hdr.c_str(), (DWORD)hdr.size(), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(hr, nullptr)) {
                DWORD sz = sizeof(status);
                WinHttpQueryHeaders(hr, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sz, nullptr);
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hr, &avail) && avail > 0 && body.size() < 256 * 1024) {
                    size_t off = body.size(); body.resize(off + avail);
                    DWORD rd = 0;
                    if (WinHttpReadData(hr, body.data() + off, avail, &rd)) body.resize(off + rd);
                    else { body.resize(off); break; }
                }
            }
            WinHttpCloseHandle(hr);
        }
        WinHttpCloseHandle(hc);
    }
    WinHttpCloseHandle(hs);

    if (status == 401 || status == 403) { err_out = L"OpenCode Go rechaz\u00f3 la credencial"; return false; }
    if (status != 200 || body.empty()) { err_out = L"OpenCode Go sin respuesta"; return false; }

    size_t us = 0, ue = 0;
    if (!json_find_obj(body, 0, body.size(), "usage", us, ue)) { err_out = L"respuesta sin usage"; return false; }
    struct Map { const char *k; int ci; };
    static constexpr Map kMaps[3] = { { "rolling", 0 }, { "weekly", 1 }, { "monthly", 2 } };
    for (auto &mp : kMaps) {
        size_t os = 0, oe = 0;
        if (!json_find_obj(body, us, ue, mp.k, os, oe)) continue;
        double pct_used = 0.0;
        if (!json_num_at(body, os, oe, "percent", pct_used)) continue;
        std::string rst;
        int64_t rts = json_str_at(body, os, oe, "resetsAt", rst) ? parse_iso_utc(rst) : 0;
        int rem = (int)lround(100.0 - std::clamp(pct_used, 0.0, 100.0));
        out.push_back({ mp.ci, std::clamp(rem, 0, 100), rts });
    }
    if (out.empty()) { err_out = L"OpenCode Go sin ventanas"; return false; }
    return true;
}

static bool fetch_antigravity(std::vector<FetchRow> &out, std::wstring &err_out) {
    out.clear();
    std::wstring exe = env_var(L"LOCALAPPDATA") + L"\\agy\\bin\\agy.exe";
    SetEnvironmentVariableW(L"AGY_CLI_DISABLE_AUTO_UPDATE", L"true");

    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) { err_out = L"pipe fall\u00f3"; return false; }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe + L"\" --print \"/quota\"";
    BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); err_out = L"no se pudo correr agy.exe"; return false; }

    std::string text;
    char buf[2048];
    DWORD n = 0;
    while (ReadFile(rd, buf, sizeof(buf), &n, nullptr) && n > 0 && text.size() < 64 * 1024) text.append(buf, n);
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    if (code != 0) { err_out = L"agy.exe devolvi\u00f3 error"; return false; }

    std::stringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> f;
        size_t s = 0;
        while (s <= line.size()) {
            size_t t = line.find('\t', s);
            if (t == std::string::npos) { f.push_back(line.substr(s)); break; }
            f.push_back(line.substr(s, t - s));
            s = t + 1;
        }
        if (f.size() != 4) continue;
        auto trim = [](std::string x) {
            while (!x.empty() && isspace((unsigned char)x.front())) x.erase(x.begin());
            while (!x.empty() && isspace((unsigned char)x.back())) x.pop_back();
            return x;
        };
        std::string g = trim(f[0]), w = trim(f[1]), p = trim(f[2]), r = trim(f[3]);
        bool weekly = (w.rfind("Weekly", 0) == 0);
        int ci = -1;
        if (g == "Gemini Models") ci = weekly ? 3 : 4;
        else if (g == "Claude and GPT models") ci = weekly ? 5 : 6;
        if (ci < 0) continue;
        if (!p.empty() && p.back() == '%') p.pop_back();
        int pct = std::clamp(atoi(p.c_str()), 0, 100);
        out.push_back({ ci, pct, parse_iso_utc(r) });
    }
    if (out.empty()) { err_out = L"agy sin filas v\u00e1lidas"; return false; }
    return true;
}

// Apply fetch result + smooth's one-shot turn() threshold alerts (>=90% used / reset fresh!)
static void apply_rows(bool ok, const std::vector<FetchRow> &rows, const std::wstring &err) {
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        if (ok) {
            for (auto &r : rows) {
                float used = 100.0f - (float)r.pct;
                if (g_had_used[r.ci]) {
                    float was = g_prev_used[r.ci];
                    bool is_sel = (g_slots[0] == kCatalog[r.ci].id || g_slots[1] == kCatalog[r.ci].id);
                    if (is_sel && cfg::get().cuotas_alerts) {
                        float ap = (float)std::clamp(cfg::get().cuotas_alert_pct, 50, 99);
                        if (was < ap && used >= ap) {
                            g_alert_queue.push_back({
                                std::wstring(src_name(kCatalog[r.ci].src)) + L" \u00b7 casi agotado",
                                std::wstring(kCatalog[r.ci].name) + L": " + std::to_wstring(r.pct) + L"% restante"
                            });
                        } else if (was >= ap && used < was * 0.5f) {
                            g_alert_queue.push_back({
                                std::wstring(src_name(kCatalog[r.ci].src)) + L" \u00b7 renovado",
                                std::wstring(kCatalog[r.ci].name) + L": " + std::to_wstring(r.pct) + L"% disponible"
                            });
                        }
                    }
                }
                g_had_used[r.ci] = true;
                g_prev_used[r.ci] = used;
                g_vals[r.ci] = { true, r.pct, r.reset };
            }
            g_error.clear();
            g_updated_at = now_unix();
        } else {
            g_error = err;
        }
        g_pending_refresh = std::max(0, g_pending_refresh - 1);
    }
    if (ok) {
        for (auto &r : rows) record_sample(r.ci, r.pct, r.reset);
    }
    if (g_hwnd) PostMessageW(g_hwnd, WM_APP + 2, 0, 0);
}

static bool uses_agy() {
    std::lock_guard<std::mutex> lk(g_mtx);
    return g_slots[0].rfind("ag-", 0) == 0 || g_slots[1].rfind("ag-", 0) == 0;
}

static void oc_worker() {
    uint64_t seen = 0;
    ULONGLONG last = 0;
    while (!g_stop.load()) {
        uint64_t gen = g_refresh_gen.load();
        ULONGLONG now = GetTickCount64();
        if (gen != seen || last == 0 || now - last >= (ULONGLONG)std::clamp(cfg::get().cuotas_refresh_sec, 30, 600) * 1000ULL) {
            seen = gen; last = now;
            std::vector<FetchRow> rows; std::wstring err;
            bool ok = fetch_opencode(rows, err);
            apply_rows(ok, rows, err);
        }
        if (g_wake_oc) WaitForSingleObject(g_wake_oc, 5000);
        else Sleep(1000);
    }
}
static void ag_worker() {
    uint64_t seen = 0;
    ULONGLONG last = 0;
    while (!g_stop.load()) {
        uint64_t gen = g_refresh_gen.load();
        if (uses_agy()) {
            ULONGLONG now = GetTickCount64();
            if (gen != seen || last == 0 || now - last >= 600000) {
                seen = gen; last = now;
                std::vector<FetchRow> rows; std::wstring err;
                bool ok = fetch_antigravity(rows, err);
                apply_rows(ok, rows, err);
            }
        } else {
            seen = gen;
        }
        if (g_wake_ag) WaitForSingleObject(g_wake_ag, 5000);
        else Sleep(1000);
    }
}

// ---------- Supersampled tray ring icons ----------
static HICON make_ring_icon(Src src, int pct) {
    int size = std::max(16, GetSystemMetrics(SM_CXSMICON));
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size;
    bmi.bmiHeader.biHeight = -size;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HDC sc = GetDC(nullptr);
    HBITMAP hbm = CreateDIBSection(sc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, sc);
    if (!hbm || !bits) return nullptr;

    static constexpr float kGoogle[4][3] = {
        { 0x42/255.f, 0x85/255.f, 0xF4/255.f },
        { 0xEA/255.f, 0x43/255.f, 0x35/255.f },
        { 0xFB/255.f, 0xBC/255.f, 0x05/255.f },
        { 0x34/255.f, 0xA8/255.f, 0x53/255.f }
    };
    float s = (float)size, c = s * 0.5f;
    float r_out = s * 0.5f - 0.5f;
    float stroke = std::max(2.0f, s * 0.14f);
    float r_mid = r_out - stroke * 0.5f;
    float filled = (float)pct * 3.6f;
    uint8_t *px = reinterpret_cast<uint8_t *>(bits);

    constexpr int SS = 8;
    constexpr float N = (float)(SS * SS);
    constexpr float kRadToDeg = 57.2957795f;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float ar = 0, ag = 0, ab = 0, cov = 0;
            for (int sy = 0; sy < SS; ++sy) {
                for (int sx = 0; sx < SS; ++sx) {
                    float dx = (x + (sx + 0.5f) / SS) - c;
                    float dy = (y + (sy + 0.5f) / SS) - c;
                    float dist = sqrtf(dx * dx + dy * dy);
                    if (fabsf(dist - r_mid) > stroke * 0.5f) continue;
                    float ang = fmodf(atan2f(dy, dx) * kRadToDeg + 90.0f + 360.0f, 360.0f);
                    bool on = ang < filled;
                    float cr, cg, cb, ca;
                    if (src == Src::Oc) {
                        cr = on ? 1.0f : 0.52f; cg = on ? 1.0f : 0.52f; cb = on ? 1.0f : 0.55f;
                        ca = on ? 1.0f : 0.55f;
                    } else {
                        int q = ((int)(ang / 90.0f)) % 4;
                        cr = kGoogle[q][0]; cg = kGoogle[q][1]; cb = kGoogle[q][2];
                        ca = on ? 1.0f : 0.35f;
                    }
                    ar += cr * ca; ag += cg * ca; ab += cb * ca; cov += ca;
                }
            }
            size_t off = (size_t)(y * size + x) * 4;
            auto to_u8 = [](float v) { return (uint8_t)std::clamp((int)lroundf(v * 255.0f), 0, 255); };
            float r = cov > 0.0f ? ar / cov : 0.0f;
            float g = cov > 0.0f ? ag / cov : 0.0f;
            float b = cov > 0.0f ? ab / cov : 0.0f;
            px[off + 0] = to_u8(b); px[off + 1] = to_u8(g); px[off + 2] = to_u8(r); px[off + 3] = to_u8(cov / N);
        }
    }
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{ TRUE, 0, 0, mask, hbm };
    HICON hi = CreateIconIndirect(&ii);
    DeleteObject(hbm); DeleteObject(mask);
    return hi;
}

static HICON make_percent_icon(Src src, int pct) {
    int size = std::max(16, GetSystemMetrics(SM_CXSMICON));
    HDC sc = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(sc);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size;
    bmi.bmiHeader.biHeight = -size;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP hbm = CreateDIBSection(sc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, sc);
    if (!hbm || !bits) { if (dc) DeleteDC(dc); return nullptr; }
    HGDIOBJ old = SelectObject(dc, hbm);
    HFONT hf = CreateFontW(-(int)lroundf(size * 0.62f), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Text");
    HGDIOBJ oldf = SelectObject(dc, hf);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, src == Src::Oc ? RGB(255, 255, 255) : RGB(100, 180, 255));
    wchar_t buf[8]; swprintf_s(buf, L"%d", std::clamp(pct, 0, 99));
    RECT rc = { 0, 0, size, size };
    DrawTextW(dc, buf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldf); DeleteObject(hf);
    SelectObject(dc, old); DeleteDC(dc);
    // Ensure crisp alpha on drawn pixels
    uint8_t *px = reinterpret_cast<uint8_t *>(bits);
    for (int i = 0; i < size * size; ++i) {
        uint8_t b = px[i * 4 + 0], g = px[i * 4 + 1], r = px[i * 4 + 2];
        uint8_t lum = std::max({ r, g, b });
        if (lum > 10) px[i * 4 + 3] = 255;
    }
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{ TRUE, 0, 0, mask, hbm };
    HICON hi = CreateIconIndirect(&ii);
    DeleteObject(hbm); DeleteObject(mask);
    return hi;
}

static void tray_update(bool show_alerts = true) {
    if (!g_hwnd) return;
    std::string slots[2]; QuotaVal vals[kCatCount];
    std::vector<AlertInfo> alerts;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        slots[0] = g_slots[0]; slots[1] = g_slots[1];
        memcpy(vals, g_vals, sizeof(vals));
        if (show_alerts) alerts.swap(g_alert_queue);
    }
    if (!cfg::get().mod_cuotas_enabled) {
        for (UINT uid = 1; uid <= 2; ++uid) {
            NOTIFYICONDATAW nid{}; nid.cbSize = sizeof(nid); nid.hWnd = g_hwnd; nid.uID = uid;
            Shell_NotifyIconW(NIM_DELETE, &nid);
        }
        return;
    }
    bool use_pct = (cfg::get().cuotas_tray_style == "percent");
    for (UINT uid = 1; uid <= 2; ++uid) {
        int ci = find_cat(slots[uid - 1]);
        if (ci < 0) continue;
        const auto &m = kCatalog[ci];
        int p = vals[ci].valid ? vals[ci].pct : 0;
        HICON hi = use_pct ? make_percent_icon(m.src, p) : make_ring_icon(m.src, p);
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = g_hwnd;
        nid.uID = uid;
        nid.uFlags = NIF_ICON | NIF_MESSAGE;
        nid.uCallbackMessage = WM_APP + 1;
        nid.hIcon = hi;
        if (!Shell_NotifyIconW(NIM_MODIFY, &nid)) Shell_NotifyIconW(NIM_ADD, &nid);
        if (hi) DestroyIcon(hi);
    }
    // Emit at most one smooth threshold alert balloon via icon 1
    if (!alerts.empty()) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = g_hwnd;
        nid.uID = 1;
        nid.uFlags = NIF_INFO;
        nid.dwInfoFlags = NIIF_NONE;
        wcsncpy_s(nid.szInfoTitle, alerts.back().title.c_str(), _TRUNCATE);
        wcsncpy_s(nid.szInfo, alerts.back().body.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
}

static bool tray_rect(UINT uid, RECT &out) {
    NOTIFYICONIDENTIFIER id{};
    id.cbSize = sizeof(id);
    id.hWnd = g_hwnd;
    id.uID = uid;
    return SUCCEEDED(Shell_NotifyIconGetRect(&id, &out));
}

// ---------- D2D UI (fursonek/smooth layered glass + motion tokens) ----------
static constexpr int POP_W = 480;
static constexpr int CHART_H = 290;
static constexpr int ROW_H = 32;
static constexpr int SEL_Y = 320;
static constexpr int POP_H = 648;

static ui::D2DEngine g_eng;
static ui::Surface g_pop_surf, g_hov_surf;
static ui::Theme g_theme;

static int g_editing = 0; // 0 or 1
static int g_hover_row = -1;
static bool g_pop_vis = false, g_pop_closing = false;
static int g_pop_bx = 0, g_pop_by = 0, g_pop_last_y = -99999, g_pop_last_a = -1;
static ui::FluentTransition g_pop_tr;
static ui::Spring g_sel_pill_y = ui::Spring::follow((float)SEL_Y);
static ui::Spring g_sel_pill_a = ui::Spring::feedback(0.0f);
static double g_pop_last_t = 0.0;
static ChartData g_pop_chart;

static UINT g_hov_uid = 1, g_hov_pending_uid = 0;
static ULONGLONG g_hov_pending_ms = 0;
static POINT g_hov_last_pt{ -99999, -99999 };
static bool g_hov_vis = false, g_hov_closing = false;
static int g_hov_bx = 0, g_hov_by = 0, g_hov_last_y = -99999, g_hov_last_a = -1;
static ui::FluentTransition g_hov_tr;
static ChartData g_hov_chart;

static RECT row_rect(int i) {
    int y = SEL_Y + 20 + i * ROW_H;
    if (i >= 3) y += 22;
    return { 14, y, POP_W - 14, y + ROW_H };
}
static RECT refresh_btn_rect() { return { POP_W - 114, POP_H - 42, POP_W - 20, POP_H - 14 }; }

static void draw_chart_card(ui::Surface &s, int w, int ci, const QuotaVal &v, const ChartData &c) {
    const auto &m = kCatalog[ci];
    float fg = g_theme.fg();
    float sa = g_theme.sec_a();
    float ok_r = g_theme.dark ? 0.37f : 0.12f, ok_g = g_theme.dark ? 0.83f : 0.54f, ok_b = g_theme.dark ? 0.60f : 0.32f;
    float wa_r = g_theme.dark ? 0.90f : 0.78f, wa_g = g_theme.dark ? 0.70f : 0.55f, wa_b = g_theme.dark ? 0.25f : 0.10f;
    float bd_r = g_theme.dark ? 0.94f : 0.75f, bd_g = g_theme.dark ? 0.44f : 0.16f, bd_b = g_theme.dark ? 0.36f : 0.13f;

    float used = v.valid ? (100.0f - (float)v.pct) : 0.0f;
    std::wstring wlbl = m.name;
    auto dot = wlbl.rfind(L'\u00b7');
    if (dot != std::wstring::npos) { wlbl = wlbl.substr(dot + 1); while (!wlbl.empty() && wlbl.front() == L' ') wlbl.erase(wlbl.begin()); }
    if (wlbl == L"5 h") wlbl = L"5 horas";
    if (wlbl == L"sem") wlbl = L"semanal";

    wchar_t title[96];
    swprintf_s(title, L"%d%% de la cuota %s consumida", (int)lroundf(used), wlbl.c_str());
    s.text_display(title, 20.0f, 12.0f, (float)w - 118.0f, 28.0f, 17.0f, 600, 0, fg, fg, fg, 0.96f);

    float pr = v.pct >= 60 ? ok_r : (v.pct >= 30 ? wa_r : bd_r);
    float pg = v.pct >= 60 ? ok_g : (v.pct >= 30 ? wa_g : bd_g);
    float pb = v.pct >= 60 ? ok_b : (v.pct >= 30 ? wa_b : bd_b);
    s.fill_round((float)w - 94.0f, 15.0f, 74.0f, 22.0f, 11.0f, pr, pg, pb, g_theme.dark ? 0.18f : 0.14f);
    wchar_t pill[32]; swprintf_s(pill, L"%d%% queda", v.pct);
    s.text_tabular(pill, (float)w - 94.0f, 15.0f, 74.0f, 22.0f, 10.5f, 600, 1, pr, pg, pb, 0.98f);

    std::wstring sub = std::wstring(src_name(m.src)) + L" \u00b7 se renueva el " + fmt_long_date(v.reset);
    if (v.reset > 0) sub += L" (" + fmt_until(v.reset) + L")";
    s.text(sub, 20.0f, 40.0f, (float)w - 40.0f, 16.0f, 11.5f, 400, 0, fg, fg, fg, sa);

    std::wstring fc_line; float fr = fg, fg_c = fg, fb = fg, fa = sa;
    if (!c.error.empty()) { fc_line = c.error; }
    else if (c.has_runout && c.used >= 99.5f) { fc_line = L"Ya alcanzaste el l\u00edmite"; fr = bd_r; fg_c = bd_g; fb = bd_b; fa = 0.95f; }
    else if (c.has_runout) { fc_line = L"Al ritmo actual se agota el " + fmt_long_date((int64_t)c.runout_at); fr = wa_r; fg_c = wa_g; fb = wa_b; fa = 0.95f; }
    else { fc_line = L"Al ritmo actual no alcanz\u00e1s el l\u00edmite antes del reset"; fr = ok_r; fg_c = ok_g; fb = ok_b; fa = 0.95f; }
    s.text(fc_line, 20.0f, 56.0f, (float)w - 40.0f, 16.0f, 11.5f, 500, 0, fr, fg_c, fb, fa);

    float pl = 52.0f, pr_x = (float)w - 20.0f, pt = 90.0f, pb_y = 216.0f;
    float pw = pr_x - pl, ph = pb_y - pt;
    float y_max = 100.0f;
    if (c.error.empty()) {
        y_max = std::max({ y_max, c.used, c.predicted });
        for (auto &pt_ : c.pts) y_max = std::max(y_max, pt_.second);
    }
    y_max = std::clamp(ceilf(y_max / 50.0f) * 50.0f, 100.0f, 300.0f);
    auto my = [&](float u) { return pb_y - std::clamp(u, 0.0f, y_max) / y_max * ph; };

    for (float yv = 0.0f; yv <= y_max + 0.1f; yv += 50.0f) {
        float gy = my(yv);
        bool lim = fabsf(yv - 100.0f) < 1.0f;
        s.line(pl, gy, pr_x, gy, lim ? 1.2f : 1.0f, fg, fg, fg, lim ? 0.24f : 0.07f);
        wchar_t lb[16]; swprintf_s(lb, L"%.0f%%", yv);
        s.text_tabular(lb, 12.0f, gy - 8.0f, pl - 18.0f, 16.0f, 9.5f, 400, 2, fg, fg, fg, 0.52f);
    }

    if (c.error.empty() && c.end > c.start) {
        double span = std::max(1.0, c.end - c.start);
        auto mx = [&](double t) { return pl + (float)std::clamp((t - c.start) / span, 0.0, 1.0) * pw; };
        auto last = c.pts.empty() ? std::make_pair(c.now, c.used) : c.pts.back();

        // History area fill + crisp stroke
        if (c.pts.size() >= 2) {
            std::vector<D2D1_POINT_2F> poly;
            poly.reserve(c.pts.size() + 2);
            poly.push_back({ mx(c.pts.front().first), pb_y });
            for (auto &q : c.pts) poly.push_back({ mx(q.first), my(q.second) });
            poly.push_back({ mx(last.first), pb_y });
            s.poly(poly.data(), poly.size(), true, true, 1.0f, ok_r, ok_g, ok_b, g_theme.dark ? 0.16f : 0.12f);

            std::vector<D2D1_POINT_2F> ln;
            ln.reserve(c.pts.size());
            for (auto &q : c.pts) ln.push_back({ mx(q.first), my(q.second) });
            s.poly(ln.data(), ln.size(), false, false, 2.2f, ok_r, ok_g, ok_b, 0.96f);
        }
        // Forecast area + line
        if (c.end > last.first + 0.001) {
            D2D1_POINT_2F fp[4] = {
                { mx(last.first), my(last.second) },
                { mx(c.end), my(c.predicted) },
                { mx(c.end), pb_y },
                { mx(last.first), pb_y }
            };
            s.poly(fp, 4, true, true, 1.0f, wa_r, wa_g, wa_b, g_theme.dark ? 0.12f : 0.11f);
            s.line(mx(last.first), my(last.second), mx(c.end), my(c.predicted), 2.0f, wa_r, wa_g, wa_b, 0.92f);
        }
        // "Now" and runout vertical markers
        if (c.now > c.start && c.now < c.end)
            s.line(mx(c.now), pt, mx(c.now), pb_y, 1.0f, fg, fg, fg, 0.20f);
        if (c.has_runout && c.runout_at > c.now + 60.0 && c.runout_at < c.end) {
            float rx = mx(c.runout_at), ry = my(100.0f);
            s.line(rx, pt, rx, pb_y, 1.0f, wa_r, wa_g, wa_b, 0.35f);
            s.fill_circle(rx, ry, 4.0f, wa_r, wa_g, wa_b, 1.0f);
        }
        s.fill_circle(mx(last.first), my(last.second), 4.0f, ok_r, ok_g, ok_b, 1.0f);
        float ex = mx(c.end), ey = my(c.predicted);
        s.fill_circle(ex, ey, 3.8f, wa_r, wa_g, wa_b, 1.0f);
        wchar_t pv[16]; swprintf_s(pv, L"%d%%", (int)lroundf(c.predicted));
        s.text_tabular(pv, std::clamp(ex - 26.0f, pl, pr_x - 44.0f), std::max(pt - 4.0f, ey - 20.0f), 44.0f, 15.0f, 9.5f, 600, 1, wa_r, wa_g, wa_b, 0.96f);

        // Date tick strip
        s.fill_round(pl, 224.0f, pw, 22.0f, 7.0f, fg, fg, fg, g_theme.dark ? 0.05f : 0.04f);
        s.text(fmt_tick(c.start), pl + 6.0f, 224.0f, 64.0f, 22.0f, 9.5f, 400, 0, fg, fg, fg, sa);
        s.text(fmt_tick(c.start + span * 0.5), pl + pw * 0.5f - 32.0f, 224.0f, 64.0f, 22.0f, 9.5f, 400, 1, fg, fg, fg, sa);
        s.text(fmt_tick(c.end), pr_x - 70.0f, 224.0f, 64.0f, 22.0f, 9.5f, 400, 2, fg, fg, fg, sa);
    }

    wchar_t avg[48];
    swprintf_s(avg, L"Promedio %.1f%% / d\u00eda", c.daily);
    s.text(avg, 20.0f, 256.0f, 220.0f, 18.0f, 10.0f, 400, 0, fg, fg, fg, sa);
    s.line((float)w - 154.0f, 265.0f, (float)w - 142.0f, 265.0f, 2.2f, ok_r, ok_g, ok_b, 1.0f);
    s.text(L"Uso", (float)w - 138.0f, 256.0f, 34.0f, 18.0f, 10.0f, 400, 0, fg, fg, fg, 0.80f);
    s.line((float)w - 98.0f, 265.0f, (float)w - 86.0f, 265.0f, 2.2f, wa_r, wa_g, wa_b, 1.0f);
    s.text(L"Previsi\u00f3n", (float)w - 82.0f, 256.0f, 62.0f, 18.0f, 10.0f, 400, 0, fg, fg, fg, 0.80f);
}

static void render_hover() {
    if (!g_hov_vis || !g_hover_hwnd) return;
    float op = std::clamp(g_hov_tr.progress, 0.0f, 1.0f);
    int dy = (int)lroundf(12.0f * (1.0f - op));
    int wy = g_hov_by + dy;
    BYTE a = (BYTE)std::clamp((int)lroundf(op * 255.0f), 0, 255);
    if (a != g_hov_last_a) { SetLayeredWindowAttributes(g_hover_hwnd, 0, a, LWA_ALPHA); g_hov_last_a = a; }
    if (wy != g_hov_last_y) { SetWindowPos(g_hover_hwnd, nullptr, g_hov_bx, wy, POP_W, CHART_H, SWP_NOZORDER | SWP_NOACTIVATE); g_hov_last_y = wy; }
    if (!g_hov_surf.begin()) return;
    g_hov_surf.clear(0, 0, 0, 0);
    g_hov_surf.glass_panel(0, 0, POP_W, CHART_H, ui::ds::R_CARD, g_theme.dark);
    int ci = 0; QuotaVal v;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        ci = std::max(0, find_cat(g_slots[(g_hov_uid - 1) & 1]));
        v = g_vals[ci];
    }
    draw_chart_card(g_hov_surf, POP_W, ci, v, g_hov_chart);
    g_hov_surf.glass_rim(0, 0, POP_W, CHART_H, ui::ds::R_CARD, g_theme.dark);
    g_hov_surf.end();
}

static void render_popup() {
    if (!g_pop_vis || !g_hwnd) return;
    float op = std::clamp(g_pop_tr.progress, 0.0f, 1.0f);
    int dy = (int)lroundf(12.0f * (1.0f - op));
    int wy = g_pop_by + dy;
    BYTE a = (BYTE)std::clamp((int)lroundf(op * 255.0f), 0, 255);
    if (a != g_pop_last_a) { SetLayeredWindowAttributes(g_hwnd, 0, a, LWA_ALPHA); g_pop_last_a = a; }
    if (wy != g_pop_last_y) { SetWindowPos(g_hwnd, nullptr, g_pop_bx, wy, POP_W, POP_H, SWP_NOZORDER | SWP_NOACTIVATE); g_pop_last_y = wy; }
    if (!g_pop_surf.begin()) return;
    g_pop_surf.clear(0, 0, 0, 0);
    g_pop_surf.glass_panel(0, 0, POP_W, POP_H, ui::card_radius(), g_theme.dark);

    std::string slots[2]; QuotaVal vals[kCatCount]; int64_t upd = 0; std::wstring err; bool busy = false;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        slots[0] = g_slots[0]; slots[1] = g_slots[1];
        memcpy(vals, g_vals, sizeof(vals));
        upd = g_updated_at; err = g_error;
        busy = g_pending_refresh > 0 && (GetTickCount64() - g_refresh_start_ms < 35000);
    }
    int eci = std::max(0, find_cat(slots[g_editing]));
    draw_chart_card(g_pop_surf, POP_W, eci, vals[eci], g_pop_chart);

    float fg = g_theme.fg(), sa = g_theme.sec_a();
    float ok_r = g_theme.dark ? 0.37f : 0.12f, ok_g = g_theme.dark ? 0.83f : 0.54f, ok_b = g_theme.dark ? 0.60f : 0.32f;
    float wa_r = g_theme.dark ? 0.90f : 0.78f, wa_g = g_theme.dark ? 0.70f : 0.55f, wa_b = g_theme.dark ? 0.25f : 0.10f;
    float bd_r = g_theme.dark ? 0.94f : 0.75f, bd_g = g_theme.dark ? 0.44f : 0.16f, bd_b = g_theme.dark ? 0.36f : 0.13f;

    g_pop_surf.line(20.0f, 290.0f, POP_W - 20.0f, 290.0f, 1.0f, fg, fg, fg, ui::ds::DIVIDER_A);
    g_pop_surf.text(L"QU\u00c9 MUESTRA ESTE \u00cdCONO", 20.0f, 298.0f, 280.0f, 16.0f, 9.5f, 600, 0, fg, fg, fg, sa);
    wchar_t ic_lbl[24]; swprintf_s(ic_lbl, L"\u00edcono %d", g_editing + 1);
    g_pop_surf.text(ic_lbl, POP_W - 94.0f, 298.0f, 74.0f, 16.0f, 9.5f, 600, 2, fg, fg, fg, sa * 0.85f);

    g_pop_surf.text(L"OPENCODE GO", 20.0f, (float)SEL_Y, 180.0f, 16.0f, 9.5f, 700, 0, ok_r, ok_g, ok_b, 0.95f);
    g_pop_surf.text(L"ANTIGRAVITY", 20.0f, (float)(SEL_Y + 20 + 3 * ROW_H + 4), 180.0f, 16.0f, 9.5f, 700, 0, wa_r, wa_g, wa_b, 0.95f);

    // Gliding smooth hover pill across selector rows
    float ha = std::clamp(g_sel_pill_a.value, 0.0f, 1.0f);
    if (ha > 0.01f) {
        g_pop_surf.fill_round(14.0f, g_sel_pill_y.value + 1.0f, POP_W - 28.0f, (float)ROW_H - 2.0f, ui::ds::R_ITEM,
            fg, fg, fg, (g_theme.dark ? ui::ds::HOVER_DARK : ui::ds::HOVER_LIGHT) * ha);
    }

    for (int i = 0; i < kCatCount; ++i) {
        RECT r = row_rect(i);
        float cy = (r.top + r.bottom) * 0.5f;
        bool on = (slots[g_editing] == kCatalog[i].id);
        if (on) {
            g_pop_surf.stroke_circle(30.0f, cy, 6.5f, 1.6f, g_theme.ar, g_theme.ag, g_theme.ab, 1.0f);
            g_pop_surf.fill_circle(30.0f, cy, 3.3f, g_theme.ar, g_theme.ag, g_theme.ab, 1.0f);
        } else {
            g_pop_surf.stroke_circle(30.0f, cy, 6.5f, 1.3f, fg, fg, fg, 0.30f);
        }
        g_pop_surf.text(kCatalog[i].name, 46.0f, (float)r.top, 166.0f, (float)ROW_H, 12.5f, on ? 600 : 400, 0, fg, fg, fg, on ? 0.98f : 0.86f);

        // Mini usage bar with elapsed-time pacing tick (fursonek/smooth Window::gone())
        float bx = 216.0f, bw = 88.0f, by = cy - 2.5f;
        g_pop_surf.fill_round(bx, by, bw, 5.0f, 2.5f, fg, fg, fg, ui::ds::TRACK_A);
        auto v = vals[i];
        if (v.valid) {
            float used_f = std::clamp((100.0f - (float)v.pct) / 100.0f, 0.0f, 1.0f);
            float br = v.pct >= 60 ? ok_r : (v.pct >= 30 ? wa_r : bd_r);
            float bg = v.pct >= 60 ? ok_g : (v.pct >= 30 ? wa_g : bd_g);
            float bb = v.pct >= 60 ? ok_b : (v.pct >= 30 ? wa_b : bd_b);
            g_pop_surf.fill_round(bx, by, bw * used_f, 5.0f, 2.5f, br, bg, bb, 0.95f);
            float gone = window_gone_frac(i, v.reset);
            if (gone >= 0.0f && cfg::get().cuotas_pacing_tick) {
                float gx = bx + bw * gone;
                g_pop_surf.line(gx, by - 3.0f, gx, by + 8.0f, 1.5f, fg, fg, fg, 0.72f);
            }
        }
        g_pop_surf.text_tabular(fmt_when(v.reset), 314.0f, (float)r.top, 92.0f, (float)ROW_H, 10.5f, 400, 2, fg, fg, fg, sa);
        wchar_t pt_s[16];
        if (v.valid) swprintf_s(pt_s, L"%d%%", v.pct); else wcscpy_s(pt_s, L"\u2014");
        float pr = !v.valid ? fg : (v.pct >= 60 ? ok_r : (v.pct >= 30 ? wa_r : bd_r));
        float pg = !v.valid ? fg : (v.pct >= 60 ? ok_g : (v.pct >= 30 ? wa_g : bd_g));
        float pb = !v.valid ? fg : (v.pct >= 60 ? ok_b : (v.pct >= 30 ? wa_b : bd_b));
        g_pop_surf.text_tabular(pt_s, 412.0f, (float)r.top, 48.0f, (float)ROW_H, 12.0f, 600, 2, pr, pg, pb, v.valid ? 0.96f : sa);
    }

    g_pop_surf.line(20.0f, (float)(POP_H - 50), POP_W - 20.0f, (float)(POP_H - 50), 1.0f, fg, fg, fg, ui::ds::DIVIDER_A);
    std::wstring status = busy ? L"actualizando\u2026" : (!err.empty() ? err : (L"actualizado " + fmt_ago(upd)));
    g_pop_surf.text(status, 20.0f, (float)(POP_H - 42), POP_W - 144.0f, 28.0f, 10.5f, 400, 0,
        err.empty() ? fg : wa_r, err.empty() ? fg : wa_g, err.empty() ? fg : wa_b, err.empty() ? sa : 0.95f);

    RECT br = refresh_btn_rect();
    g_pop_surf.fill_round((float)br.left, (float)br.top, (float)(br.right - br.left), (float)(br.bottom - br.top), ui::ds::R_ITEM,
        fg, fg, fg, g_theme.dark ? 0.10f : 0.06f);
    g_pop_surf.stroke_round((float)br.left + 0.5f, (float)br.top + 0.5f, (float)(br.right - br.left) - 1.0f, (float)(br.bottom - br.top) - 1.0f, ui::ds::R_ITEM, 1.0f,
        fg, fg, fg, g_theme.dark ? 0.16f : 0.12f);
    g_pop_surf.text(L"actualizar", (float)br.left, (float)br.top, (float)(br.right - br.left), (float)(br.bottom - br.top), 11.0f, 600, 1, fg, fg, fg, busy ? 0.45f : 0.94f);

    g_pop_surf.glass_rim(0, 0, POP_W, POP_H, ui::card_radius(), g_theme.dark);
    g_pop_surf.end();
}

static void position_above_tray(UINT uid, int w, int h, int &out_x, int &out_y) {
    RECT r{};
    if (!tray_rect(uid, r)) { POINT p; GetCursorPos(&p); r = { p.x, p.y, p.x + 1, p.y + 1 }; }
    MONITORINFO mi{ sizeof(mi) };
    RECT wa{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi)) wa = mi.rcWork;
    out_x = std::clamp((int)(r.left + r.right - w) / 2, (int)wa.left + 8, std::max((int)wa.left + 8, (int)wa.right - w - 8));
    out_y = r.top - h - 10;
    if (out_y < wa.top + 8) out_y = r.bottom + 10;
    out_y = std::clamp(out_y, (int)wa.top + 8, std::max((int)wa.top + 8, (int)wa.bottom - h - 8));
}
static void refresh_charts() {
    int eci = 0, hci = 0; QuotaVal ev, hv;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        eci = std::max(0, find_cat(g_slots[g_editing]));
        hci = std::max(0, find_cat(g_slots[(g_hov_uid - 1) & 1]));
        ev = g_vals[eci]; hv = g_vals[hci];
    }
    g_pop_chart = build_chart(eci, ev);
    g_hov_chart = build_chart(hci, hv);
}
static void trigger_refresh() {
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_pending_refresh = uses_agy() ? 2 : 1;
        g_refresh_start_ms = GetTickCount64();
    }
    g_refresh_gen.fetch_add(1);
    if (g_wake_oc) SetEvent(g_wake_oc);
    if (g_wake_ag) SetEvent(g_wake_ag);
}
static void show_hover(UINT uid) {
    if (g_pop_vis) return;
    g_theme.refresh();
    g_hov_uid = uid;
    refresh_charts();
    position_above_tray(uid, POP_W, CHART_H, g_hov_bx, g_hov_by);
    double now = ui::now_sec();
    if (!g_hov_vis) {
        ui::apply_window_style(g_hover_hwnd, g_theme.dark, POP_W, CHART_H);
        g_hov_surf.open(&g_eng, g_hover_hwnd, POP_W, CHART_H);
        g_hov_tr.snap(0.0f); g_hov_tr.open(now);
        g_hov_vis = true; g_hov_closing = false;
        g_hov_last_a = 0; g_hov_last_y = g_hov_by + 12;
        SetLayeredWindowAttributes(g_hover_hwnd, 0, 0, LWA_ALPHA);
        SetWindowPos(g_hover_hwnd, HWND_TOPMOST, g_hov_bx, g_hov_last_y, POP_W, CHART_H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else {
        g_hov_closing = false; g_hov_tr.open(now);
    }
    g_pop_last_t = now;
    SetTimer(g_hwnd, 1, ui::refresh_interval_ms(), nullptr);
    render_hover();
}
static void hide_hover() {
    if (!g_hov_vis || g_hov_closing) return;
    g_hov_closing = true;
    g_hov_tr.close(ui::now_sec());
    SetTimer(g_hwnd, 1, ui::refresh_interval_ms(), nullptr);
}
static void show_popup(UINT uid) {
    if (g_hov_vis) { g_hov_vis = g_hov_closing = false; ShowWindow(g_hover_hwnd, SW_HIDE); g_hov_surf.close_rt(); }
    g_theme.refresh();
    g_editing = (uid == 2) ? 1 : 0;
    refresh_charts();
    position_above_tray(uid, POP_W, POP_H, g_pop_bx, g_pop_by);
    double now = ui::now_sec();
    ui::apply_window_style(g_hwnd, g_theme.dark, POP_W, POP_H);
    g_pop_surf.open(&g_eng, g_hwnd, POP_W, POP_H);
    g_pop_tr.snap(0.0f); g_pop_tr.open(now);
    g_sel_pill_a.snap(0.0f);
    g_hover_row = -1;
    g_pop_vis = true; g_pop_closing = false;
    g_pop_last_a = 0; g_pop_last_y = g_pop_by + 12;
    SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);
    SetWindowPos(g_hwnd, HWND_TOPMOST, g_pop_bx, g_pop_last_y, POP_W, POP_H, SWP_SHOWWINDOW);
    SetForegroundWindow(g_hwnd);
    g_pop_last_t = now;
    SetTimer(g_hwnd, 1, ui::refresh_interval_ms(), nullptr);
    render_popup();
}
static void hide_popup() {
    if (!g_pop_vis || g_pop_closing) return;
    g_pop_closing = true;
    g_pop_tr.close(ui::now_sec());
    SetTimer(g_hwnd, 1, ui::refresh_interval_ms(), nullptr);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (hwnd == g_hover_hwnd) {
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    static UINT s_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    if (msg == s_taskbar_created) {
        tray_update(false);
        return 0;
    }
    if (msg == cfg::changed_msg()) {
        const auto &sc = cfg::get(true);
        g_theme.refresh();
        ui::apply_window_style(g_hwnd, g_theme.dark, POP_W, POP_H);
        ui::apply_window_style(g_hover_hwnd, g_theme.dark, POP_W, CHART_H);
        if (!sc.mod_cuotas_enabled) {
            if (g_pop_vis) { g_pop_vis = g_pop_closing = false; ShowWindow(g_hwnd, SW_HIDE); }
            if (g_hov_vis) { g_hov_vis = g_hov_closing = false; ShowWindow(g_hover_hwnd, SW_HIDE); }
        }
        tray_update(false);
        if (g_pop_vis) render_popup();
        if (g_hov_vis) render_hover();
        return 0;
    }
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: {
        if (wp == 2) {
            if (g_pop_vis) return 0;
            POINT p; GetCursorPos(&p);
            ULONGLONG now = GetTickCount64();
            UINT under = 0;
            for (UINT u = 1; u <= 2; ++u) {
                RECT r{};
                if (tray_rect(u, r) && PtInRect(&r, p)) { under = u; break; }
            }
            if (under == 0) {
                g_hov_pending_uid = 0;
                if (g_hov_vis && !g_hov_closing) hide_hover();
            } else if (g_hov_vis && !g_hov_closing && g_hov_uid == under) {
                // Keep shown
            } else if (g_hov_pending_uid != under) {
                g_hov_pending_uid = under;
                g_hov_pending_ms = now;
            } else if (now - g_hov_pending_ms >= 220) {
                g_hov_pending_uid = 0;
                show_hover(under);
            }
            g_hov_last_pt = p;
            return 0;
        }
        double now_s = ui::now_sec();
        float dt = (float)(now_s - g_pop_last_t); g_pop_last_t = now_s;
        bool anim = false;
        if (g_pop_vis) {
            bool m = g_pop_tr.step(now_s);
            m |= g_sel_pill_y.step(dt);
            m |= g_sel_pill_a.step_norm(dt);
            if (g_pop_closing && !m && g_pop_tr.progress <= 0.004f) {
                g_pop_vis = g_pop_closing = false; g_pop_last_y = -99999; g_pop_last_a = -1;
                ShowWindow(g_hwnd, SW_HIDE); g_pop_surf.close_rt();
            } else { render_popup(); anim |= m; }
        }
        if (g_hov_vis) {
            bool m = g_hov_tr.step(now_s);
            if (g_hov_closing && !m && g_hov_tr.progress <= 0.004f) {
                g_hov_vis = g_hov_closing = false; g_hov_last_y = -99999; g_hov_last_a = -1;
                ShowWindow(g_hover_hwnd, SW_HIDE); g_hov_surf.close_rt();
            } else { render_hover(); anim |= m; }
        }
        if (!anim) KillTimer(g_hwnd, 1);
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        int nh = -1;
        for (int i = 0; i < kCatCount; ++i) {
            RECT r = row_rect(i);
            if (x >= r.left && x <= r.right && y >= r.top && y <= r.bottom) { nh = i; break; }
        }
        if (nh != g_hover_row) {
            g_hover_row = nh;
            if (nh >= 0) {
                float ty = (float)row_rect(nh).top;
                if (g_sel_pill_a.value < 0.05f) g_sel_pill_y.snap(ty);
                g_sel_pill_y.target = ty;
                g_sel_pill_a.target = 1.0f;
            } else {
                g_sel_pill_a.target = 0.0f;
            }
            g_pop_last_t = ui::now_sec();
            SetTimer(g_hwnd, 1, ui::refresh_interval_ms(), nullptr);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        RECT br = refresh_btn_rect();
        if (x >= br.left && x <= br.right && y >= br.top && y <= br.bottom) {
            trigger_refresh();
            render_popup();
            return 0;
        }
        for (int i = 0; i < kCatCount; ++i) {
            RECT r = row_rect(i);
            if (x >= r.left && x <= r.right && y >= r.top && y <= r.bottom) {
                {
                    std::lock_guard<std::mutex> lk(g_mtx);
                    g_slots[g_editing] = kCatalog[i].id;
                }
                save_config();
                tray_update(false);
                if (uses_agy() && g_wake_ag) SetEvent(g_wake_ag);
                refresh_charts();
                render_popup();
                return 0;
            }
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) hide_popup();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && g_pop_vis && !g_pop_closing) hide_popup();
        return 0;
    case WM_APP + 1: {
        UINT ev = LOWORD(lp);
        UINT uid = (wp == 2) ? 2 : 1;
        if (ev == WM_LBUTTONUP) {
            if (g_pop_vis && !g_pop_closing) hide_popup();
            else show_popup(uid);
        } else if (ev == WM_RBUTTONUP) {
            if (g_hov_vis) hide_hover();
            HMENU m = CreatePopupMenu();
            AppendMenuW(m, MF_STRING, 1, L"Actualizar");
            AppendMenuW(m, MF_STRING, 3, L"Personalizar (Settings)\u2026");
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, MF_STRING, 2, L"Salir");
            POINT p; GetCursorPos(&p);
            SetForegroundWindow(g_hwnd);
            int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, nullptr);
            DestroyMenu(m);
            if (cmd == 1) trigger_refresh();
            else if (cmd == 3) cph_open_settings();
            else if (cmd == 2) PostMessageW(FindWindowW(CPH_SUPERVISOR_CLS, nullptr), WM_CPH_QUIT_ALL, 0, 0);
        }
        return 0;
    }
    case WM_APP + 2:
        g_theme.refresh();
        tray_update(true);
        if (g_pop_vis || g_hov_vis) refresh_charts();
        if (g_pop_vis) render_popup();
        if (g_hov_vis) render_hover();
        return 0;
    case WM_DESTROY:
        for (UINT u = 1; u <= 2; ++u) {
            NOTIFYICONDATAW nid{}; nid.cbSize = sizeof(nid); nid.hWnd = g_hwnd; nid.uID = u;
            Shell_NotifyIconW(NIM_DELETE, &nid);
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int run_cuotas_module(HINSTANCE hi) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    load_config();
    save_config();
    g_theme.refresh();
    g_eng.init();

    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"PlasmaCuotasIaWnd";
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED,
        L"PlasmaCuotasIaWnd", L"Cuotas IA", WS_POPUP, -32000, -32000, POP_W, POP_H, nullptr, nullptr, hi, nullptr);
    ui::dark_frame(g_hwnd, g_theme.dark);
    ui::round_corners(g_hwnd, true);
    ui::disable_dwm_transitions(g_hwnd);
    ui::apply_acrylic(g_hwnd, g_theme.dark, 0);
    SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);

    g_hover_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        L"PlasmaCuotasIaWnd", L"Cuotas IA Hover", WS_POPUP, -32000, -32000, POP_W, CHART_H, nullptr, nullptr, hi, nullptr);
    ui::dark_frame(g_hover_hwnd, g_theme.dark);
    ui::round_corners(g_hover_hwnd, true);
    ui::disable_dwm_transitions(g_hover_hwnd);
    ui::apply_acrylic(g_hover_hwnd, g_theme.dark, 0);
    SetLayeredWindowAttributes(g_hover_hwnd, 0, 0, LWA_ALPHA);

    tray_update(false);
    g_wake_oc = CreateEventW(nullptr, FALSE, TRUE, nullptr);
    g_wake_ag = CreateEventW(nullptr, FALSE, TRUE, nullptr);
    std::thread toc(oc_worker);
    std::thread tag(ag_worker);
    SetTimer(g_hwnd, 2, 180, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    g_stop.store(true);
    if (g_wake_oc) SetEvent(g_wake_oc);
    if (g_wake_ag) SetEvent(g_wake_ag);
    toc.join(); tag.join();
    if (g_wake_oc) CloseHandle(g_wake_oc);
    if (g_wake_ag) CloseHandle(g_wake_ag);
    CoUninitialize();
    return 0;
}
