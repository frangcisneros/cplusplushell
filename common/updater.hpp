#pragma once
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <functional>
#include <algorithm>
#include <cstdio>
#include <cstring>

#ifndef CPH_VERSION
#define CPH_VERSION "1.0.0"
#endif

namespace updater {

struct ReleaseInfo {
    bool checked = false;
    bool ok = false;
    bool has_update = false;
    std::string current_ver = CPH_VERSION;
    std::string latest_tag;       // e.g. "v1.1.0"
    std::string latest_ver;       // e.g. "1.1.0"
    std::string html_url;         // GitHub Release page URL
    std::string setup_name;       // e.g. "cplusplushell-Setup-v1.1.0.exe"
    std::string setup_url;        // Direct download URL
    std::string sums_url;         // SHA256SUMS.txt download URL
    std::wstring notes_preview;   // Short readable release summary
    std::wstring error;
};

// Shared cached state across supervisor & Settings UI (strictly in-memory, 0 telemetry!)
struct SharedState {
    std::mutex mtx;
    ReleaseInfo info;
    std::atomic<bool> checking{false};
    std::atomic<bool> installing{false};
    std::atomic<int> progress_pct{0}; // 0..100
    std::wstring status_text;
    ULONGLONG last_check_ms = 0;
    std::string notified_tag;
};

inline SharedState &state() {
    static SharedState s;
    return s;
}

inline std::wstring w_from_u8(const std::string &s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

inline bool parse_semver(const std::string &raw, int &maj, int &min, int &pat) {
    maj = min = pat = 0;
    size_t i = 0;
    while (i < raw.size() && (raw[i] == 'v' || raw[i] == 'V' || raw[i] == ' ')) ++i;
    int nums[3] = { 0, 0, 0 };
    int part = 0;
    bool any = false;
    while (i < raw.size() && part < 3) {
        if (raw[i] >= '0' && raw[i] <= '9') {
            nums[part] = nums[part] * 10 + (raw[i] - '0');
            any = true;
            ++i;
        } else if (raw[i] == '.') {
            ++part;
            ++i;
        } else {
            break;
        }
    }
    if (!any) return false;
    maj = nums[0]; min = nums[1]; pat = nums[2];
    return true;
}

inline bool is_newer_version(const std::string &remote, const std::string &current) {
    int rm = 0, rn = 0, rp = 0, cm = 0, cn = 0, cp = 0;
    if (!parse_semver(remote, rm, rn, rp)) return false;
    if (!parse_semver(current, cm, cn, cp)) return false;
    if (rm != cm) return rm > cm;
    if (rn != cn) return rn > cn;
    return rp > cp;
}

// Parse URL into host, port, path, https flag
struct ParsedUrl {
    std::wstring host;
    std::wstring path;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    bool https = true;
};

inline bool parse_url(const std::string &url, ParsedUrl &out) {
    std::wstring w = w_from_u8(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[2048]{};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;  uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(w.c_str(), (DWORD)w.size(), 0, &uc)) return false;
    out.host = host;
    out.path = path;
    if (uc.lpszExtraInfo && *uc.lpszExtraInfo) out.path += uc.lpszExtraInfo;
    out.port = uc.nPort;
    out.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    return !out.host.empty();
}

// Privacy-first read-only HTTPS GET (no cookies, no user info, follows HTTPS redirects)
inline bool http_get_string(const std::string &url, std::string &out, bool github_api = false) {
    out.clear();
    ParsedUrl u;
    if (!parse_url(url, u)) return false;
    HINTERNET hSes = WinHttpOpen(L"cplusplushell-updater/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSes) return false;
    WinHttpSetTimeouts(hSes, 6000, 6000, 8000, 12000);
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(hSes, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    bool ok = false;
    HINTERNET hCon = WinHttpConnect(hSes, u.host.c_str(), u.port, 0);
    if (hCon) {
        HINTERNET hReq = WinHttpOpenRequest(hCon, L"GET", u.path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            u.https ? WINHTTP_FLAG_SECURE : 0);
        if (hReq) {
            if (github_api) {
                WinHttpAddRequestHeaders(hReq, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
            }
            if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                DWORD code = 0, csz = sizeof(code);
                WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &code, &csz, WINHTTP_NO_HEADER_INDEX);
                if (code == 200) {
                    char buf[8192];
                    DWORD rd = 0;
                    while (WinHttpReadData(hReq, buf, sizeof(buf), &rd) && rd > 0) {
                        out.append(buf, rd);
                        if (out.size() > 2 * 1024 * 1024) break;
                    }
                    ok = !out.empty();
                }
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hCon);
    }
    WinHttpCloseHandle(hSes);
    return ok;
}

inline bool http_download_file(const std::string &url, const std::wstring &dest_path,
                               const std::function<void(int pct)> &on_progress) {
    ParsedUrl u;
    if (!parse_url(url, u)) return false;
    HINTERNET hSes = WinHttpOpen(L"cplusplushell-updater/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSes) return false;
    WinHttpSetTimeouts(hSes, 8000, 10000, 15000, 30000);
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(hSes, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    bool ok = false;
    HINTERNET hCon = WinHttpConnect(hSes, u.host.c_str(), u.port, 0);
    if (hCon) {
        HINTERNET hReq = WinHttpOpenRequest(hCon, L"GET", u.path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            u.https ? WINHTTP_FLAG_SECURE : 0);
        if (hReq) {
            if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                DWORD code = 0, csz = sizeof(code);
                WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &code, &csz, WINHTTP_NO_HEADER_INDEX);
                uint64_t total = 0;
                wchar_t clen[64]{}; DWORD clsz = sizeof(clen);
                if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                        clen, &clsz, WINHTTP_NO_HEADER_INDEX)) {
                    total = _wcstoui64(clen, nullptr, 10);
                }
                if (code == 200) {
                    HANDLE hf = CreateFileW(dest_path.c_str(), GENERIC_WRITE, 0, nullptr,
                                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (hf != INVALID_HANDLE_VALUE) {
                        uint8_t buf[32768];
                        DWORD rd = 0;
                        uint64_t got = 0;
                        bool write_ok = true;
                        while (WinHttpReadData(hReq, buf, sizeof(buf), &rd) && rd > 0) {
                            DWORD wr = 0;
                            if (!WriteFile(hf, buf, rd, &wr, nullptr) || wr != rd) { write_ok = false; break; }
                            got += rd;
                            if (got > 64ULL * 1024ULL * 1024ULL) { write_ok = false; break; }
                            if (on_progress && total > 0) {
                                int pct = (int)std::clamp<uint64_t>((got * 100ULL) / total, 1, 99);
                                on_progress(pct);
                            }
                        }
                        CloseHandle(hf);
                        if (write_ok && got > 65536) ok = true;
                        else DeleteFileW(dest_path.c_str());
                    }
                }
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hCon);
    }
    WinHttpCloseHandle(hSes);
    return ok;
}

// Compute lowercase hex SHA-256 of a local file using native Windows CNG (bcrypt.lib)
inline bool compute_file_sha256(const std::wstring &path, std::string &hex_out) {
    hex_out.clear();
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
            uint8_t buf[65536];
            DWORD rd = 0;
            bool read_ok = true;
            while (ReadFile(hf, buf, sizeof(buf), &rd, nullptr) && rd > 0) {
                if (BCryptHashData(hHash, buf, rd, 0) != 0) { read_ok = false; break; }
            }
            uint8_t digest[32]{};
            if (read_ok && BCryptFinishHash(hHash, digest, 32, 0) == 0) {
                static const char kHex[] = "0123456789abcdef";
                hex_out.reserve(64);
                for (int i = 0; i < 32; ++i) {
                    hex_out.push_back(kHex[(digest[i] >> 4) & 0xF]);
                    hex_out.push_back(kHex[digest[i] & 0xF]);
                }
                ok = true;
            }
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    CloseHandle(hf);
    return ok;
}

// Minimal JSON string field reader (handles escapes)
inline bool json_read_string_at(const std::string &j, size_t pos, std::string &out, size_t *end_pos = nullptr) {
    if (pos >= j.size() || j[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < j.size()) {
        char c = j[pos++];
        if (c == '"') { if (end_pos) *end_pos = pos; return true; }
        if (c == '\\' && pos < j.size()) {
            char e = j[pos++];
            if (e == 'n') out.push_back('\n');
            else if (e == 'r') {}
            else if (e == 't') out.push_back(' ');
            else if (e == '"' || e == '\\' || e == '/') out.push_back(e);
            else if (e == 'u' && pos + 4 <= j.size()) { pos += 4; out.push_back(' '); }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

inline bool json_get_top_str(const std::string &j, const char *key, std::string &out, size_t start = 0) {
    std::string pat = std::string("\"") + key + "\"";
    size_t p = j.find(pat, start);
    if (p == std::string::npos) return false;
    p = j.find(':', p + pat.size());
    if (p == std::string::npos) return false;
    ++p;
    while (p < j.size() && (j[p] == ' ' || j[p] == '\t' || j[p] == '\r' || j[p] == '\n')) ++p;
    return json_read_string_at(j, p, out);
}

inline ReleaseInfo check_latest_sync() {
    ReleaseInfo r;
    r.checked = true;
    r.current_ver = CPH_VERSION;
    std::string body;
    if (!http_get_string("https://api.github.com/repos/frangcisneros/cplusplushell/releases/latest", body, true)) {
        r.ok = false;
        r.error = L"No se pudo conectar con GitHub Releases";
        return r;
    }

    if (!json_get_top_str(body, "tag_name", r.latest_tag)) {
        r.ok = false;
        r.error = L"Respuesta de Release inv\u00e1lida";
        return r;
    }
    r.latest_ver = r.latest_tag;
    if (!r.latest_ver.empty() && (r.latest_ver[0] == 'v' || r.latest_ver[0] == 'V')) r.latest_ver.erase(0, 1);
    json_get_top_str(body, "html_url", r.html_url);

    // Extract short readable release summary (first meaningful non-header line)
    std::string raw_notes;
    if (json_get_top_str(body, "body", raw_notes)) {
        std::string clean;
        size_t s = 0;
        while (s < raw_notes.size()) {
            size_t nl = raw_notes.find('\n', s);
            std::string ln = (nl == std::string::npos) ? raw_notes.substr(s) : raw_notes.substr(s, nl - s);
            while (!ln.empty() && (ln.front() == ' ' || ln.front() == '#' || ln.front() == '*' || ln.front() == '-')) ln.erase(ln.begin());
            if (ln.size() > 8 && ln.find("Full Changelog") == std::string::npos && ln.find("What's Changed") == std::string::npos) {
                clean = ln;
                break;
            }
            if (nl == std::string::npos) break;
            s = nl + 1;
        }
        if (clean.size() > 140) clean = clean.substr(0, 137) + "...";
        r.notes_preview = w_from_u8(clean);
    }

    // Find assets[] -> cplusplushell-Setup-*.exe and SHA256SUMS.txt
    size_t ap = body.find("\"assets\"");
    if (ap != std::string::npos) {
        size_t pos = ap;
        while (true) {
            size_t np = body.find("\"browser_download_url\"", pos);
            if (np == std::string::npos) break;
            size_t colon = body.find(':', np + 22);
            if (colon == std::string::npos) break;
            size_t q = colon + 1;
            while (q < body.size() && (body[q] == ' ' || body[q] == '\t' || body[q] == '\n' || body[q] == '\r')) ++q;
            std::string dl_url;
            size_t endp = q;
            if (!json_read_string_at(body, q, dl_url, &endp)) break;
            pos = endp;

            size_t sl = dl_url.rfind('/');
            std::string fname = (sl != std::string::npos) ? dl_url.substr(sl + 1) : dl_url;
            if (fname.find("cplusplushell-Setup-") == 0 && fname.size() > 4 && fname.substr(fname.size() - 4) == ".exe") {
                r.setup_name = fname;
                r.setup_url = dl_url;
            } else if (fname == "SHA256SUMS.txt") {
                r.sums_url = dl_url;
            }
        }
    }

    r.ok = true;
    r.has_update = is_newer_version(r.latest_ver, r.current_ver) && !r.setup_url.empty();
    return r;
}

inline void update_cached(const ReleaseInfo &r) {
    auto &st = state();
    std::lock_guard<std::mutex> lk(st.mtx);
    st.info = r;
    st.last_check_ms = GetTickCount64();
}

inline ReleaseInfo get_cached() {
    auto &st = state();
    std::lock_guard<std::mutex> lk(st.mtx);
    return st.info;
}

// Download, verify SHA-256 against SHA256SUMS.txt, and launch Inno Setup in /SILENT upgrade mode!
inline bool download_and_install_sync(const ReleaseInfo &r,
                                      const std::function<void(int pct, const std::wstring &status)> &on_state,
                                      std::wstring &err_out) {
    err_out.clear();
    if (r.setup_url.empty() || r.setup_name.empty()) {
        err_out = L"No se encontr\u00f3 el instalador .exe en el Release";
        return false;
    }

    wchar_t tmp_dir[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, tmp_dir) == 0) {
        err_out = L"No se pudo acceder a la carpeta temporal";
        return false;
    }
    std::wstring dest = std::wstring(tmp_dir) + w_from_u8(r.setup_name);

    if (on_state) on_state(2, L"Descargando instalador\u2026");
    if (!http_download_file(r.setup_url, dest, [&](int pct) {
            if (on_state) {
                wchar_t b[64];
                swprintf_s(b, L"Descargando %s\u2026 %d%%", w_from_u8(r.latest_tag).c_str(), pct);
                on_state(pct, b);
            }
        })) {
        err_out = L"Fall\u00f3 la descarga del instalador desde GitHub";
        return false;
    }

    // Verify SHA-256 integrity if SHA256SUMS.txt is published in the release
    if (!r.sums_url.empty()) {
        if (on_state) on_state(96, L"Verificando integridad SHA-256\u2026");
        std::string sums_txt;
        if (http_get_string(r.sums_url, sums_txt, false)) {
            std::string expected;
            size_t s = 0;
            while (s < sums_txt.size()) {
                size_t nl = sums_txt.find('\n', s);
                std::string ln = (nl == std::string::npos) ? sums_txt.substr(s) : sums_txt.substr(s, nl - s);
                if (ln.find(r.setup_name) != std::string::npos && ln.size() >= 64) {
                    expected = ln.substr(0, 64);
                    break;
                }
                if (nl == std::string::npos) break;
                s = nl + 1;
            }
            if (expected.size() == 64) {
                std::string actual;
                if (!compute_file_sha256(dest, actual) || _stricmp(actual.c_str(), expected.c_str()) != 0) {
                    DeleteFileW(dest.c_str());
                    err_out = L"Error de verificaci\u00f3n SHA-256 \u2014 actualizaci\u00f3n cancelada por seguridad";
                    return false;
                }
            }
        }
    }

    if (on_state) on_state(100, L"Instalando actualizaci\u00f3n y reiniciando\u2026");
    // /SILENT shows a minimal progress bar with zero clicks; Inno Setup stops old cplusplushell.exe,
    // replaces files preserving %APPDATA%\PlasmaAudioPill, and automatically relaunches the new version!
    HINSTANCE res = ShellExecuteW(nullptr, L"open", dest.c_str(),
                                  L"/SILENT /CLOSEAPPLICATIONS /NORESTART", nullptr, SW_SHOWNORMAL);
    if ((INT_PTR)res <= 32) {
        err_out = L"No se pudo iniciar el instalador descargado";
        return false;
    }
    return true;
}

} // namespace updater
