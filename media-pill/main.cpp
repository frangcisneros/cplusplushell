#include "../common/d2d.hpp"
#include "../common/modules.hpp"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <winhttp.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <complex>
#include <array>
#include <sstream>
#include <unordered_set>
#include <cwctype>

namespace {
using namespace winrt;
using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Storage::Streams;

static constexpr int MED_W = 356;
static constexpr int MED_H = 112;
static constexpr int MED_H_LYR = 138;
static constexpr int VIS_BARS = 16;
static constexpr float VIS_AREA_W = 50.0f;
static constexpr float VIS_BW = 3.0f;
static constexpr int TB_H = 44;
static constexpr float LYR_BOX_W = 176.0f; // Compact width = favors crisp 2-line wrap without crowding taskbar!
static constexpr float TB_TEXT_W = 340.0f; // Generous max title width so long song titles stay untruncated!
static constexpr ULONGLONG HIDE_MS = 3200;

struct LyricLine {
    double at_s = 0.0;
    std::wstring text;
};

struct MediaSnap {
    bool available = false;
    bool playing = false;
    bool can_seek = false;
    bool can_next = true;
    bool can_prev = true;
    bool can_shuffle = false;
    bool shuffle_active = false;
    bool has_shuffle_state = false;
    bool can_repeat = false;
    int repeat_mode = 0; // 0=None, 1=List(All), 2=Track(One)
    int source_idx = 0;
    int sources = 0;
    int64_t pos_ms = 0;
    int64_t dur_ms = 0;
    double synced_s = 0.0; // Local monotonic timestamp for smooth seekbar extrapolation
    std::wstring app_id;
    std::wstring title;
    std::wstring artist;
    std::vector<uint8_t> thumb;
    uint64_t thumb_key = 0; // Monotonic cover version so late-arriving covers ALWAYS re-decode!
    uint64_t lyr_key = 0;
};

static int64_t live_pos_ms(const MediaSnap &s, double now_s) {
    if (!s.available) return 0;
    int64_t p = s.pos_ms;
    if (s.playing && s.synced_s > 0.0) {
        int64_t adv = (int64_t)llround((now_s - s.synced_s) * 1000.0);
        if (adv > 0) p += adv;
    }
    return s.dur_ms > 0 ? std::clamp<int64_t>(p, 0, s.dur_ms) : std::max<int64_t>(0, p);
}

static std::mutex g_snap_mtx;
static MediaSnap g_snap;
static std::mutex g_lyr_mtx;
static uint64_t g_lyr_key = 0;
static std::vector<LyricLine> g_lyrics;
static std::atomic<uint64_t> g_lyr_req_key{0};
static std::wstring g_lyr_req_title, g_lyr_req_artist;
static double g_lyr_req_dur_s = 0.0;
static std::mutex g_lyr_req_mtx;
static HANDLE g_gsmtc_wake = nullptr;
static HANDLE g_lyr_wake = nullptr;
static std::atomic<int> g_pending_cmd{0}; // 1=prev,2=play/pause,3=next,4=seek,5=cycle player,6=shuffle,7=repeat
static std::atomic<int64_t> g_pending_seek_ms{0};
static std::atomic<bool> g_local_shuffle{false};
static std::atomic<int> g_local_repeat{0};
static std::atomic<int> g_selected_src{0};
static std::atomic<bool> g_stop_worker{false};
static std::atomic<bool> g_vis_paused{false};
static std::atomic<bool> g_vis_dev_changed{false};
static std::mutex g_bands_mtx;
static std::array<float, VIS_BARS> g_target_bands{};
static HWND g_hwnd = nullptr, g_tb_hwnd = nullptr;

static inline void wake_gsmtc() { if (g_gsmtc_wake) SetEvent(g_gsmtc_wake); }
static inline void wake_lyrics() { if (g_lyr_wake) SetEvent(g_lyr_wake); }

static uint64_t hash_key(const std::wstring &t, const std::wstring &a) {
    uint64_t h = 1469598103934665603ULL;
    for (wchar_t c : t) { h ^= (uint64_t)c; h *= 1099511628211ULL; }
    h ^= 0xFF; h *= 1099511628211ULL;
    for (wchar_t c : a) { h ^= (uint64_t)c; h *= 1099511628211ULL; }
    return h ? h : 1;
}

// ---------- Synced .lrc lyrics fetcher (ported from fursonek/smooth crates/core/src/lyrics.rs) ----------
static std::string utf8_from_w(const std::wstring &w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring w_from_utf8(const std::string &s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
static std::string url_encode(const std::string &s) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out.push_back((char)c);
        else if (c == ' ') out.push_back('+');
        else { out.push_back('%'); out.push_back(hex[c >> 4]); out.push_back(hex[c & 15]); }
    }
    return out;
}
static std::wstring trim_w(std::wstring s) {
    while (!s.empty() && iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    return s;
}
static std::wstring lower_w(std::wstring s) {
    for (auto &c : s) c = (wchar_t)towlower(c);
    return s;
}
static std::wstring plain_title(const std::wstring &title) {
    std::wstring t = trim_w(title);
    // Strip trailing "(feat. ...)", "[Official Video]", "(Remastered ...)", "- Live from ...", "- 2011 Remaster"
    static const wchar_t *kNoise[] = {
        L"feat.", L"ft.", L"official", L"video", L"audio", L"lyric", L"remaster", L"hd", L"4k", L"clipe",
        L"live", L"en vivo", L"acoustic", L"ac\u00fastico", L"acustico", L"unplugged", L"session", L"radio edit",
        L"single version", L"album version", L"deluxe", L"bonus", L"demo", L"mono", L"stereo"
    };
    for (;;) {
        bool stripped = false;
        if (!t.empty() && (t.back() == L')' || t.back() == L']')) {
            wchar_t open = t.back() == L')' ? L'(' : L'[';
            auto p = t.rfind(open);
            if (p != std::wstring::npos && p > 0) {
                std::wstring inside = lower_w(t.substr(p + 1, t.size() - p - 2));
                bool is_noise = false;
                for (auto *k : kNoise) if (inside.find(k) != std::wstring::npos) { is_noise = true; break; }
                if (is_noise) { t = trim_w(t.substr(0, p)); stripped = true; }
            }
        }
        if (!stripped) {
            auto dash = t.rfind(L" - ");
            if (dash != std::wstring::npos && dash > 0) {
                std::wstring tail = lower_w(t.substr(dash + 3));
                bool is_noise = false;
                for (auto *k : kNoise) if (tail.find(k) != std::wstring::npos) { is_noise = true; break; }
                if (is_noise) { t = trim_w(t.substr(0, dash)); stripped = true; }
            }
        }
        if (!stripped) break;
    }
    return t.empty() ? trim_w(title) : t;
}
static std::string json_unescape(const std::string &in, size_t start, size_t &end_out) {
    std::string out;
    size_t i = start;
    while (i < in.size()) {
        char c = in[i++];
        if (c == '"') { end_out = i; return out; }
        if (c == '\\' && i < in.size()) {
            char e = in[i++];
            if (e == 'n') out.push_back('\n');
            else if (e == 'r') out.push_back('\r');
            else if (e == 't') out.push_back('\t');
            else if (e == '"' || e == '\\' || e == '/') out.push_back(e);
            else if (e == 'u' && i + 4 <= in.size()) {
                unsigned cp = 0;
                for (int k = 0; k < 4; ++k) {
                    char h = in[i++];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                }
                if (cp < 0x80) out.push_back((char)cp);
                else if (cp < 0x800) {
                    out.push_back((char)(0xC0 | (cp >> 6)));
                    out.push_back((char)(0x80 | (cp & 0x3F)));
                } else {
                    out.push_back((char)(0xE0 | (cp >> 12)));
                    out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                    out.push_back((char)(0x80 | (cp & 0x3F)));
                }
            }
        } else out.push_back(c);
    }
    end_out = i;
    return out;
}
static std::vector<LyricLine> parse_lrc(const std::wstring &lrc) {
    std::vector<LyricLine> out;
    double offset_s = 0.0;
    std::wstringstream ss(lrc);
    std::wstring line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        std::wstring rest = trim_w(line);
        std::vector<double> times;
        while (!rest.empty() && rest.front() == L'[') {
            auto rb = rest.find(L']');
            if (rb == std::wstring::npos) break;
            std::wstring tag = rest.substr(1, rb - 1);
            rest = trim_w(rest.substr(rb + 1));
            if (tag.rfind(L"offset:", 0) == 0) {
                offset_s = _wtof(tag.substr(7).c_str()) / 1000.0;
                continue;
            }
            auto col = tag.find(L':');
            if (col == std::wstring::npos || col == 0) continue;
            bool dig = true;
            for (size_t i = 0; i < col; ++i) if (!iswdigit(tag[i])) dig = false;
            if (!dig) continue;
            double m = _wtof(tag.substr(0, col).c_str());
            std::wstring sstr = tag.substr(col + 1);
            auto c2 = sstr.find(L':');
            if (c2 != std::wstring::npos) sstr[c2] = L'.';
            double s = _wtof(sstr.c_str());
            if (isfinite(s) && s >= 0.0 && s < 60.0) times.push_back(m * 60.0 + s);
        }
        for (double at : times) out.push_back({ at, rest });
    }
    for (auto &l : out) l.at_s = std::max(0.0, l.at_s - offset_s);
    std::sort(out.begin(), out.end(), [](const LyricLine &a, const LyricLine &b) { return a.at_s < b.at_s; });
    return out;
}
static std::string http_get_utf8(const std::wstring &path_and_query) {
    std::string body;
    HINTERNET hSess = WinHttpOpen(L"PlasmaAudioPill/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!hSess) return body;
    WinHttpSetTimeouts(hSess, 3500, 3500, 4000, 4000);
    HINTERNET hConn = WinHttpConnect(hSess, L"lrclib.net", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (hConn) {
        HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", path_and_query.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE);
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
    return body;
}
static std::vector<LyricLine> query_lrclib_once(const std::wstring &track, const std::wstring &artist, double dur_s) {
    std::string q = "/api/search?track_name=" + url_encode(utf8_from_w(track)) +
                    "&artist_name=" + url_encode(utf8_from_w(artist));
    std::string json = http_get_utf8(w_from_utf8(q));
    if (json.empty()) return {};

    std::vector<LyricLine> best, fallback;
    double best_off = 999.0;
    size_t pos = 0;
    while ((pos = json.find("\"syncedLyrics\"", pos)) != std::string::npos) {
        size_t obj_start = json.rfind('{', pos);
        size_t obj_end = json.find('}', pos);
        if (obj_start == std::string::npos || obj_end == std::string::npos) { pos += 14; continue; }
        size_t colon = json.find(':', pos + 14);
        if (colon == std::string::npos || colon > obj_end) { pos += 14; continue; }
        while (colon + 1 < obj_end && (json[colon + 1] == ' ' || json[colon + 1] == '\t')) ++colon;
        if (colon + 1 >= obj_end || json[colon + 1] != '"') { pos = obj_end; continue; }
        size_t end_str = 0;
        std::string lrc_u8 = json_unescape(json, colon + 2, end_str);
        double d_s = 0.0;
        size_t dp = json.find("\"duration\"", obj_start);
        if (dp != std::string::npos && dp < obj_end) {
            size_t dc = json.find(':', dp + 10);
            if (dc != std::string::npos && dc < obj_end) d_s = atof(json.c_str() + dc + 1);
        }
        auto parsed = parse_lrc(w_from_utf8(lrc_u8));
        if (parsed.size() > 1) {
            if (fallback.empty()) fallback = parsed;
            double off = dur_s > 0.0 ? fabs(d_s - dur_s) : 0.0;
            if ((dur_s <= 0.0 || off <= 15.0) && off < best_off) {
                best = std::move(parsed);
                best_off = off;
            }
        }
        pos = obj_end + 1;
    }
    return best.empty() ? fallback : best;
}

static std::vector<LyricLine> fetch_lyrics_lrclib(const std::wstring &title, const std::wstring &artist, double dur_s) {
    std::wstring a = trim_w(artist);
    for (const wchar_t *suf : { L" - Topic", L"VEVO" }) {
        size_t sl = wcslen(suf);
        if (a.size() > sl && a.compare(a.size() - sl, sl, suf) == 0) a = trim_w(a.substr(0, a.size() - sl));
    }
    if (title.empty() || a.empty() || (dur_s > 0.0 && (dur_s < 40.0 || dur_s > 1200.0))) return {};
    std::wstring pt = plain_title(title);
    auto lines = query_lrclib_once(pt, a, dur_s);
    if (!lines.empty()) return lines;
    // Fallback: strip any remaining " - ..." suffix (e.g. live venues, editions, remixes)
    auto dash = pt.find(L" - ");
    if (dash != std::wstring::npos && dash > 0) {
        std::wstring shorter = trim_w(pt.substr(0, dash));
        if (!shorter.empty() && shorter != pt) lines = query_lrclib_once(shorter, a, dur_s);
    }
    return lines;
}
static void lyrics_worker() {
    uint64_t done_key = 0;
    while (!g_stop_worker.load()) {
        if (g_lyr_wake) WaitForSingleObject(g_lyr_wake, 1500);
        else Sleep(500);
        if (g_stop_worker.load()) break;
        uint64_t req = g_lyr_req_key.load();
        if (req == 0 || req == done_key) continue;
        std::wstring t, a; double ds = 0.0;
        {
            std::lock_guard<std::mutex> lk(g_lyr_req_mtx);
            t = g_lyr_req_title; a = g_lyr_req_artist; ds = g_lyr_req_dur_s;
        }
        auto lines = fetch_lyrics_lrclib(t, a, ds);
        if (g_lyr_req_key.load() == req) {
            std::lock_guard<std::mutex> lk(g_lyr_mtx);
            g_lyr_key = req;
            g_lyrics = std::move(lines);
            done_key = req;
        }
    }
}
static std::wstring lyric_at_s(uint64_t key, double t_s) {
    std::lock_guard<std::mutex> lk(g_lyr_mtx);
    if (key == 0 || key != g_lyr_key || g_lyrics.empty()) return {};
    // Positive lead offset shows each verse slightly ahead of the vocal onset so it reads right on time!
    double adj_s = t_s + (cfg::get().media_lyrics_offset_ms / 1000.0);
    int idx = -1;
    for (int i = 0; i < (int)g_lyrics.size(); ++i) {
        if (g_lyrics[i].at_s <= adj_s) idx = i;
        else break;
    }
    return idx >= 0 ? g_lyrics[idx].text : std::wstring{};
}

static uint64_t hash_bytes(const std::vector<uint8_t> &b) {
    uint64_t h = 1469598103934665603ULL;
    size_t step = b.size() > 8192 ? (b.size() / 4096) : 1;
    for (size_t i = 0; i < b.size(); i += step) { h ^= (uint64_t)b[i]; h *= 1099511628211ULL; }
    h ^= (uint64_t)b.size(); h *= 1099511628211ULL;
    return h ? h : 1;
}

static std::vector<uint8_t> read_thumb(IRandomAccessStreamReference const &ref) {
    std::vector<uint8_t> out;
    if (!ref) return out;
    try {
        auto stream = ref.OpenReadAsync().get();
        if (!stream) return out;
        uint64_t sz = stream.Size();
        if (sz == 0 || sz > 8 * 1024 * 1024) return out;
        DataReader reader(stream.GetInputStreamAt(0));
        uint32_t loaded = reader.LoadAsync((uint32_t)sz).get();
        out.resize(loaded);
        if (loaded > 0) reader.ReadBytes(winrt::array_view<uint8_t>(out.data(), out.data() + loaded));
        reader.Close();
        stream.Close();
    } catch (...) {
        out.clear();
    }
    return out;
}

// Event-driven GSMTC worker with multi-player switching & transport capability flags (from fursonek/smooth media.rs).
static void gsmtc_worker() {
    init_apartment(apartment_type::multi_threaded);
    GlobalSystemMediaTransportControlsSessionManager mgr{ nullptr };
    GlobalSystemMediaTransportControlsSession watched{ nullptr };
    event_token mgr_cur_tok{}, mgr_list_tok{};
    event_token s_prop_tok{}, s_pb_tok{}, s_tl_tok{};
    bool mgr_hooked = false, sess_hooked = false;
    uint64_t last_thumb_key = 0;
    uint64_t thumb_gen = 0;
    uint64_t prev_thumb_hash = 0;
    uint64_t cur_thumb_hash = 0;
    std::wstring last_album;
    int thumb_retries = 0;
    double last_lyr_dur_s = 0.0;
    std::vector<uint8_t> cached_thumb;
    uint64_t prev_tl_key = 0;
    int64_t prev_raw_pos_t = -1;
    int64_t prev_last_upd_t = -1;
    int64_t prev_pos_ms = 0;
    double prev_synced_s = 0.0;
    bool prev_playing = false;

    auto unhook_sess = [&]() {
        if (sess_hooked && watched) {
            try { watched.MediaPropertiesChanged(s_prop_tok); } catch (...) {}
            try { watched.PlaybackInfoChanged(s_pb_tok); } catch (...) {}
            try { watched.TimelinePropertiesChanged(s_tl_tok); } catch (...) {}
        }
        watched = nullptr;
        sess_hooked = false;
    };

    while (!g_stop_worker.load()) {
        bool is_playing = false;
        try {
            if (!mgr) {
                mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
                mgr_hooked = false;
            }
            if (mgr && !mgr_hooked) {
                mgr_cur_tok = mgr.CurrentSessionChanged([](auto &&, auto &&) { wake_gsmtc(); });
                mgr_list_tok = mgr.SessionsChanged([](auto &&, auto &&) { wake_gsmtc(); });
                mgr_hooked = true;
            }

            std::vector<GlobalSystemMediaTransportControlsSession> all_sess;
            if (mgr) {
                auto list = mgr.GetSessions();
                for (uint32_t i = 0; i < list.Size(); ++i) all_sess.push_back(list.GetAt(i));
            }
            int cmd = g_pending_cmd.exchange(0);
            if (cmd == 5 && !all_sess.empty()) {
                int next_i = (g_selected_src.load() + 1) % (int)all_sess.size();
                g_selected_src.store(next_i);
                cmd = 0;
            }
            GlobalSystemMediaTransportControlsSession sess{ nullptr };
            int src_idx = 0;
            if (!all_sess.empty()) {
                int want = g_selected_src.load();
                if (want >= 0 && want < (int)all_sess.size()) {
                    sess = all_sess[want];
                    src_idx = want;
                } else {
                    sess = mgr.GetCurrentSession();
                    if (!sess) sess = all_sess[0];
                    g_selected_src.store(0);
                }
            }

            if (sess != watched) {
                unhook_sess();
                watched = sess;
                if (watched) {
                    try {
                        s_prop_tok = watched.MediaPropertiesChanged([](auto &&, auto &&) { wake_gsmtc(); });
                        s_pb_tok = watched.PlaybackInfoChanged([](auto &&, auto &&) { wake_gsmtc(); });
                        s_tl_tok = watched.TimelinePropertiesChanged([](auto &&, auto &&) { wake_gsmtc(); });
                        sess_hooked = true;
                    } catch (...) {}
                }
            }

            // Dispatch pending media commands directly to GSMTC
            if (cmd != 0 && sess) {
                if (cmd == 1) sess.TrySkipPreviousAsync().get();
                else if (cmd == 2) sess.TryTogglePlayPauseAsync().get();
                else if (cmd == 3) sess.TrySkipNextAsync().get();
                else if (cmd == 4) sess.TryChangePlaybackPositionAsync(g_pending_seek_ms.load() * 10000LL).get();
                else if (cmd == 6) {
                    bool cur_shuf = g_local_shuffle.load();
                    if (auto pb0 = sess.GetPlaybackInfo()) {
                        if (auto sh = pb0.IsShuffleActive()) cur_shuf = sh.Value();
                    }
                    bool want = !cur_shuf;
                    g_local_shuffle.store(want);
                    try { sess.TryChangeShuffleActiveAsync(want).get(); } catch (...) {}
                } else if (cmd == 7) {
                    using RM = winrt::Windows::Media::MediaPlaybackAutoRepeatMode;
                    int cur_rep = g_local_repeat.load();
                    if (auto pb0 = sess.GetPlaybackInfo()) {
                        if (auto rp = pb0.AutoRepeatMode()) {
                            if (rp.Value() == RM::List) cur_rep = 1;
                            else if (rp.Value() == RM::Track) cur_rep = 2;
                            else cur_rep = 0;
                        }
                    }
                    int nxt = (cur_rep + 1) % 3;
                    g_local_repeat.store(nxt);
                    RM rm = (nxt == 1) ? RM::List : ((nxt == 2) ? RM::Track : RM::None);
                    try { sess.TryChangeAutoRepeatModeAsync(rm).get(); } catch (...) {}
                }
            } else if (cmd != 0 && cmd <= 3) {
                INPUT inp[2] = {};
                WORD vk = cmd == 1 ? VK_MEDIA_PREV_TRACK : (cmd == 2 ? VK_MEDIA_PLAY_PAUSE : VK_MEDIA_NEXT_TRACK);
                inp[0].type = INPUT_KEYBOARD; inp[0].ki.wVk = vk;
                inp[1].type = INPUT_KEYBOARD; inp[1].ki.wVk = vk; inp[1].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(2, inp, sizeof(INPUT));
            }

            MediaSnap next;
            next.sources = (int)all_sess.size();
            next.source_idx = src_idx;
            if (sess) {
                auto props = sess.TryGetMediaPropertiesAsync().get();
                auto pb = sess.GetPlaybackInfo();
                auto tl = sess.GetTimelineProperties();
                next.available = true;
                next.app_id = sess.SourceAppUserModelId().c_str();
                next.title = props.Title().c_str();
                next.artist = props.Artist().c_str();
                next.playing = pb && (pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing);
                is_playing = next.playing;
                if (pb) {
                    if (auto ctrls = pb.Controls()) {
                        next.can_prev = ctrls.IsPreviousEnabled();
                        next.can_next = ctrls.IsNextEnabled();
                        next.can_seek = ctrls.IsPlaybackPositionEnabled();
                        next.can_shuffle = ctrls.IsShuffleEnabled();
                        next.can_repeat = ctrls.IsRepeatEnabled();
                    }
                    if (auto sh = pb.IsShuffleActive()) {
                        next.has_shuffle_state = true;
                        next.shuffle_active = sh.Value();
                        g_local_shuffle.store(next.shuffle_active);
                    } else {
                        next.shuffle_active = g_local_shuffle.load();
                    }
                    if (auto rp = pb.AutoRepeatMode()) {
                        using RM = winrt::Windows::Media::MediaPlaybackAutoRepeatMode;
                        next.repeat_mode = (rp.Value() == RM::List) ? 1 : ((rp.Value() == RM::Track) ? 2 : 0);
                        g_local_repeat.store(next.repeat_mode);
                    } else {
                        next.repeat_mode = g_local_repeat.load();
                    }
                }
                uint64_t tk = hash_key(next.title, next.artist);
                if (tl) {
                    int64_t start_t = tl.StartTime().count();
                    int64_t end_t = tl.EndTime().count();
                    int64_t pos_t = tl.Position().count();
                    int64_t upd_t = tl.LastUpdatedTime().time_since_epoch().count();
                    next.dur_ms = (end_t - start_t) / 10000LL;
                    int64_t raw_ms = std::clamp<int64_t>((pos_t - start_t) / 10000LL, 0, std::max<int64_t>(0, next.dur_ms));
                    // Compensate for elapsed time since the player wrote LastUpdatedTime (exact GSMTC spec!).
                    if (next.playing && upd_t > 0) {
                        FILETIME ft{}; GetSystemTimeAsFileTime(&ft);
                        int64_t now_100ns = ((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
                        int64_t age_ms = (now_100ns - upd_t) / 10000LL;
                        if (age_ms > 0 && age_ms < 300000LL)
                            raw_ms = std::clamp<int64_t>(raw_ms + age_ms, 0, std::max<int64_t>(0, next.dur_ms));
                    }
                    double now_s = ui::now_sec();
                    // Keep smooth monotonic clock when a player (e.g. Spotifast) repeats a stale Position/LastUpdatedTime while playing.
                    bool same_track = (tk == prev_tl_key);
                    bool stale = same_track && next.playing && prev_playing &&
                        (pos_t == prev_raw_pos_t) && (upd_t == prev_last_upd_t);
                    if (stale && prev_synced_s > 0.0) {
                        next.pos_ms = prev_pos_ms;
                        next.synced_s = prev_synced_s;
                    } else {
                        next.pos_ms = raw_ms;
                        next.synced_s = now_s;
                        prev_raw_pos_t = pos_t;
                        prev_last_upd_t = upd_t;
                        prev_pos_ms = raw_ms;
                        prev_synced_s = now_s;
                    }
                    prev_tl_key = tk;
                    prev_playing = next.playing;
                    if (next.dur_ms <= 0) next.can_seek = false;
                } else {
                    prev_tl_key = tk;
                    prev_playing = next.playing;
                }
                double cur_dur_s = next.dur_ms / 1000.0;
                std::wstring album = props.AlbumTitle().c_str();
                uint64_t lk_key = tk ^ (cur_dur_s > 10.0 ? 0x1ULL : 0x0ULL);
                bool track_changed = (tk != last_thumb_key);
                bool need_lyr = track_changed || (last_lyr_dur_s <= 0.0 && cur_dur_s > 10.0);
                if (track_changed) {
                    bool same_album = !album.empty() && album == last_album;
                    if (!same_album) {
                        prev_thumb_hash = cur_thumb_hash;
                        // Keep previous cached_thumb visible while polling for the new one
                        // so cover crossfades cleanly instead of flashing a blank placeholder!
                    } else {
                        prev_thumb_hash = 0;
                    }
                    last_album = album;
                    last_thumb_key = tk;
                    thumb_retries = 16; // Poll up to ~3.5s for Spotifast to swap stale thumbnail bytes!
                }
                if (thumb_retries > 0) {
                    auto bytes = read_thumb(props.Thumbnail());
                    uint64_t bh = bytes.empty() ? 0 : hash_bytes(bytes);
                    bool got_new = !bytes.empty() && (bh != prev_thumb_hash);
                    if (got_new) {
                        if (bh != cur_thumb_hash) {
                            cached_thumb = std::move(bytes);
                            cur_thumb_hash = bh;
                            ++thumb_gen;
                        }
                        thumb_retries = 0;
                    } else if (thumb_retries == 1 && !bytes.empty()) {
                        // Genuine same-cover across different album names: keep it and stop retrying.
                        cached_thumb = std::move(bytes);
                        cur_thumb_hash = bh;
                        ++thumb_gen;
                        thumb_retries = 0;
                    } else if (thumb_retries == 1 && bytes.empty()) {
                        // No thumbnail available at all after 3.5s: clear cleanly.
                        cached_thumb.clear();
                        cur_thumb_hash = 0;
                        ++thumb_gen;
                        thumb_retries = 0;
                    } else {
                        --thumb_retries;
                    }
                }
                if (need_lyr) {
                    // Queue synced lyrics fetch on track change (or retry once real duration arrives for exact match!)
                    {
                        std::lock_guard<std::mutex> lk(g_lyr_req_mtx);
                        g_lyr_req_title = next.title;
                        g_lyr_req_artist = next.artist;
                        g_lyr_req_dur_s = cur_dur_s;
                    }
                    last_lyr_dur_s = cur_dur_s;
                    g_lyr_req_key.store(lk_key);
                    wake_lyrics();
                }
                next.thumb = cached_thumb;
                next.thumb_key = cached_thumb.empty() ? 0 : thumb_gen;
                next.lyr_key = lk_key;
            } else {
                cached_thumb.clear();
                last_thumb_key = 0;
                thumb_retries = 0;
                ++thumb_gen;
                g_lyr_req_key.store(0);
            }
            {
                std::lock_guard<std::mutex> lk(g_snap_mtx);
                g_snap = std::move(next);
            }
        } catch (...) {}
        // Retry quickly while waiting for a fresh (non-stale) album cover after track skip; otherwise low-CPU event wait.
        DWORD wait_ms = (thumb_retries <= 0) ? (is_playing ? 2500 : 12000) : 220;
        if (g_gsmtc_wake) WaitForSingleObject(g_gsmtc_wake, wait_ms);
        else Sleep(wait_ms);
    }
    unhook_sess();
    if (mgr_hooked && mgr) {
        try { mgr.CurrentSessionChanged(mgr_cur_tok); } catch (...) {}
        try { mgr.SessionsChanged(mgr_list_tok); } catch (...) {}
    }
    uninit_apartment();
}

// Real 512-point radix-2 FFT over live WASAPI system loopback audio.
static constexpr int FFT_N = 512;
static constexpr float kPi = 3.14159265358979f;

static void compute_fft(std::array<std::complex<float>, FFT_N> &x) {
    // Bit-reversal permutation
    for (int i = 1, j = 0; i < FFT_N; ++i) {
        int bit = FFT_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    for (int len = 2; len <= FFT_N; len <<= 1) {
        float ang = -2.0f * kPi / (float)len;
        std::complex<float> wlen(cosf(ang), sinf(ang));
        for (int i = 0; i < FFT_N; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (int j = 0; j < len / 2; ++j) {
                auto u = x[i + j];
                auto v = x[i + j + len / 2] * w;
                x[i + j] = u + v;
                x[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

struct VisNotify : IMMNotificationClient {
    LONG refs = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (riid == IID_IUnknown || riid == __uuidof(IMMNotificationClient)) { *ppv = this; AddRef(); return S_OK; }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { return InterlockedDecrement(&refs); }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && (role == eMultimedia || role == eConsole)) {
            g_vis_dev_changed.store(true);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

enum class SampleFmt { Float32, Pcm16, Pcm24, Pcm32, Unsupported };

static SampleFmt detect_sample_fmt(const WAVEFORMATEX *fmt) {
    if (!fmt) return SampleFmt::Unsupported;
    static const GUID kSubFloat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
    static const GUID kSubPcm   = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
    if (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && fmt->wBitsPerSample == 32) return SampleFmt::Float32;
    if (fmt->wFormatTag == WAVE_FORMAT_PCM) {
        if (fmt->wBitsPerSample == 16) return SampleFmt::Pcm16;
        if (fmt->wBitsPerSample == 24) return SampleFmt::Pcm24;
        if (fmt->wBitsPerSample == 32) return SampleFmt::Pcm32;
    }
    if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && fmt->cbSize >= 22) {
        const auto *ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(fmt);
        if (IsEqualGUID(ext->SubFormat, kSubFloat) && fmt->wBitsPerSample == 32) return SampleFmt::Float32;
        if (IsEqualGUID(ext->SubFormat, kSubPcm)) {
            if (fmt->wBitsPerSample == 16) return SampleFmt::Pcm16;
            if (fmt->wBitsPerSample == 24) return SampleFmt::Pcm24;
            if (fmt->wBitsPerSample == 32) return SampleFmt::Pcm32;
        }
    }
    return SampleFmt::Unsupported;
}

// Follow-the-audio-output selector (ported from fursonek/smooth audio.rs):
// Ranks endpoints by active session belonging to the media player, default with signal, then loudest peak.
static float endpoint_peak(IMMDevice *d) {
    float p = 0.0f;
    IAudioMeterInformation *m = nullptr;
    if (d && SUCCEEDED(d->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, (void **)&m)) && m) {
        m->GetPeakValue(&p);
        m->Release();
    }
    return p;
}
static bool endpoint_has_app(IMMDevice *d, const std::wstring &app_low) {
    if (!d || app_low.empty()) return false;
    bool hit = false;
    IAudioSessionManager2 *mgr = nullptr;
    if (SUCCEEDED(d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void **)&mgr)) && mgr) {
        IAudioSessionEnumerator *se = nullptr;
        if (SUCCEEDED(mgr->GetSessionEnumerator(&se)) && se) {
            int cnt = 0; se->GetCount(&cnt);
            for (int i = 0; i < cnt && !hit; ++i) {
                IAudioSessionControl *c = nullptr;
                if (FAILED(se->GetSession(i, &c)) || !c) continue;
                AudioSessionState st = AudioSessionStateInactive;
                c->GetState(&st);
                if (st == AudioSessionStateActive) {
                    IAudioSessionControl2 *c2 = nullptr; DWORD pid = 0;
                    if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2))) && c2) { c2->GetProcessId(&pid); c2->Release(); }
                    if (pid != 0) {
                        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                        if (hp) {
                            wchar_t path[MAX_PATH]{}; DWORD sz = MAX_PATH;
                            if (QueryFullProcessImageNameW(hp, 0, path, &sz)) {
                                std::wstring low = lower_w(path);
                                auto sl = low.rfind(L'\\');
                                std::wstring exe = sl != std::wstring::npos ? low.substr(sl + 1) : low;
                                auto dot = exe.rfind(L'.');
                                if (dot != std::wstring::npos) exe.resize(dot);
                                if (exe.size() >= 3 && app_low.find(exe) != std::wstring::npos) hit = true;
                            }
                            CloseHandle(hp);
                        }
                    }
                }
                c->Release();
            }
            se->Release();
        }
        mgr->Release();
    }
    return hit;
}
static IMMDevice *pick_best_render_endpoint(IMMDeviceEnumerator *en, std::wstring &out_id) {
    out_id.clear();
    if (!en) return nullptr;
    std::wstring app_low;
    {
        std::lock_guard<std::mutex> lk(g_snap_mtx);
        if (g_snap.playing) app_low = lower_w(g_snap.app_id);
    }
    IMMDevice *def = nullptr;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &def)) || !def) {
        if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &def)) || !def) return nullptr;
    }
    std::wstring def_id;
    LPWSTR dw = nullptr;
    if (SUCCEEDED(def->GetId(&dw)) && dw) { def_id = dw; CoTaskMemFree(dw); }

    auto make_rank = [&](IMMDevice *d, bool is_def) -> std::tuple<int, int, float> {
        float pk = endpoint_peak(d);
        return { endpoint_has_app(d, app_low) ? 1 : 0, (is_def && pk > 0.0005f) ? 1 : 0, pk };
    };
    IMMDevice *best = def;
    std::wstring best_id = def_id;
    auto best_r = make_rank(def, true);

    IMMDeviceCollection *coll = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &coll)) && coll) {
        UINT cnt = 0; coll->GetCount(&cnt);
        for (UINT i = 0; i < cnt; ++i) {
            IMMDevice *d = nullptr;
            if (FAILED(coll->Item(i, &d)) || !d) continue;
            LPWSTR wid = nullptr;
            std::wstring id;
            if (SUCCEEDED(d->GetId(&wid)) && wid) { id = wid; CoTaskMemFree(wid); }
            if (id != def_id) {
                auto r = make_rank(d, false);
                if (r > best_r) {
                    if (best != d) best->Release();
                    best = d; best_id = id; best_r = r;
                    continue;
                }
            }
            d->Release();
        }
        coll->Release();
    }
    out_id = best_id;
    return best;
}

// Ignore silent channels when downmixing (virtual 7.1 headsets keep music on 2/8 channels!).
static inline float downmix_ignore_silent(const float *frame, int channels) {
    float sum = 0.0f;
    int loud = 0;
    for (int c = 0; c < channels; ++c) {
        float s = frame[c];
        if (s != 0.0f) { sum += s; ++loud; }
    }
    int denom = std::max(loud, std::min(channels, 2));
    return denom > 0 ? sum / (float)denom : 0.0f;
}

static void visualizer_worker() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator *en = nullptr;
    VisNotify notify;
    bool registered = false;

    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) && en) {
        registered = SUCCEEDED(en->RegisterEndpointNotificationCallback(&notify));
    }

    // Precompute Hann window
    std::array<float, FFT_N> hann{};
    for (int i = 0; i < FFT_N; ++i) hann[i] = 0.5f * (1.0f - cosf(2.0f * kPi * i / (FFT_N - 1)));

    // 16 logarithmic frequency bands (Hz): sub-bass -> air/treble
    static constexpr float kBandEdges[VIS_BARS + 1] = {
        40.0f, 65.0f, 100.0f, 155.0f, 235.0f, 355.0f, 530.0f, 790.0f, 1180.0f, 1750.0f, 2600.0f, 3850.0f, 5600.0f, 8000.0f, 11000.0f, 14500.0f, 18000.0f
    };
    // Per-band dB normalization (ported from fursonek/smooth audio.rs):
    // SPAN = 22 dB dynamic range, FAINT = -38 dB floor so quiet noise stays quiet.
    static constexpr float kSilenceDb = -120.0f;
    static constexpr float kSpanDb = 22.0f;
    static constexpr float kFaintDb = -38.0f;

    while (en && !g_stop_worker.load()) {
        if (g_vis_paused.load()) {
            {
                std::lock_guard<std::mutex> lk(g_bands_mtx);
                g_target_bands.fill(0.0f);
            }
            Sleep(150);
            continue;
        }

        // Clear flag before opening so any switch during init triggers a reopen.
        g_vis_dev_changed.store(false);

        std::wstring cur_dev_id;
        IMMDevice *dev = pick_best_render_endpoint(en, cur_dev_id);
        IAudioClient *ac = nullptr;
        IAudioCaptureClient *cap = nullptr;
        WAVEFORMATEX *fmt = nullptr;

        bool ready = dev &&
            SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void **)&ac)) && ac &&
            SUCCEEDED(ac->GetMixFormat(&fmt)) && fmt &&
            SUCCEEDED(ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 400000, 0, fmt, nullptr)) &&
            SUCCEEDED(ac->GetService(IID_PPV_ARGS(&cap))) && cap;

        SampleFmt sfmt = ready ? detect_sample_fmt(fmt) : SampleFmt::Unsupported;
        if (ready && sfmt != SampleFmt::Unsupported) {
            const int channels = std::max<int>(1, fmt->nChannels);
            const float sr = (float)std::max<DWORD>(8000, fmt->nSamplesPerSec);

            std::array<float, FFT_N> ring{};
            int ring_pos = 0;
            std::array<float, VIS_BARS> band_top{};
            band_top.fill(kFaintDb);
            std::array<float, VIS_BARS> dance_out{};
            int quiet_ticks = 0;
            std::array<std::complex<float>, FFT_N> buf{};
            std::vector<float> tmp_frame((size_t)channels, 0.0f);

            bool running = SUCCEEDED(ac->Start());
            while (!g_stop_worker.load() && running) {
                if (g_vis_dev_changed.load()) break;

                if (g_vis_paused.load()) {
                    ac->Stop();
                    {
                        std::lock_guard<std::mutex> lk(g_bands_mtx);
                        g_target_bands.fill(0.0f);
                    }
                    while (!g_stop_worker.load() && g_vis_paused.load()) Sleep(150);
                    if (g_stop_worker.load() || g_vis_dev_changed.load()) break;
                    if (FAILED(ac->Start())) break;
                    continue;
                }

                UINT32 pkt = 0;
                HRESULT nhr = cap->GetNextPacketSize(&pkt);
                if (FAILED(nhr)) break;

                bool got_audio = false;
                bool device_err = false;
                while (pkt > 0) {
                    BYTE *data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    if (FAILED(cap->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) {
                        device_err = true;
                        break;
                    }
                    if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                        for (UINT32 f = 0; f < frames; ++f) {
                            ring[ring_pos] = 0.0f;
                            ring_pos = (ring_pos + 1) % FFT_N;
                        }
                    } else if (sfmt == SampleFmt::Float32) {
                        const float *pf = reinterpret_cast<const float *>(data);
                        for (UINT32 f = 0; f < frames; ++f) {
                            ring[ring_pos] = downmix_ignore_silent(pf + (size_t)f * channels, channels);
                            ring_pos = (ring_pos + 1) % FFT_N;
                        }
                        if (frames > 0) got_audio = true;
                    } else if (sfmt == SampleFmt::Pcm16) {
                        const int16_t *pi = reinterpret_cast<const int16_t *>(data);
                        for (UINT32 f = 0; f < frames; ++f) {
                            for (int c = 0; c < channels; ++c) tmp_frame[c] = pi[f * channels + c] / 32768.0f;
                            ring[ring_pos] = downmix_ignore_silent(tmp_frame.data(), channels);
                            ring_pos = (ring_pos + 1) % FFT_N;
                        }
                        if (frames > 0) got_audio = true;
                    } else if (sfmt == SampleFmt::Pcm24) {
                        for (UINT32 f = 0; f < frames; ++f) {
                            for (int c = 0; c < channels; ++c) {
                                size_t idx = (size_t)(f * channels + c) * 3;
                                int32_t s = ((int32_t)data[idx] << 8) | ((int32_t)data[idx + 1] << 16) | ((int32_t)data[idx + 2] << 24);
                                tmp_frame[c] = (float)s / 2147483648.0f;
                            }
                            ring[ring_pos] = downmix_ignore_silent(tmp_frame.data(), channels);
                            ring_pos = (ring_pos + 1) % FFT_N;
                        }
                        if (frames > 0) got_audio = true;
                    } else if (sfmt == SampleFmt::Pcm32) {
                        const int32_t *pi = reinterpret_cast<const int32_t *>(data);
                        for (UINT32 f = 0; f < frames; ++f) {
                            for (int c = 0; c < channels; ++c) tmp_frame[c] = (float)pi[f * channels + c] / 2147483648.0f;
                            ring[ring_pos] = downmix_ignore_silent(tmp_frame.data(), channels);
                            ring_pos = (ring_pos + 1) % FFT_N;
                        }
                        if (frames > 0) got_audio = true;
                    }
                    cap->ReleaseBuffer(frames);
                    if (FAILED(cap->GetNextPacketSize(&pkt))) {
                        device_err = true;
                        break;
                    }
                }
                if (device_err) break;

                std::array<float, VIS_BARS> db{};
                if (got_audio) {
                    for (int i = 0; i < FFT_N; ++i) {
                        float s = ring[(ring_pos + i) % FFT_N] * hann[i];
                        buf[i] = std::complex<float>(s, 0.0f);
                    }
                    compute_fft(buf);
                    for (int b = 0; b < VIS_BARS; ++b) {
                        int k0 = std::clamp((int)floorf(kBandEdges[b] * FFT_N / sr), 1, FFT_N / 2 - 1);
                        int k1 = std::clamp((int)ceilf(kBandEdges[b + 1] * FFT_N / sr), k0 + 1, FFT_N / 2);
                        float peak = 0.0f;
                        for (int k = k0; k < k1; ++k) peak = std::max(peak, std::abs(buf[k]));
                        peak /= (FFT_N * 0.25f);
                        float lifted = peak * (1.0f + (float)b * 0.55f);
                        db[b] = 20.0f * log10f(std::max(lifted, 1e-6f));
                    }
                } else {
                    db.fill(kSilenceDb);
                }

                // Per-band running peak (80% own + 20% global loudest), slow decay (-0.08 dB/tick @ ~60Hz)
                float loudest = kFaintDb;
                for (int b = 0; b < VIS_BARS; ++b) {
                    band_top[b] = std::max({ band_top[b] - 0.055f, db[b], kFaintDb });
                    loudest = std::max(loudest, band_top[b]);
                }
                bool any_on = false;
                for (int b = 0; b < VIS_BARS; ++b) {
                    float top = band_top[b] * 0.8f + loudest * 0.2f;
                    float now_v = std::clamp((db[b] - top) / kSpanDb + 1.0f, 0.0f, 1.0f);
                    dance_out[b] = now_v > dance_out[b]
                        ? dance_out[b] + (now_v - dance_out[b]) * 0.65f
                        : dance_out[b] * 0.72f + now_v * 0.28f;
                    if (dance_out[b] >= 0.01f) any_on = true;
                }
                if (!any_on) {
                    dance_out.fill(0.0f);
                    ++quiet_ticks;
                } else {
                    quiet_ticks = 0;
                }
                if (quiet_ticks <= 2) {
                    std::lock_guard<std::mutex> lk(g_bands_mtx);
                    g_target_bands = dance_out;
                }
                // Nothing to hear for ~2s: check if music is now playing on another endpoint!
                if (quiet_ticks > 0 && quiet_ticks % 120 == 0) {
                    std::wstring check_id;
                    IMMDevice *other = pick_best_render_endpoint(en, check_id);
                    if (other) other->Release();
                    if (!check_id.empty() && check_id != cur_dev_id) break;
                }
                Sleep(14);
            }
            if (running) ac->Stop();
        }

        if (fmt) CoTaskMemFree(fmt);
        if (cap) cap->Release();
        if (ac) ac->Release();
        if (dev) dev->Release();

        if (!g_stop_worker.load()) {
            Sleep(g_vis_dev_changed.load() ? 60 : 220);
        }
    }

    if (en) {
        if (registered) en->UnregisterEndpointNotificationCallback(&notify);
        en->Release();
    }
    CoUninitialize();
}

static std::wstring fmt_time(int64_t ms) {
    int64_t sec = std::max<int64_t>(0, ms / 1000);
    int64_t m = sec / 60, s = sec % 60;
    wchar_t b[32]; swprintf_s(b, L"%lld:%02lld", m, s); return b;
}

// ---------- Local persisted Favorites ("Me gusta" / Heart) ----------
static std::unordered_set<std::wstring> g_liked_tracks;
static bool g_liked_loaded = false;

static std::wstring liked_file_path() {
    std::wstring d = cfg::dir_path();
    return d.empty() ? L"" : (d + L"\\liked.txt");
}
static std::wstring make_track_id(const std::wstring &title, const std::wstring &artist) {
    return lower_w(trim_w(title)) + L"\t" + lower_w(trim_w(artist));
}
static void ensure_liked_loaded() {
    if (g_liked_loaded) return;
    g_liked_loaded = true;
    std::wstring p = liked_file_path();
    if (p.empty()) return;
    HANDLE hf = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz{};
    if (GetFileSizeEx(hf, &sz) && sz.QuadPart > 0 && sz.QuadPart < 2 * 1024 * 1024) {
        std::string buf((size_t)sz.QuadPart, '\0');
        DWORD rd = 0;
        if (ReadFile(hf, buf.data(), (DWORD)buf.size(), &rd, nullptr)) {
            buf.resize(rd);
            std::wstringstream ss(w_from_utf8(buf));
            std::wstring line;
            while (std::getline(ss, line)) {
                if (!line.empty() && line.back() == L'\r') line.pop_back();
                if (!line.empty()) g_liked_tracks.insert(line);
            }
        }
    }
    CloseHandle(hf);
}
static void save_liked_tracks() {
    std::wstring p = liked_file_path();
    if (p.empty()) return;
    std::string out;
    for (const auto &k : g_liked_tracks) {
        out += utf8_from_w(k);
        out.push_back('\n');
    }
    std::wstring tmp = p + L".tmp";
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    BOOL ok = WriteFile(hf, out.data(), (DWORD)out.size(), &wr, nullptr);
    CloseHandle(hf);
    if (ok) MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    else DeleteFileW(tmp.c_str());
}
static bool is_track_liked(const std::wstring &title, const std::wstring &artist) {
    if (title.empty()) return false;
    ensure_liked_loaded();
    return g_liked_tracks.count(make_track_id(title, artist)) > 0;
}
static bool toggle_track_liked(const std::wstring &title, const std::wstring &artist) {
    if (title.empty()) return false;
    ensure_liked_loaded();
    std::wstring id = make_track_id(title, artist);
    bool liked = false;
    if (g_liked_tracks.count(id)) g_liked_tracks.erase(id);
    else { g_liked_tracks.insert(id); liked = true; }
    save_liked_tracks();
    return liked;
}

// ---------- Taskbar Interactive Controls & Hitboxes ----------
struct TbHit {
    int id = 0; // 1=shuffle, 2=prev, 3=play, 4=next, 5=repeat, 6=like, 10=seekbar
    RECT rc{};
};
static std::vector<TbHit> g_tb_hits;
static RECT g_tb_seek_rc{};
static bool g_tb_has_seek = false;
static bool g_tb_drag_seek = false;
static float g_tb_drag_ratio = 0.0f;
static int g_tb_hover_id = 0;
static ui::Spring g_tb_like_pulse = ui::Spring::bounce(1.0f);
static ui::Spring g_tb_play_pulse = ui::Spring::bounce(1.0f);

static std::vector<int> tb_enabled_buttons(const cfg::Settings &sc) {
    std::vector<int> b;
    if (!sc.media_tb_show_controls) return b;
    bool seen[7] = {};
    auto try_add = [&](char ch) {
        int id = 0; bool en = false;
        if (ch == 'S') { id = 1; en = sc.media_tb_btn_shuffle; }
        else if (ch == 'P') { id = 2; en = sc.media_tb_btn_prev; }
        else if (ch == 'K') { id = 3; en = sc.media_tb_btn_play; }
        else if (ch == 'N') { id = 4; en = sc.media_tb_btn_next; }
        else if (ch == 'R') { id = 5; en = sc.media_tb_btn_repeat; }
        else if (ch == 'L') { id = 6; en = sc.media_tb_btn_like; }
        if (id > 0 && en && !seen[id]) { seen[id] = true; b.push_back(id); }
    };
    for (char c : sc.media_tb_btn_order) try_add((char)toupper((unsigned char)c));
    for (char c : std::string("SPKNRL")) try_add(c);
    return b;
}

struct TbDeckMetrics {
    std::vector<int> btns;
    float btn_w = 22.0f;
    float btn_gap = 2.0f;
    float btns_w = 0.0f;
    float time_col_w = 32.0f;
    float prog_w = 0.0f;
    float bar_w = 136.0f;
    float deck_w = 0.0f;
    bool has_deck = false;
    bool stacked = true;
    bool stacked_inv = false;
    bool edge_bar = false;
    bool top_bar = false;
};

static TbDeckMetrics measure_tb_deck(const cfg::Settings &sc) {
    TbDeckMetrics m;
    m.btns = tb_enabled_buttons(sc);
    m.btn_w = (float)std::clamp(sc.media_tb_btn_box_w, 16, 36);
    m.btn_gap = (float)std::clamp(sc.media_tb_btn_gap, 0, 12);
    m.bar_w = (float)std::clamp(sc.media_tb_progress_width, 44, 280);
    m.time_col_w = std::clamp(sc.media_tb_time_size * 3.15f, 26.0f, 44.0f);
    if (!m.btns.empty()) {
        m.btns_w = (float)m.btns.size() * m.btn_w + (float)(m.btns.size() - 1) * m.btn_gap;
    }
    bool show_p = sc.media_tb_show_progress;
    bool show_t = sc.media_tb_show_time;
    m.top_bar = (sc.media_tb_progress_style == "top");
    m.edge_bar = m.top_bar || (sc.media_tb_progress_style == "bottom");
    m.stacked_inv = (sc.media_tb_progress_style == "stacked-inv");
    m.stacked = m.stacked_inv || (sc.media_tb_progress_style == "stacked");

    if (m.edge_bar) {
        float time_w = show_t ? (m.time_col_w * 2.15f) : 0.0f;
        m.prog_w = time_w;
        m.deck_w = m.btns_w + (m.btns_w > 0 && time_w > 0 ? 8.0f : 0.0f) + time_w;
    } else {
        if (show_p && show_t) m.prog_w = m.time_col_w + 5.0f + m.bar_w + 5.0f + m.time_col_w;
        else if (show_p) m.prog_w = m.bar_w;
        else if (show_t) m.prog_w = m.time_col_w * 2.15f;

        if (m.stacked) {
            m.deck_w = std::max(m.btns_w, m.prog_w);
        } else {
            m.deck_w = m.btns_w + (m.btns_w > 0 && m.prog_w > 0 ? 10.0f : 0.0f) + m.prog_w;
        }
    }
    m.has_deck = (m.deck_w > 0.0f);
    return m;
}

// ---------- UI State ----------
static ui::D2DEngine g_eng;
static ui::Surface g_surf, g_tb_surf;
static ui::Theme g_theme;
static HHOOK g_hook = nullptr;
static int g_base_x = 0, g_base_y = 0;
static bool g_visible = false, g_closing = false, g_tb_shown = false, g_tb_hover = false;
static bool g_drag_seek = false;
static float g_drag_ratio = 0.0f;
static int g_hover_ctrl = 0; // 1=prev,2=play,3=next
static double g_last_t = 0.0;
static ULONGLONG g_last_input_ms = 0;
static UINT g_frame_ms = 16;
static int g_last_win_y = -99999, g_last_alpha = -1;
static bool g_tb_fs_hidden = false;
static float g_vis[VIS_BARS] = {};
static float g_vis_peak[VIS_BARS] = {};
static int g_tb_w = 220;
static int g_tb_h = TB_H;

static ui::FluentTransition g_open_tr;
static ui::Spring g_hover_x = ui::Spring::follow(224.0f);
static ui::Spring g_hover_a = ui::Spring::feedback(0.0f);
static ui::Spring g_play_pulse = ui::Spring::bounce(1.0f);
static ui::Spring g_pop_h = ui::Spring::emerge((float)MED_H);
static ui::Spring g_verse_p = ui::Spring::omega_zeta(1.0f, 28.0f, 0.94f);
static ui::Spring g_tb_verse_p = ui::Spring::omega_zeta(1.0f, 28.0f, 0.94f);
static std::wstring g_cur_lyric;
static std::wstring g_tb_lyric;
static ULONGLONG g_last_theme_ms = 0;
static int g_last_win_h = -1;
static int g_bottom_anchor_y = 0;
static bool g_dock_top = false;

static int compute_tb_width(bool media_available) {
    const auto &sc = cfg::get();
    bool show_lyr = media_available && sc.media_lyrics_mode == "left";
    float lyr_w = (float)std::clamp(sc.media_lyrics_width, 100, 280);
    float left_part = show_lyr ? (lyr_w + 10.0f) : 0.0f;
    auto dm = measure_tb_deck(sc);
    bool show_cover = sc.media_tb_show_cover;
    bool show_title = sc.media_tb_show_title;
    if (!show_cover && !show_title && !dm.has_deck && !sc.media_show_wave) show_title = true;

    float tb_h = (float)std::clamp(sc.media_tb_height, 28, 46);
    float cov_sz = std::min((float)std::clamp(sc.media_tb_cover_size, 18, 40), tb_h - 4.0f);
    float pad_x = (float)std::clamp(sc.media_tb_padding_x, 2, 18);
    float gap = (float)std::clamp(sc.media_tb_section_gap, 4, 20);

    float total = pad_x + left_part;
    bool prev_el = false;
    if (show_cover) { total += cov_sz; prev_el = true; }
    if (show_title) {
        if (prev_el) total += gap;
        total += (float)std::clamp(sc.media_title_max_w, 100, 420);
        prev_el = true;
    }
    if (dm.has_deck) {
        if (prev_el) total += gap;
        total += dm.deck_w;
        prev_el = true;
    }
    bool wave_inline = sc.media_show_wave && (sc.media_wave_pos != "behind");
    float wave_w = wave_inline ? (float)std::clamp(sc.media_wave_width, 32, 120) : 0.0f;
    if (wave_inline) {
        if (prev_el) total += gap;
        total += wave_w;
    }
    total += pad_x;
    // Rock-solid constant width whenever a player is active -> ZERO SetWindowPos jump/flicker on track skips!
    return std::max(56, (int)ceilf(total));
}

static void layout_taskbar(int w, int h) {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!taskbar || !g_tb_hwnd) return;
    if (cfg::get().media_hide_fullscreen && ui::is_fullscreen_on(taskbar)) {
        if (g_tb_shown) {
            ShowWindow(g_tb_hwnd, SW_HIDE);
            g_tb_shown = false;
        }
        return;
    }
    if (GetWindowLongPtrW(g_tb_hwnd, GWLP_HWNDPARENT) != (LONG_PTR)taskbar)
        SetWindowLongPtrW(g_tb_hwnd, GWLP_HWNDPARENT, (LONG_PTR)taskbar);
    RECT tr{}; if (!GetWindowRect(taskbar, &tr)) return;
    int x = tr.right - w - 12;
    HWND tray = FindWindowExW(taskbar, nullptr, L"TrayNotifyWnd", nullptr);
    if (tray) { RECT rr{}; if (GetWindowRect(tray, &rr) && rr.left > tr.left) x = rr.left - w - 6; }
    if (x < tr.left) x = tr.left;
    int y = tr.top + ((tr.bottom - tr.top) - h) / 2;
    RECT cur{};
    if (!g_tb_shown || !GetWindowRect(g_tb_hwnd, &cur) || cur.left != x || cur.top != y || (cur.right - cur.left) != w || (cur.bottom - cur.top) != h) {
        SetWindowPos(g_tb_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        g_tb_shown = true;
        g_tb_w = w;
        g_tb_h = h;
    } else {
        bool above = false; int steps = 0;
        HWND hw = GetWindow(taskbar, GW_HWNDPREV);
        while (hw && steps < 256) { if (hw == g_tb_hwnd) { above = true; break; } hw = GetWindow(hw, GW_HWNDPREV); ++steps; }
        if (!above) SetWindowPos(g_tb_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static MediaSnap get_snap() {
    std::lock_guard<std::mutex> lk(g_snap_mtx);
    return g_snap;
}

static float g_tb_ac_r = 0.0f, g_tb_ac_g = 0.47f, g_tb_ac_b = 0.83f;
static bool g_tb_ac_init = false;
static ui::Spring g_tb_meta_p = ui::Spring::critical(1.0f, 18.0f);
static ui::Spring g_tb_text_w = ui::Spring::follow(120.0f);
static bool g_tb_tw_init = false;
static uint64_t g_tb_last_track = 0;
static float g_tb_visual_left = 0.0f; // Live right-anchored cluster left edge (for popup alignment!)
// Cached DirectWrite measurements (avoids CreateTextLayout every frame!)
static std::wstring g_c_title, g_c_artist, g_c_lyr;
static int g_c_tsz = 0, g_c_asz = 0;
static bool g_c_show_art = true;
static float g_c_tw = 120.0f, g_c_lyr_w = 0.0f;
static bool g_c_lyr_multi = false;
static float g_c_last_lyr_box = -1.0f;
static ULONGLONG g_last_layout_ms = 0;
static int g_last_tb_w = 0, g_last_tb_h = 0;

static void render_taskbar(float dt) {
    ULONGLONG now_ms = GetTickCount64();
    if (now_ms - g_last_theme_ms > 500) {
        g_theme.refresh();
        g_last_theme_ms = now_ms;
    }
    auto snap = get_snap();
    double now_s = ui::now_sec();
    int64_t cur_ms = live_pos_ms(snap, now_s);
    uint64_t tk = snap.available ? hash_key(snap.title, snap.artist) : 0;
    if (tk != g_tb_last_track) {
        g_tb_last_track = tk;
        g_tb_meta_p.snap(0.0f);
        g_tb_meta_p.target = 1.0f;
        g_tb_lyric.clear();
        g_tb_verse_p.snap(0.0f);
    }
    g_tb_meta_p.step_norm(dt);
    float meta_a = std::clamp(g_tb_meta_p.value, 0.0f, 1.0f);

    const auto &sc = cfg::get();
    bool show_tb_lyr = snap.available && snap.playing && sc.media_lyrics_mode == "left";
    std::wstring cur_lyr_all = snap.available ? lyric_at_s(snap.lyr_key, cur_ms / 1000.0) : std::wstring{};
    std::wstring lyr = show_tb_lyr ? cur_lyr_all : std::wstring{};
    if (lyr != g_tb_lyric) {
        g_tb_lyric = lyr;
        g_tb_verse_p.snap(0.0f);
        g_tb_verse_p.target = 1.0f;
    }
    g_tb_verse_p.step_norm(dt);
    float lyr_vp = std::clamp(g_tb_verse_p.value, 0.0f, 1.0f);

    // Export local-only now-playing snapshot so Settings live preview renders the actual song!
    ui::save_now_playing(snap.available, snap.playing, cur_ms, snap.dur_ms, snap.thumb_key,
                         snap.title, snap.artist, cur_lyr_all, snap.thumb);

    int tb_w = compute_tb_width(snap.available);
    int tb_h = std::clamp(sc.media_tb_height, 28, 46);
    if (tb_w != g_last_tb_w || tb_h != g_last_tb_h || now_ms - g_last_layout_ms > 250) {
        layout_taskbar(tb_w, tb_h);
        g_last_tb_w = tb_w;
        g_last_tb_h = tb_h;
        g_last_layout_ms = now_ms;
    }
    g_tb_surf.resize(tb_w, tb_h);
    POINT pt; GetCursorPos(&pt); RECT rc{};
    g_tb_hover = GetWindowRect(g_tb_hwnd, &rc) && PtInRect(&rc, pt);
    if (!g_tb_hover && !g_tb_drag_seek) g_tb_hover_id = 0;

    g_tb_like_pulse.step_norm(dt);
    g_tb_play_pulse.step_norm(dt);

    std::array<float, VIS_BARS> tb{};
    {
        std::lock_guard<std::mutex> lk(g_bands_mtx);
        tb = g_target_bands;
    }
    bool active = snap.available && snap.playing;
    for (int i = 0; i < VIS_BARS; ++i) {
        float target = active ? tb[i] : 0.0f;
        float speed = target > g_vis[i] ? 28.0f : 10.0f;
        g_vis[i] += (target - g_vis[i]) * (1.0f - expf(-dt * speed));
        if (g_vis[i] >= g_vis_peak[i]) g_vis_peak[i] = g_vis[i];
        else g_vis_peak[i] = std::max(g_vis[i], g_vis_peak[i] - dt * 0.55f);
    }

    if (!g_tb_surf.begin()) return;
    g_tb_surf.clear(0, 0, 0, 0);
    g_tb_hits.clear();
    g_tb_has_seek = false;

    g_tb_surf.update_art(snap.thumb, snap.thumb_key);
    if (sc.media_art_crossfade) g_tb_surf.step_art_fade(dt);
    else g_tb_surf.art_fade = 1.0f;
    if (g_tb_surf.has_dom) ui::save_shared_accent(g_tb_surf.dom_r, g_tb_surf.dom_g, g_tb_surf.dom_b);

    bool tb_dark = g_theme.taskbar_dark;
    float tgt_r = g_theme.ar, tgt_g = g_theme.ag, tgt_b = g_theme.ab;
    if (sc.accent_mode == "album-shared") {
        g_tb_surf.art_accent(tb_dark, g_theme.ar, g_theme.ag, g_theme.ab, tgt_r, tgt_g, tgt_b);
    } else {
        ui::ensure_accent_contrast(tb_dark, tgt_r, tgt_g, tgt_b);
    }
    float ck = 1.0f - expf(-std::clamp(dt, 0.001f, 0.050f) * 8.0f);
    if (!g_tb_ac_init) { g_tb_ac_r = tgt_r; g_tb_ac_g = tgt_g; g_tb_ac_b = tgt_b; g_tb_ac_init = true; }
    else { g_tb_ac_r += (tgt_r - g_tb_ac_r) * ck; g_tb_ac_g += (tgt_g - g_tb_ac_g) * ck; g_tb_ac_b += (tgt_b - g_tb_ac_b) * ck; }
    float ac_r = g_tb_ac_r, ac_g = g_tb_ac_g, ac_b = g_tb_ac_b;

    float fg = tb_dark ? 1.0f : 0.08f;
    float sec_a = tb_dark ? 0.62f : 0.56f;
    float alb_r = ac_r, alb_g = ac_g, alb_b = ac_b;
    g_tb_surf.art_accent(tb_dark, g_theme.win_ar, g_theme.win_ag, g_theme.win_ab, alb_r, alb_g, alb_b);
    float win_r = g_theme.win_ar, win_g = g_theme.win_ag, win_b = g_theme.win_ab;
    ui::ensure_accent_contrast(tb_dark, win_r, win_g, win_b);

    auto resolve_col = [&](const std::string &mode, const std::string &hex,
                           float def_r, float def_g, float def_b,
                           float &or_, float &og, float &ob) {
        if (mode == "global" || mode == "accent") { or_ = ac_r; og = ac_g; ob = ac_b; return; }
        if (mode == "album") { or_ = alb_r; og = alb_g; ob = alb_b; return; }
        if (mode == "windows") { or_ = win_r; og = win_g; ob = win_b; return; }
        if (mode == "custom" && cfg::Settings::parse_hex_color(hex, or_, og, ob)) return;
        or_ = def_r; og = def_g; ob = def_b;
    };

    float txt_r, txt_g, txt_b;
    resolve_col(sc.media_tb_text_color_mode, sc.media_tb_text_color_hex, fg, fg, fg, txt_r, txt_g, txt_b);

    float ic_r, ic_g, ic_b;
    resolve_col(sc.media_tb_icon_color_mode, sc.media_tb_icon_color_hex, fg, fg, fg, ic_r, ic_g, ic_b);

    float act_r, act_g, act_b;
    if (sc.media_tb_active_color_mode == "global" && !sc.media_tb_active_color_hex.empty()) {
        cfg::Settings::parse_hex_color(sc.media_tb_active_color_hex, act_r, act_g, act_b);
    } else {
        resolve_col(sc.media_tb_active_color_mode, sc.media_tb_active_color_hex, ac_r, ac_g, ac_b, act_r, act_g, act_b);
    }

    float pfg_r, pfg_g, pfg_b;
    if (sc.media_tb_prog_fg_mode == "global" && !sc.media_tb_prog_fg_hex.empty()) {
        cfg::Settings::parse_hex_color(sc.media_tb_prog_fg_hex, pfg_r, pfg_g, pfg_b);
    } else {
        resolve_col(sc.media_tb_prog_fg_mode, sc.media_tb_prog_fg_hex, ac_r, ac_g, ac_b, pfg_r, pfg_g, pfg_b);
    }

    float pbg_r = fg, pbg_g = fg, pbg_b = fg, pbg_a = tb_dark ? 0.22f : 0.18f;
    if (sc.media_tb_prog_bg_mode == "auto" && !sc.media_tb_prog_bg_hex.empty()) {
        if (cfg::Settings::parse_hex_color(sc.media_tb_prog_bg_hex, pbg_r, pbg_g, pbg_b)) pbg_a = 0.88f;
    } else if (sc.media_tb_prog_bg_mode != "auto") {
        resolve_col(sc.media_tb_prog_bg_mode, sc.media_tb_prog_bg_hex, fg, fg, fg, pbg_r, pbg_g, pbg_b);
        pbg_a = (sc.media_tb_prog_bg_mode == "custom") ? 0.88f : 0.28f;
    }

    float wav_r, wav_g, wav_b;
    resolve_col(sc.media_tb_wave_color_mode, sc.media_tb_wave_color_hex, ac_r, ac_g, ac_b, wav_r, wav_g, wav_b);

    float lyr_r, lyr_g, lyr_b;
    resolve_col(sc.media_tb_lyrics_color_mode, sc.media_tb_lyrics_color_hex, ac_r, ac_g, ac_b, lyr_r, lyr_g, lyr_b);

    auto dm = measure_tb_deck(sc);
    bool show_cover = sc.media_tb_show_cover;
    bool show_title = sc.media_tb_show_title;
    if (!show_cover && !show_title && !dm.has_deck && !sc.media_show_wave) show_title = true;

    float max_tw = (float)std::clamp(sc.media_title_max_w, 100, 420);
    float cfg_lyr_w = (float)std::clamp(sc.media_lyrics_width, 100, 280);
    float tsz = (float)std::clamp(sc.media_tb_title_size, 9, 18);
    float asz = (float)std::clamp(sc.media_tb_artist_size, 8, 16);
    float time_sz = (float)std::clamp(sc.media_tb_time_size, 8, 15);
    std::wstring title = snap.available && !snap.title.empty() ? snap.title : L"Media";
    std::wstring artist = snap.available && !snap.artist.empty() ? snap.artist : (snap.available ? L"Playing" : L"No player");
    if (title != g_c_title || artist != g_c_artist || sc.media_tb_title_size != g_c_tsz || sc.media_tb_artist_size != g_c_asz || sc.media_tb_show_artist != g_c_show_art) {
        g_c_title = title; g_c_artist = artist; g_c_tsz = sc.media_tb_title_size; g_c_asz = sc.media_tb_artist_size; g_c_show_art = sc.media_tb_show_artist;
        float mw = g_tb_surf.measure(title, tsz, 500);
        if (sc.media_tb_show_artist) mw = std::max(mw, g_tb_surf.measure(artist, asz, 400));
        g_c_tw = std::clamp(mw + 2.0f, 38.0f, max_tw);
    }
    if (!g_tb_tw_init) { g_tb_text_w.snap(g_c_tw); g_tb_tw_init = true; }
    else g_tb_text_w.target = std::min(g_c_tw, max_tw);
    bool tw_moving = show_title ? g_tb_text_w.step(dt) : false;
    float cur_tw = show_title ? std::clamp(g_tb_text_w.value, 38.0f, max_tw) : 0.0f;

    float pad_x = (float)std::clamp(sc.media_tb_padding_x, 2, 18);
    float gap = (float)std::clamp(sc.media_tb_section_gap, 4, 20);
    float cover_sz = std::min((float)std::clamp(sc.media_tb_cover_size, 18, 40), (float)tb_h - 4.0f);
    float cover_y = ((float)tb_h - cover_sz) * 0.5f;
    if (dm.edge_bar && sc.media_tb_show_progress) cover_y += dm.top_bar ? 1.5f : -1.5f;

    bool wave_behind = sc.media_show_wave && (sc.media_wave_pos == "behind");
    bool wave_left = sc.media_show_wave && (sc.media_wave_pos == "left");
    bool wave_right = sc.media_show_wave && !wave_behind && !wave_left;
    float wave_w = (wave_left || wave_right) ? (float)std::clamp(sc.media_wave_width, 32, 120) : 0.0f;

    // Right-to-left anchored layout supporting cover_pos = left | center | right and wave_pos = right | left | behind
    float cursor = (float)tb_w - pad_x;
    float vx0 = cursor, deck_x = cursor, text_x_raw = cursor, cover_x_raw = cursor;
    bool has_right = false;
    auto place = [&](float w, float &out_x, bool snap_px) {
        if (has_right) cursor -= gap;
        cursor -= w;
        out_x = snap_px ? floorf(cursor) : cursor;
        has_right = true;
    };

    if (wave_right) place(wave_w, vx0, true);
    if (show_cover && sc.media_tb_cover_pos == "right") place(cover_sz, cover_x_raw, false);
    if (dm.has_deck) place(dm.deck_w, deck_x, true);
    if (show_cover && sc.media_tb_cover_pos == "center") place(cover_sz, cover_x_raw, false);
    if (show_title) place(cur_tw, text_x_raw, false);
    if (show_cover && sc.media_tb_cover_pos != "right" && sc.media_tb_cover_pos != "center") place(cover_sz, cover_x_raw, false);
    if (wave_left) place(wave_w, vx0, true);

    float text_x = tw_moving ? text_x_raw : floorf(text_x_raw);
    float cover_x = tw_moving ? cover_x_raw : floorf(cover_x_raw);
    float cluster_left = cursor;
    float lyr_right = cluster_left - 10.0f;
    float lyr_x = std::max(pad_x, lyr_right - cfg_lyr_w);
    float lyr_w = std::max(0.0f, lyr_right - lyr_x);
    g_tb_visual_left = cluster_left;

    // Pill background (transparent | pill | custom) + hover highlight + optional border
    float pill_hx = (show_tb_lyr && !g_tb_lyric.empty()) ? (lyr_x - 4.0f) : std::max(0.5f, cluster_left - pad_x);
    float pill_hw = (float)tb_w - pill_hx - 0.5f;
    float pill_rad = ui::item_radius();
    if (sc.media_tb_bg_mode == "pill") {
        if (tb_dark) g_tb_surf.fill_round(pill_hx, 1.5f, pill_hw, (float)tb_h - 3.0f, pill_rad, 0x18/255.f, 0x19/255.f, 0x1E/255.f, sc.media_tb_bg_opacity);
        else         g_tb_surf.fill_round(pill_hx, 1.5f, pill_hw, (float)tb_h - 3.0f, pill_rad, 1.0f, 1.0f, 1.0f, sc.media_tb_bg_opacity);
    } else if (sc.media_tb_bg_mode == "album") {
        g_tb_surf.fill_round(pill_hx, 1.5f, pill_hw, (float)tb_h - 3.0f, pill_rad, alb_r * 0.45f, alb_g * 0.45f, alb_b * 0.45f, sc.media_tb_bg_opacity);
    } else if (sc.media_tb_bg_mode == "windows") {
        g_tb_surf.fill_round(pill_hx, 1.5f, pill_hw, (float)tb_h - 3.0f, pill_rad, win_r * 0.45f, win_g * 0.45f, win_b * 0.45f, sc.media_tb_bg_opacity);
    } else if (sc.media_tb_bg_mode == "custom") {
        float br = 0.10f, bg = 0.10f, bb = 0.12f;
        cfg::Settings::parse_hex_color(sc.media_tb_bg_hex, br, bg, bb);
        g_tb_surf.fill_round(pill_hx, 1.5f, pill_hw, (float)tb_h - 3.0f, pill_rad, br, bg, bb, sc.media_tb_bg_opacity);
    }
    if (g_tb_hover) {
        g_tb_surf.fill_round(pill_hx, 1.5f, pill_hw, (float)tb_h - 3.0f, pill_rad, fg, fg, fg, tb_dark ? ui::ds::HOVER_DARK : ui::ds::HOVER_LIGHT);
    }
    if (sc.media_tb_border) {
        g_tb_surf.stroke_round(pill_hx + 0.5f, 2.0f, pill_hw - 1.0f, (float)tb_h - 4.0f, pill_rad, 1.0f, fg, fg, fg, tb_dark ? 0.16f : 0.14f);
    }

    // Ambient background visualizer ("behind" mode: vis_taskbar / cava-bg style glowing behind the pill!)
    if (wave_behind) {
        g_tb_surf.draw_visualizer(sc.media_wave_style, g_vis, g_vis_peak, VIS_BARS, sc.media_wave_bands,
            pill_hx + 4.0f, 3.0f, std::max(20.0f, pill_hw - 8.0f), (float)tb_h - 6.0f,
            (float)sc.media_wave_bar_w, sc.media_wave_peaks, wav_r, wav_g, wav_b, active ? 0.32f : 0.12f);
    }

    // Multi-line wrapped lyric box LEFT of cluster
    if (show_tb_lyr && !g_tb_lyric.empty() && lyr_w >= 80.0f) {
        std::wstring disp_lyr = sc.media_lyrics_icon ? (L"\u266A " + g_tb_lyric) : g_tb_lyric;
        if (disp_lyr != g_c_lyr || fabsf(lyr_w - g_c_last_lyr_box) > 2.0f) {
            g_c_lyr = disp_lyr; g_c_last_lyr_box = lyr_w;
            g_c_lyr_multi = sc.media_lyrics_two_lines && g_tb_surf.measure(disp_lyr, 12.0f, 500) > (lyr_w - 4.0f);
        }
        float fsz = g_c_lyr_multi ? 11.0f : 12.0f;
        float lh = g_c_lyr_multi ? 13.0f : 16.0f;
        if (sc.media_lyrics_two_lines) {
            g_tb_surf.text_wrap(disp_lyr, lyr_x, 0.0f, lyr_w, (float)tb_h, fsz, 500, 2, lh, lyr_r, lyr_g, lyr_b, 0.96f * lyr_vp);
        } else {
            g_tb_surf.text(disp_lyr, lyr_x, 0.0f, lyr_w, (float)tb_h, 12.0f, 500, 2, lyr_r, lyr_g, lyr_b, 0.96f * lyr_vp);
        }
    }

    // Album cover with customizable size, corner radius (0=square .. 20=circle) and optional border
    if (show_cover) {
        float r_th = std::min((float)sc.media_tb_cover_radius, cover_sz * 0.5f);
        if (!g_tb_surf.draw_art(cover_x, cover_y, cover_sz, cover_sz, r_th, 1.0f)) {
            g_tb_surf.fill_round(cover_x, cover_y, cover_sz, cover_sz, r_th, ac_r, ac_g, ac_b, tb_dark ? 0.28f : 0.18f);
            g_tb_surf.icon_music_note(cover_x + cover_sz * 0.5f, cover_y + cover_sz * 0.5f, cover_sz * 0.5f, ac_r, ac_g, ac_b, 1.0f);
        } else if (sc.media_tb_cover_border) {
            g_tb_surf.stroke_round(cover_x + 0.5f, cover_y + 0.5f, cover_sz - 1.0f, cover_sz - 1.0f, r_th, ui::ds::BORDER_W, fg, fg, fg, tb_dark ? 0.16f : 0.12f);
        }
    }

    // Title & optional Artist with customizable font sizes and color
    if (show_title) {
        float y_shift = (dm.edge_bar && sc.media_tb_show_progress) ? (dm.top_bar ? 1.5f : -1.5f) : 0.0f;
        if (sc.media_tb_show_artist) {
            float line1_h = tsz + 4.0f;
            float line2_h = asz + 4.0f;
            float block_h = line1_h + line2_h - 2.0f;
            float y0 = ((float)tb_h - block_h) * 0.5f + y_shift;
            g_tb_surf.text(title, text_x, y0, cur_tw, line1_h, tsz, 500, 0, txt_r, txt_g, txt_b, 0.96f * meta_a);
            g_tb_surf.text(artist, text_x, y0 + line1_h - 2.0f, cur_tw, line2_h, asz, 400, 0, txt_r, txt_g, txt_b, sec_a * meta_a);
        } else {
            g_tb_surf.text(title, text_x, y_shift, cur_tw, (float)tb_h, tsz, 500, 0, txt_r, txt_g, txt_b, 0.96f * meta_a);
        }
    }

    // Customizable Transport Buttons + Progress Bar + Elapsed/Total Time
    float prog_ratio = g_tb_drag_seek ? g_tb_drag_ratio : (snap.dur_ms > 0 ? std::clamp((float)cur_ms / (float)snap.dur_ms, 0.0f, 1.0f) : 0.0f);
    int64_t disp_ms = g_tb_drag_seek ? (int64_t)(g_tb_drag_ratio * snap.dur_ms) : cur_ms;
    bool liked = snap.available && is_track_liked(snap.title, snap.artist);
    float icon_sz = (float)std::clamp(sc.media_tb_icon_size, 8, 20);
    float bar_h_cfg = (float)std::clamp(sc.media_tb_progress_h, 1, 10);

    auto draw_buttons = [&](float bx0, float cy, float btn_h) {
        float bx = bx0;
        for (int bid : dm.btns) {
            bool hov = (g_tb_hover_id == bid);
            RECT hrc = { (LONG)floorf(bx), (LONG)floorf(cy - btn_h * 0.5f), (LONG)ceilf(bx + dm.btn_w), (LONG)ceilf(cy + btn_h * 0.5f) };
            g_tb_hits.push_back({ bid, hrc });
            if (hov) {
                g_tb_surf.fill_round(bx, cy - btn_h * 0.5f, dm.btn_w, btn_h, 5.0f, fg, fg, fg, tb_dark ? 0.14f : 0.09f);
            } else if (bid == 3 && sc.media_tb_icon_style == "fluent") {
                g_tb_surf.fill_round(bx, cy - btn_h * 0.5f, dm.btn_w, btn_h, 5.0f, fg, fg, fg, tb_dark ? 0.07f : 0.045f);
            }
            float cx = bx + dm.btn_w * 0.5f;
            float r = ic_r, g = ic_g, b = ic_b, a = hov ? 1.0f : 0.88f;
            float z = icon_sz;
            if (bid == 1) {
                bool on = snap.shuffle_active;
                if (on) { r = act_r; g = act_g; b = act_b; a = 1.0f; } else a = hov ? 0.94f : 0.68f;
                if (on) g_tb_surf.fill_circle(cx, cy + btn_h * 0.5f - 1.8f, 1.3f, act_r, act_g, act_b, 1.0f);
            } else if (bid == 2) {
                a = snap.can_prev ? (hov ? 1.0f : 0.90f) : 0.34f;
            } else if (bid == 3) {
                z = (icon_sz + 0.8f) * std::max(0.70f, g_tb_play_pulse.value);
                a = 1.0f;
            } else if (bid == 4) {
                a = snap.can_next ? (hov ? 1.0f : 0.90f) : 0.34f;
            } else if (bid == 5) {
                bool on = snap.repeat_mode > 0;
                if (on) { r = act_r; g = act_g; b = act_b; a = 1.0f; } else a = hov ? 0.94f : 0.68f;
                if (on) g_tb_surf.fill_circle(cx, cy + btn_h * 0.5f - 1.8f, 1.3f, act_r, act_g, act_b, 1.0f);
            } else if (bid == 6) {
                z = icon_sz * std::max(0.70f, g_tb_like_pulse.value);
                if (liked) {
                    if (sc.media_tb_active_color_mode != "global" || !sc.media_tb_active_color_hex.empty()) { r = act_r; g = act_g; b = act_b; }
                    else { r = 0.96f; g = 0.28f; b = 0.42f; }
                    a = 1.0f;
                } else a = hov ? 0.94f : 0.68f;
            }
            g_tb_surf.draw_media_icon(bid, sc.media_tb_icon_style, cx, cy, z, r, g, b, a,
                                      snap.playing, snap.repeat_mode, liked, act_r, act_g, act_b, tb_dark);
            bx += dm.btn_w + dm.btn_gap;
        }
    };

    auto draw_progress_row = [&](float px0, float cy, float pw) {
        bool show_p = sc.media_tb_show_progress;
        bool show_t = sc.media_tb_show_time;
        bool sh = (g_tb_hover_id == 10) || g_tb_drag_seek;
        float th = sh ? std::min(10.0f, bar_h_cfg + 1.0f) : bar_h_cfg;
        float rad = th * 0.5f;
        if (show_p && show_t) {
            std::wstring s_el = snap.dur_ms > 0 ? fmt_time(disp_ms) : L"0:00";
            std::wstring s_to = snap.dur_ms > 0 ? fmt_time(snap.dur_ms) : L"--:--";
            g_tb_surf.text_tabular(s_el, px0, cy - time_sz * 0.7f, dm.time_col_w, time_sz * 1.4f, time_sz, 500, 2, txt_r, txt_g, txt_b, 0.86f);
            float sx = px0 + dm.time_col_w + 5.0f;
            float sw = std::max(36.0f, pw - (dm.time_col_w * 2.0f + 10.0f));
            g_tb_surf.fill_round(sx, cy - th * 0.5f, sw, th, rad, pbg_r, pbg_g, pbg_b, pbg_a);
            g_tb_surf.fill_round(sx, cy - th * 0.5f, sw * prog_ratio, th, rad, pfg_r, pfg_g, pfg_b, 0.98f);
            if (snap.dur_ms > 0 && (sh || (sc.media_tb_progress_thumb && prog_ratio > 0.0f))) {
                g_tb_surf.fill_circle(sx + sw * prog_ratio, cy, sh ? std::max(4.5f, th * 0.85f) : std::max(3.0f, th * 0.7f), pfg_r, pfg_g, pfg_b, 1.0f);
            }
            g_tb_surf.text_tabular(s_to, sx + sw + 5.0f, cy - time_sz * 0.7f, dm.time_col_w, time_sz * 1.4f, time_sz, 500, 0, txt_r, txt_g, txt_b, 0.78f);
            g_tb_seek_rc = { (LONG)floorf(sx), (LONG)floorf(cy - 8.0f), (LONG)ceilf(sx + sw), (LONG)ceilf(cy + 8.0f) };
            g_tb_has_seek = true;
            g_tb_hits.push_back({ 10, g_tb_seek_rc });
        } else if (show_p) {
            g_tb_surf.fill_round(px0, cy - th * 0.5f, pw, th, rad, pbg_r, pbg_g, pbg_b, pbg_a);
            g_tb_surf.fill_round(px0, cy - th * 0.5f, pw * prog_ratio, th, rad, pfg_r, pfg_g, pfg_b, 0.98f);
            if (snap.dur_ms > 0 && (sh || (sc.media_tb_progress_thumb && prog_ratio > 0.0f))) {
                g_tb_surf.fill_circle(px0 + pw * prog_ratio, cy, sh ? std::max(4.5f, th * 0.85f) : std::max(3.0f, th * 0.7f), pfg_r, pfg_g, pfg_b, 1.0f);
            }
            g_tb_seek_rc = { (LONG)floorf(px0), (LONG)floorf(cy - 8.0f), (LONG)ceilf(px0 + pw), (LONG)ceilf(cy + 8.0f) };
            g_tb_has_seek = true;
            g_tb_hits.push_back({ 10, g_tb_seek_rc });
        } else if (show_t) {
            std::wstring lbl = (snap.dur_ms > 0) ? (fmt_time(disp_ms) + L" / " + fmt_time(snap.dur_ms)) : L"0:00 / --:--";
            g_tb_surf.text_tabular(lbl, px0, cy - time_sz * 0.7f, pw, time_sz * 1.4f, time_sz, 500, 1, txt_r, txt_g, txt_b, 0.84f);
        }
    };

    if (dm.has_deck) {
        if (dm.edge_bar) {
            float cy = (float)tb_h * 0.5f + (sc.media_tb_show_progress ? (dm.top_bar ? 1.5f : -1.5f) : 0.0f);
            float x = deck_x;
            if (!dm.btns.empty()) {
                draw_buttons(x, cy, std::min(24.0f, (float)tb_h - 8.0f));
                x += dm.btns_w + 8.0f;
            }
            if (sc.media_tb_show_time) {
                std::wstring lbl = (snap.dur_ms > 0) ? (fmt_time(disp_ms) + L" / " + fmt_time(snap.dur_ms)) : L"0:00 / --:--";
                g_tb_surf.text_tabular(lbl, x, cy - time_sz * 0.7f, dm.prog_w, time_sz * 1.4f, time_sz, 500, 1, txt_r, txt_g, txt_b, 0.80f);
            }
        } else if (dm.stacked) {
            bool has_b = !dm.btns.empty();
            bool has_p = (dm.prog_w > 0.0f);
            if (has_b && has_p) {
                float top_y = (float)tb_h * 0.30f;
                float bot_y = (float)tb_h * 0.75f;
                float bx0 = floorf(deck_x + (dm.deck_w - dm.btns_w) * 0.5f);
                float px0 = floorf(deck_x + (dm.deck_w - dm.prog_w) * 0.5f);
                if (dm.stacked_inv) {
                    draw_progress_row(px0, top_y, dm.prog_w);
                    draw_buttons(bx0, bot_y, std::max(16.0f, (float)tb_h * 0.44f));
                } else {
                    draw_buttons(bx0, top_y, std::max(16.0f, (float)tb_h * 0.44f));
                    draw_progress_row(px0, bot_y, dm.prog_w);
                }
            } else if (has_b) {
                float bx0 = floorf(deck_x + (dm.deck_w - dm.btns_w) * 0.5f);
                draw_buttons(bx0, (float)tb_h * 0.5f, std::min(28.0f, (float)tb_h - 6.0f));
            } else if (has_p) {
                float px0 = floorf(deck_x + (dm.deck_w - dm.prog_w) * 0.5f);
                draw_progress_row(px0, (float)tb_h * 0.5f, dm.prog_w);
            }
        } else {
            float x = deck_x;
            if (!dm.btns.empty()) {
                draw_buttons(x, (float)tb_h * 0.5f, std::min(26.0f, (float)tb_h - 6.0f));
                x += dm.btns_w + 10.0f;
            }
            if (dm.prog_w > 0.0f) {
                draw_progress_row(x, (float)tb_h * 0.5f, dm.prog_w);
            }
        }
    }

    // Top-edge or Bottom-edge progress bar spanning the active pill cluster
    if (dm.edge_bar && sc.media_tb_show_progress) {
        float bx0 = cluster_left;
        float bw = std::max(36.0f, (float)tb_w - pad_x - bx0);
        bool sh = (g_tb_hover_id == 10) || g_tb_drag_seek;
        float bh = sh ? std::min(10.0f, bar_h_cfg + 1.0f) : bar_h_cfg;
        float by = dm.top_bar ? 1.5f : ((float)tb_h - bh - 1.5f);
        g_tb_surf.fill_round(bx0, by, bw, bh, bh * 0.5f, pbg_r, pbg_g, pbg_b, pbg_a);
        g_tb_surf.fill_round(bx0, by, bw * prog_ratio, bh, bh * 0.5f, pfg_r, pfg_g, pfg_b, 0.98f);
        g_tb_seek_rc = { (LONG)floorf(bx0), dm.top_bar ? 0 : (LONG)floorf(by - 6.0f), (LONG)ceilf(bx0 + bw), dm.top_bar ? (LONG)ceilf(by + bh + 6.0f) : tb_h };
        g_tb_has_seek = true;
        g_tb_hits.push_back({ 10, g_tb_seek_rc });
    }

    // 8-style WASAPI FFT Visualizer (Mirror | Monstercat | Wave | Dots | Blocks LED | Spine | Ring | Spectrum)
    if (wave_left || wave_right) {
        g_tb_surf.draw_visualizer(sc.media_wave_style, g_vis, g_vis_peak, VIS_BARS, sc.media_wave_bands,
            vx0, 2.0f, wave_w, (float)tb_h - 4.0f,
            (float)sc.media_wave_bar_w, sc.media_wave_peaks, wav_r, wav_g, wav_b, active ? 0.94f : 0.36f);
    }
    g_tb_surf.end();
}

static void render_popup() {
    if (!g_visible) return;
    auto snap = get_snap();
    double now_s = ui::now_sec();
    int64_t cur_ms = live_pos_ms(snap, now_s);
    std::wstring lyr = snap.available ? lyric_at_s(snap.lyr_key, cur_ms / 1000.0) : std::wstring{};
    if (lyr != g_cur_lyric) {
        g_cur_lyric = lyr;
        g_verse_p.snap(0.0f);
        g_verse_p.target = 1.0f;
    }
    int cur_h = std::clamp((int)lroundf(g_pop_h.value), MED_H, MED_H_LYR);
    float op = std::clamp(g_open_tr.progress, 0.0f, 1.0f);
    float ha = std::clamp(g_hover_a.value, 0.0f, 1.0f);
    float pp = std::max(0.6f, g_play_pulse.value);
    float vp = std::clamp(g_verse_p.value, 0.0f, 1.0f);
    int dy = (int)lroundf((g_dock_top ? -14.0f : 14.0f) * (1.0f - op));
    int wy = (g_dock_top ? g_bottom_anchor_y : (g_bottom_anchor_y - cur_h)) + dy;
    BYTE alpha = (BYTE)std::clamp((int)lroundf(op * 255.0f), 0, 255);
    if (alpha != g_last_alpha) { SetLayeredWindowAttributes(g_hwnd, 0, alpha, LWA_ALPHA); g_last_alpha = alpha; }
    if (wy != g_last_win_y || cur_h != g_last_win_h) {
        SetWindowPos(g_hwnd, nullptr, g_base_x, wy, MED_W, cur_h, SWP_NOZORDER | SWP_NOACTIVATE);
        g_last_win_y = wy; g_last_win_h = cur_h;
    }

    g_surf.resize(MED_W, cur_h);
    if (!g_surf.begin()) return;
    g_surf.clear(0, 0, 0, 0);
    g_surf.update_art(snap.thumb, snap.thumb_key);
    g_surf.step_art_fade(0.016f);
    if (g_surf.has_dom) ui::save_shared_accent(g_surf.dom_r, g_surf.dom_g, g_surf.dom_b);

    // Album-art dominant color or theme accent color
    const auto &sc = cfg::get();
    float ac_r = g_theme.ar, ac_g = g_theme.ag, ac_b = g_theme.ab;
    if (sc.accent_mode == "album-shared") {
        g_surf.art_accent(true, g_theme.ar, g_theme.ag, g_theme.ab, ac_r, ac_g, ac_b);
    } else {
        ui::ensure_accent_contrast(sc.media_popup_style == "cover-bleed" ? true : g_theme.dark, ac_r, ac_g, ac_b);
    }

    // Configurable popup style (default: cover-bleed!)
    float r_card = ui::card_radius();
    float fg = 1.0f;
    if (sc.media_popup_style == "compact-strip") {
        g_surf.glass_panel(0, 0, (float)MED_W, (float)cur_h, r_card, g_theme.dark);
        fg = g_theme.fg();
    } else if (sc.media_popup_style == "smooth-card") {
        g_surf.glass_panel(0, 0, (float)MED_W, (float)cur_h, r_card, g_theme.dark);
        g_surf.fill_round_grad_v(0, 0, (float)MED_W, (float)cur_h, r_card, ac_r, ac_g, ac_b, g_theme.dark ? 0.22f : 0.14f, ac_r, ac_g, ac_b, 0.0f);
        fg = g_theme.fg();
    } else {
        g_surf.fill_round(0, 0, (float)MED_W, (float)cur_h, r_card, 0x14/255.f, 0x15/255.f, 0x19/255.f, 1.0f);
        if (g_surf.art_bmp) {
            g_surf.draw_art(0, 0, (float)MED_W, (float)cur_h, r_card, 0.72f);
            g_surf.fill_round_grad_v(0, 0, (float)MED_W, (float)cur_h, r_card,
                0.04f, 0.05f, 0.08f, 0.54f, 0.04f, 0.05f, 0.08f, 0.86f);
        } else {
            g_surf.fill_round_grad_v(0, 0, (float)MED_W, (float)cur_h, r_card,
                ac_r * 0.25f, ac_g * 0.25f, ac_b * 0.25f, 0.95f, 0.06f, 0.06f, 0.09f, 1.0f);
        }
    }
    // Crisp 84x84 rounded album cover
    if (!g_surf.draw_art(14.0f, 14.0f, 84.0f, 84.0f, ui::ds::R_MEDIA, 1.0f)) {
        g_surf.fill_round(14.0f, 14.0f, 84.0f, 84.0f, ui::ds::R_MEDIA, ac_r, ac_g, ac_b, 0.28f);
        g_surf.icon_music_note(56.0f, 56.0f, 36.0f, ac_r, ac_g, ac_b, 0.96f);
    } else {
        g_surf.stroke_round(14.5f, 14.5f, 83.0f, 83.0f, ui::ds::R_MEDIA, ui::ds::BORDER_W, 1.0f, 1.0f, 1.0f, 0.20f);
    }

    float title_right_pad = snap.sources > 1 ? 60.0f : 34.0f;
    std::wstring title = snap.available && !snap.title.empty() ? snap.title : L"Media Controls";
    std::wstring artist = snap.available && !snap.artist.empty() ? snap.artist : L"No active player";
    g_surf.text(title, 112.0f, 14.0f, MED_W - 112.0f - title_right_pad, 22.0f, 14.5f, 700, 0, fg, fg, fg, 0.98f);
    g_surf.text(artist, 112.0f, 35.0f, MED_W - 112.0f - title_right_pad, 18.0f, 12.5f, 400, 0, fg, fg, fg, 0.76f);

    if (snap.sources > 1) {
        g_surf.icon_switch(MED_W - 42.0f, 19.0f, 11.5f, fg, fg, fg, g_hover_ctrl == 5 ? 1.0f : 0.72f);
    }
    g_surf.icon_close(MED_W - 18.0f, 19.0f, 10.5f, fg, fg, fg, g_hover_ctrl == 4 ? 1.0f : 0.72f);

    // Seekbar (album-art accent color, smooth extrapolated progress + tabular timestamps)
    float sx = 112.0f, sw = MED_W - 126.0f, sy = 61.0f;
    float ratio = g_drag_seek ? g_drag_ratio : (snap.dur_ms > 0 ? std::clamp((float)cur_ms / (float)snap.dur_ms, 0.0f, 1.0f) : 0.0f);
    g_surf.fill_round(sx, sy - 2.0f, sw, 4.0f, 2.0f, 1.0f, 1.0f, 1.0f, 0.24f);
    g_surf.fill_round(sx, sy - 2.0f, sw * ratio, 4.0f, 2.0f, ac_r, ac_g, ac_b, 1.0f);
    if (snap.can_seek) {
        g_surf.fill_circle(sx + sw * ratio, sy, g_drag_seek ? 6.0f : 4.5f, ac_r, ac_g, ac_b, 1.0f);
        g_surf.text_tabular(fmt_time(g_drag_seek ? (int64_t)(g_drag_ratio * snap.dur_ms) : cur_ms), sx, sy + 5.0f, 50.0f, 14.0f, 10.5f, 500, 0, fg, fg, fg, 0.74f);
        g_surf.text_tabular(fmt_time(snap.dur_ms), sx + sw - 50.0f, sy + 5.0f, 50.0f, 14.0f, 10.5f, 500, 2, fg, fg, fg, 0.74f);
    }

    // Pill-framed center Play/Pause button (cover-bleed style!)
    g_surf.fill_round(205.0f, 74.0f, 44.0f, 26.0f, 13.0f, 1.0f, 1.0f, 1.0f, g_hover_ctrl == 2 ? 0.28f : 0.18f);
    if (ha > 0.01f && g_hover_ctrl != 2) {
        g_surf.fill_round(g_hover_x.value - 18.0f, 73.0f, 36.0f, 28.0f, ui::ds::R_ITEM, fg, fg, fg, 0.14f * ha);
    }
    float cy = 87.0f;
    g_surf.icon_prev(181.0f, cy, 13.0f, fg, fg, fg, snap.can_prev ? 0.96f : 0.34f);
    if (snap.playing) g_surf.icon_pause(227.0f, cy, 14.0f * pp, fg, fg, fg, 1.0f);
    else g_surf.icon_play(227.0f, cy, 14.0f * pp, fg, fg, fg, 1.0f);
    g_surf.icon_next(273.0f, cy, 13.0f, fg, fg, fg, snap.can_next ? 0.96f : 0.34f);

    if (cur_h > MED_H + 4 && !g_cur_lyric.empty()) {
        float ly_off = (1.0f - vp) * 6.0f;
        float la = std::clamp((float)(cur_h - MED_H) / (float)(MED_H_LYR - MED_H), 0.0f, 1.0f) * vp;
        g_surf.line(14.0f, 108.0f, MED_W - 14.0f, 108.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.14f * la);
        g_surf.text(g_cur_lyric, 14.0f, 111.0f + ly_off, MED_W - 28.0f, 22.0f, 12.0f, 600, 1, fg, fg, fg, 0.96f * la);
    }

    g_surf.glass_rim(0, 0, (float)MED_W, (float)cur_h, r_card, sc.media_popup_style == "cover-bleed" ? true : g_theme.dark);
    g_surf.end();
}

static void toggle_popup(bool force_open) {
    double now_s = ui::now_sec();
    if (g_visible && !g_closing && !force_open) { g_closing = true; g_open_tr.close(now_s); return; }
    g_theme.refresh();
    const auto &sc = cfg::get();
    g_open_tr.open_dur = sc.motion_open_dur();
    g_open_tr.close_dur = sc.motion_close_dur();
    RECT tb_rc{}, wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    g_dock_top = false;
    if (g_tb_hwnd && GetWindowRect(g_tb_hwnd, &tb_rc) && tb_rc.left > -10000) {
        MONITORINFO mi{ sizeof(mi) };
        if (GetMonitorInfoW(MonitorFromWindow(g_tb_hwnd, MONITOR_DEFAULTTONEAREST), &mi))
            wa = mi.rcWork;
        if (sc.media_popup_anchor == "bottom-left") {
            g_base_x = wa.left + 14;
        } else if (sc.media_popup_anchor == "bottom-right") {
            g_base_x = wa.right - MED_W - 14;
        } else {
            int cluster_left = tb_rc.left + (int)lroundf(g_tb_visual_left);
            g_base_x = (cluster_left + tb_rc.right - MED_W) / 2;
        }
        g_base_x = std::clamp(g_base_x, (int)wa.left + 8, std::max((int)wa.left + 8, (int)wa.right - MED_W - 8));
        RECT tr{};
        bool have_tr = taskbar && GetWindowRect(taskbar, &tr);
        int anchor_top = have_tr ? tr.top : tb_rc.top;
        int anchor_bot = have_tr ? tr.bottom : tb_rc.bottom;
        if (anchor_top <= wa.top + 8) {
            g_dock_top = true;
            g_bottom_anchor_y = anchor_bot + 10;
        } else {
            g_bottom_anchor_y = anchor_top - 10;
        }
    } else {
        g_base_x = wa.right - MED_W - 16;
        g_bottom_anchor_y = wa.bottom - 10;
    }
    g_base_y = g_dock_top ? g_bottom_anchor_y : (g_bottom_anchor_y - MED_H);
    g_frame_ms = ui::refresh_interval_ms();
    if (!g_visible) {
        ui::apply_window_style(g_hwnd, sc.media_popup_style == "cover-bleed" ? true : g_theme.dark, MED_W, MED_H);
        g_surf.open(&g_eng, g_hwnd, MED_W, MED_H);
        g_open_tr.snap(0.0f); g_open_tr.open(now_s);
        g_pop_h.snap((float)MED_H);
        g_verse_p.snap(1.0f);
        g_cur_lyric.clear();
        g_visible = true; g_closing = false;
        g_last_alpha = 0; g_last_win_y = g_base_y + (g_dock_top ? -14 : 14); g_last_win_h = MED_H;
        SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);
        SetWindowPos(g_hwnd, HWND_TOPMOST, g_base_x, g_last_win_y, MED_W, MED_H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else if (g_closing) { g_closing = false; g_open_tr.open(now_s); }
    g_last_input_ms = GetTickCount64();
    if (!g_tb_fs_hidden) SetTimer(g_hwnd, 1, g_frame_ms, nullptr);
}

static int hit_ctrl(int x, int y) {
    if (x >= MED_W - 30 && x <= MED_W - 6 && y >= 6 && y <= 30) return 4;
    if (x >= MED_W - 54 && x <= MED_W - 31 && y >= 6 && y <= 30) return 5;
    if (y >= 72 && y <= 104) {
        if (x >= 162 && x <= 199) return 1;
        if (x >= 208 && x <= 246) return 2;
        if (x >= 255 && x <= 292) return 3;
    }
    return 0;
}
static LRESULT CALLBACK hook_proc(int code, WPARAM wp, LPARAM lp) {
    if (code >= 0 && cfg::get().mod_media_enabled) {
        auto *kb = (KBDLLHOOKSTRUCT *)lp;
        if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
            if (kb->vkCode == 'M' && (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_MENU) & 0x8000))
                PostMessageW(g_hwnd, WM_USER + 42, 0, 0);
            else if (cfg::get().media_auto_popup && (kb->vkCode == VK_MEDIA_PLAY_PAUSE || kb->vkCode == VK_MEDIA_NEXT_TRACK || kb->vkCode == VK_MEDIA_PREV_TRACK))
                PostMessageW(g_hwnd, WM_USER + 43, 0, 0);
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == cfg::changed_msg()) {
        const auto &sc = cfg::get(true);
        g_theme.refresh();
        ui::apply_window_style(g_hwnd, sc.media_popup_style == "cover-bleed" ? true : g_theme.dark, MED_W, g_last_win_h > 0 ? g_last_win_h : MED_H);
        g_last_tb_w = 0; g_last_tb_h = 0;
        if (!sc.mod_media_enabled) {
            if (g_tb_shown) { ShowWindow(g_tb_hwnd, SW_HIDE); g_tb_shown = false; }
            if (g_visible) { g_visible = g_closing = false; g_last_win_y = -99999; g_last_win_h = -1; g_last_alpha = -1; ShowWindow(g_hwnd, SW_HIDE); g_surf.close_rt(); }
            g_vis_paused.store(true);
        } else {
            g_vis_paused.store(false);
            SetTimer(g_hwnd, 1, g_frame_ms, nullptr);
        }
        return 0;
    }
    if (hwnd == g_tb_hwnd) {
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (msg == WM_MOUSEMOVE) {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            if (g_tb_drag_seek && g_tb_has_seek) {
                float w = std::max(1.0f, (float)(g_tb_seek_rc.right - g_tb_seek_rc.left));
                g_tb_drag_ratio = std::clamp((float)(x - g_tb_seek_rc.left) / w, 0.0f, 1.0f);
                return 0;
            }
            int hid = 0;
            POINT pt{ x, y };
            for (const auto &h : g_tb_hits) {
                if (PtInRect(&h.rc, pt)) { hid = h.id; break; }
            }
            g_tb_hover_id = hid;
            return 0;
        }
        if (msg == WM_LBUTTONDOWN) {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            POINT pt{ x, y };
            auto snap = get_snap();
            for (const auto &h : g_tb_hits) {
                if (!PtInRect(&h.rc, pt)) continue;
                if (h.id == 10 && g_tb_has_seek && snap.dur_ms > 0) {
                    g_tb_drag_seek = true;
                    SetCapture(hwnd);
                    float w = std::max(1.0f, (float)(g_tb_seek_rc.right - g_tb_seek_rc.left));
                    g_tb_drag_ratio = std::clamp((float)(x - g_tb_seek_rc.left) / w, 0.0f, 1.0f);
                    return 0;
                }
                if (h.id == 1) { g_pending_cmd.store(6); wake_gsmtc(); return 0; }
                if (h.id == 2 && snap.can_prev) { g_pending_cmd.store(1); wake_gsmtc(); return 0; }
                if (h.id == 3) { g_tb_play_pulse.snap(0.76f); g_tb_play_pulse.target = 1.0f; g_pending_cmd.store(2); wake_gsmtc(); return 0; }
                if (h.id == 4 && snap.can_next) { g_pending_cmd.store(3); wake_gsmtc(); return 0; }
                if (h.id == 5) { g_pending_cmd.store(7); wake_gsmtc(); return 0; }
                if (h.id == 6 && snap.available) {
                    toggle_track_liked(snap.title, snap.artist);
                    g_tb_like_pulse.snap(0.70f); g_tb_like_pulse.target = 1.0f;
                    return 0;
                }
                return 0;
            }
            toggle_popup(false);
            return 0;
        }
        if (msg == WM_LBUTTONUP) {
            if (g_tb_drag_seek) {
                g_tb_drag_seek = false;
                ReleaseCapture();
                auto snap = get_snap();
                if (snap.dur_ms > 0) {
                    g_pending_seek_ms.store((int64_t)(g_tb_drag_ratio * snap.dur_ms));
                    g_pending_cmd.store(4);
                    wake_gsmtc();
                }
            }
            return 0;
        }
        if (msg == WM_CAPTURECHANGED) { g_tb_drag_seek = false; return 0; }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_USER + 42:
        if (!cfg::get().mod_media_enabled) return 0;
        if (cfg::get().media_hide_fullscreen && ui::is_fullscreen_on(FindWindowW(L"Shell_TrayWnd", nullptr))) return 0;
        toggle_popup(false);
        return 0;
    case WM_USER + 43:
        if (!cfg::get().mod_media_enabled) return 0;
        if (cfg::get().media_hide_fullscreen && ui::is_fullscreen_on(FindWindowW(L"Shell_TrayWnd", nullptr))) return 0;
        toggle_popup(true);
        return 0;
    case WM_TIMER: {
        if (!cfg::get().mod_media_enabled) {
            if (g_tb_shown) { ShowWindow(g_tb_hwnd, SW_HIDE); g_tb_shown = false; }
            if (g_visible) { g_visible = g_closing = false; ShowWindow(hwnd, SW_HIDE); g_surf.close_rt(); }
            g_vis_paused.store(true);
            return 0;
        }
        double now_s = ui::now_sec();
        float dt = (float)(now_s - g_last_t); g_last_t = now_s;
        ULONGLONG now = GetTickCount64();
        static ULONGLONG s_last_fs_ms = 0;
        if (now - s_last_fs_ms > 250 || g_tb_fs_hidden) {
            s_last_fs_ms = now;
            HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
            if (cfg::get().media_hide_fullscreen && taskbar && ui::is_fullscreen_on(taskbar)) {
                if (g_tb_shown) { ShowWindow(g_tb_hwnd, SW_HIDE); g_tb_shown = false; }
                if (g_visible) { g_visible = g_closing = false; g_last_win_y = -99999; g_last_win_h = -1; g_last_alpha = -1; ShowWindow(hwnd, SW_HIDE); g_surf.close_rt(); }
                g_vis_paused.store(true);
                if (!g_tb_fs_hidden) { g_tb_fs_hidden = true; SetTimer(hwnd, 1, 500, nullptr); }
                return 0;
            }
            if (g_tb_fs_hidden) {
                g_tb_fs_hidden = false;
                g_vis_paused.store(false);
                SetTimer(hwnd, 1, g_frame_ms, nullptr);
            }
        }
        render_taskbar(dt);
        if (g_visible) {
            POINT pt; GetCursorPos(&pt); RECT rc{};
            bool over = GetWindowRect(hwnd, &rc) && PtInRect(&rc, pt);
            if (!g_closing && (over || g_drag_seek)) g_last_input_ms = now;
            else if (!g_closing && now - g_last_input_ms > HIDE_MS) { g_closing = true; g_open_tr.close(now_s); }
            bool show_h = (g_hover_ctrl >= 1 && g_hover_ctrl <= 3);
            if (show_h) g_hover_x.target = g_hover_ctrl == 1 ? 181.0f : (g_hover_ctrl == 2 ? 227.0f : 273.0f);
            g_hover_a.target = show_h ? 1.0f : 0.0f;
            auto snap_l = get_snap();
            bool has_lyr = snap_l.available && !lyric_at_s(snap_l.lyr_key, live_pos_ms(snap_l, now_s) / 1000.0).empty();
            g_pop_h.target = has_lyr ? (float)MED_H_LYR : (float)MED_H;
            bool m = g_open_tr.step(now_s);
            m |= g_hover_x.step(dt);
            m |= g_hover_a.step_norm(dt);
            m |= g_play_pulse.step_norm(dt);
            m |= g_pop_h.step(dt);
            m |= g_verse_p.step_norm(dt);
            if (g_closing && g_open_tr.progress <= 0.004f) {
                g_visible = g_closing = false; g_last_win_y = -99999; g_last_win_h = -1; g_last_alpha = -1;
                ShowWindow(hwnd, SW_HIDE); g_surf.close_rt();
                SetTimer(hwnd, 1, g_frame_ms, nullptr);
            } else render_popup();
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (g_drag_seek) {
            g_drag_ratio = std::clamp((x - 112.0f) / (MED_W - 126.0f), 0.0f, 1.0f);
            g_last_input_ms = GetTickCount64();
        } else {
            g_hover_ctrl = hit_ctrl(x, y);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        g_last_input_ms = GetTickCount64();
        auto snap = get_snap();
        if (snap.can_seek && y >= 52 && y <= 69 && x >= 112 && x <= MED_W - 14) {
            g_drag_seek = true; SetCapture(hwnd);
            g_drag_ratio = std::clamp((x - 112.0f) / (MED_W - 126.0f), 0.0f, 1.0f);
        } else {
            int c = hit_ctrl(x, y);
            if (c == 4) { g_closing = true; g_open_tr.close(ui::now_sec()); }
            else if (c == 5 && snap.sources > 1) { g_pending_cmd.store(5); wake_gsmtc(); }
            else if (c == 1 && snap.can_prev) { g_pending_cmd.store(1); wake_gsmtc(); }
            else if (c == 3 && snap.can_next) { g_pending_cmd.store(3); wake_gsmtc(); }
            else if (c == 2) { g_play_pulse.snap(0.76f); g_play_pulse.target = 1.0f; g_pending_cmd.store(2); wake_gsmtc(); }
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_drag_seek) {
            g_drag_seek = false; ReleaseCapture();
            auto snap = get_snap();
            if (snap.dur_ms > 0) { g_pending_seek_ms.store((int64_t)(g_drag_ratio * snap.dur_ms)); g_pending_cmd.store(4); wake_gsmtc(); }
        }
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int run_media_module(HINSTANCE hi) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_theme.refresh();
    g_eng.init();

    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"CppMediaPillWnd";
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        L"CppMediaPillWnd", L"Media", WS_POPUP, -32000, -32000, MED_W, MED_H, nullptr, nullptr, hi, nullptr);
    ui::dark_frame(g_hwnd, true);
    ui::round_corners(g_hwnd, true);
    ui::disable_dwm_transitions(g_hwnd);
    ui::apply_acrylic(g_hwnd, true, 0);
    SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);

    g_tb_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        L"CppMediaPillWnd", L"MediaTaskbarWidget", WS_POPUP, -32000, -32000, g_tb_w, TB_H, nullptr, nullptr, hi, nullptr);
    ui::border_none(g_tb_hwnd);
    ui::round_corners(g_tb_hwnd, false);
    ui::extend_glass(g_tb_hwnd);
    ui::apply_acrylic(g_tb_hwnd, g_theme.dark, 0);
    g_tb_surf.open(&g_eng, g_tb_hwnd, g_tb_w, g_tb_h);
    if (cfg::get().mod_media_enabled) layout_taskbar(g_tb_w, std::clamp(cfg::get().media_tb_height, 28, 46));

    g_gsmtc_wake = CreateEventW(nullptr, FALSE, TRUE, nullptr);
    g_lyr_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::thread tw(gsmtc_worker);
    std::thread tp(visualizer_worker);
    std::thread tl(lyrics_worker);
    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, hook_proc, hi, 0);
    g_last_t = ui::now_sec();
    g_frame_ms = ui::refresh_interval_ms();
    SetTimer(g_hwnd, 1, g_frame_ms, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    g_stop_worker.store(true);
    wake_gsmtc();
    wake_lyrics();
    tw.join(); tp.join(); tl.join();
    if (g_gsmtc_wake) CloseHandle(g_gsmtc_wake);
    if (g_lyr_wake) CloseHandle(g_lyr_wake);
    if (g_hook) UnhookWindowsHookEx(g_hook);
    CoUninitialize();
    return 0;
}
