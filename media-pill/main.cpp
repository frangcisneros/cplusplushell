#include "../common/d2d.hpp"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <complex>
#include <array>

using namespace winrt;
using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Storage::Streams;

static constexpr int MED_W = 348;
static constexpr int MED_H = 108;
static constexpr int VIS_BARS = 10;
static constexpr float VIS_AREA_W = 50.0f;
static constexpr float VIS_BW = 3.0f;
static constexpr int TB_H = 40;
static constexpr ULONGLONG HIDE_MS = 3200;

struct MediaSnap {
    bool available = false;
    bool playing = false;
    bool can_seek = false;
    int64_t pos_ms = 0;
    int64_t dur_ms = 0;
    std::wstring title;
    std::wstring artist;
    std::vector<uint8_t> thumb;
    uint64_t thumb_key = 0;
};

static std::mutex g_snap_mtx;
static MediaSnap g_snap;
static std::atomic<int> g_pending_cmd{0}; // 1=prev,2=play/pause,3=next,4=seek
static std::atomic<int64_t> g_pending_seek_ms{0};
static std::atomic<bool> g_stop_worker{false};
static std::atomic<bool> g_vis_paused{false};
static std::mutex g_bands_mtx;
static std::array<float, VIS_BARS> g_target_bands{};
static HWND g_hwnd = nullptr, g_tb_hwnd = nullptr;

static uint64_t hash_key(const std::wstring &t, const std::wstring &a) {
    uint64_t h = 1469598103934665603ULL;
    for (wchar_t c : t) { h ^= (uint64_t)c; h *= 1099511628211ULL; }
    h ^= 0xFF; h *= 1099511628211ULL;
    for (wchar_t c : a) { h ^= (uint64_t)c; h *= 1099511628211ULL; }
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

static void gsmtc_worker() {
    init_apartment(apartment_type::multi_threaded);
    GlobalSystemMediaTransportControlsSessionManager mgr{ nullptr };
    try { mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get(); } catch (...) {}
    uint64_t last_thumb_key = 0;
    std::vector<uint8_t> cached_thumb;

    while (!g_stop_worker.load()) {
        try {
            if (!mgr) mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            auto sess = mgr ? mgr.GetCurrentSession() : nullptr;

            // Dispatch pending media commands directly to GSMTC
            int cmd = g_pending_cmd.exchange(0);
            if (cmd != 0 && sess) {
                if (cmd == 1) sess.TrySkipPreviousAsync().get();
                else if (cmd == 2) sess.TryTogglePlayPauseAsync().get();
                else if (cmd == 3) sess.TrySkipNextAsync().get();
                else if (cmd == 4) sess.TryChangePlaybackPositionAsync(g_pending_seek_ms.load() * 10000LL).get();
            } else if (cmd != 0) {
                INPUT inp[2] = {};
                WORD vk = cmd == 1 ? VK_MEDIA_PREV_TRACK : (cmd == 2 ? VK_MEDIA_PLAY_PAUSE : VK_MEDIA_NEXT_TRACK);
                inp[0].type = INPUT_KEYBOARD; inp[0].ki.wVk = vk;
                inp[1].type = INPUT_KEYBOARD; inp[1].ki.wVk = vk; inp[1].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(2, inp, sizeof(INPUT));
            }

            MediaSnap next;
            if (sess) {
                auto props = sess.TryGetMediaPropertiesAsync().get();
                auto pb = sess.GetPlaybackInfo();
                auto tl = sess.GetTimelineProperties();
                next.available = true;
                next.title = props.Title().c_str();
                next.artist = props.Artist().c_str();
                next.playing = pb && (pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing);
                if (tl) {
                    int64_t start_t = tl.StartTime().count();
                    int64_t end_t = tl.EndTime().count();
                    int64_t pos_t = tl.Position().count();
                    next.dur_ms = (end_t - start_t) / 10000LL;
                    next.pos_ms = std::clamp<int64_t>((pos_t - start_t) / 10000LL, 0, std::max<int64_t>(0, next.dur_ms));
                    next.can_seek = next.dur_ms > 0;
                }
                uint64_t tk = hash_key(next.title, next.artist);
                if (tk != last_thumb_key || cached_thumb.empty()) {
                    auto bytes = read_thumb(props.Thumbnail());
                    if (!bytes.empty()) {
                        cached_thumb = std::move(bytes);
                        last_thumb_key = tk;
                    } else if (tk != last_thumb_key) {
                        cached_thumb.clear();
                        last_thumb_key = tk;
                    }
                }
                next.thumb = cached_thumb;
                next.thumb_key = cached_thumb.empty() ? 0 : last_thumb_key;
            } else {
                cached_thumb.clear();
                last_thumb_key = 0;
            }
            {
                std::lock_guard<std::mutex> lk(g_snap_mtx);
                g_snap = std::move(next);
            }
        } catch (...) {}
        Sleep(220);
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

static void visualizer_worker() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator *en = nullptr;
    IMMDevice *dev = nullptr;
    IAudioClient *ac = nullptr;
    IAudioCaptureClient *cap = nullptr;
    WAVEFORMATEX *fmt = nullptr;

    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) && en &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) && dev &&
        SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void **)&ac)) && ac &&
        SUCCEEDED(ac->GetMixFormat(&fmt)) && fmt &&
        SUCCEEDED(ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 400000, 0, fmt, nullptr)) &&
        SUCCEEDED(ac->GetService(IID_PPV_ARGS(&cap))) && cap) {

        const int channels = std::max<int>(1, fmt->nChannels);
        const bool is_float = (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
            (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && fmt->wBitsPerSample == 32);
        const float sr = (float)fmt->nSamplesPerSec;

        // Precompute Hann window
        std::array<float, FFT_N> hann{};
        for (int i = 0; i < FFT_N; ++i) hann[i] = 0.5f * (1.0f - cosf(2.0f * kPi * i / (FFT_N - 1)));

        // 10 logarithmic frequency bands (Hz): sub-bass -> air/treble
        static constexpr float kBandEdges[VIS_BARS + 1] = {
            35.0f, 75.0f, 140.0f, 250.0f, 440.0f, 780.0f, 1380.0f, 2450.0f, 4400.0f, 7800.0f, 14000.0f
        };
        // Perceptual tilt so mids & highs dance energetically alongside bass.
        static constexpr float kTilt[VIS_BARS] = { 0.65f, 0.80f, 0.95f, 1.25f, 1.65f, 2.25f, 3.0f, 4.1f, 5.6f, 7.6f };

        std::array<float, FFT_N> ring{};
        int ring_pos = 0;
        float running_peak = 0.08f;
        std::array<std::complex<float>, FFT_N> buf{};

        bool running = true;
        ac->Start();
        while (!g_stop_worker.load()) {
            if (g_vis_paused.load()) {
                if (running) {
                    ac->Stop();
                    running = false;
                    std::lock_guard<std::mutex> lk(g_bands_mtx);
                    g_target_bands.fill(0.0f);
                }
                Sleep(150);
                continue;
            }
            if (!running) { ac->Start(); running = true; }
            UINT32 pkt = 0;
            bool got_audio = false;
            while (SUCCEEDED(cap->GetNextPacketSize(&pkt)) && pkt > 0) {
                BYTE *data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED(cap->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                got_audio = true;
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    for (UINT32 f = 0; f < frames; ++f) {
                        ring[ring_pos] = 0.0f;
                        ring_pos = (ring_pos + 1) % FFT_N;
                    }
                } else if (is_float) {
                    const float *pf = reinterpret_cast<const float *>(data);
                    for (UINT32 f = 0; f < frames; ++f) {
                        float sum = 0.0f;
                        for (int c = 0; c < channels; ++c) sum += pf[f * channels + c];
                        ring[ring_pos] = sum / (float)channels;
                        ring_pos = (ring_pos + 1) % FFT_N;
                    }
                } else if (fmt->wBitsPerSample == 16) {
                    const int16_t *pi = reinterpret_cast<const int16_t *>(data);
                    for (UINT32 f = 0; f < frames; ++f) {
                        float sum = 0.0f;
                        for (int c = 0; c < channels; ++c) sum += pi[f * channels + c] / 32768.0f;
                        ring[ring_pos] = sum / (float)channels;
                        ring_pos = (ring_pos + 1) % FFT_N;
                    }
                }
                cap->ReleaseBuffer(frames);
            }

            if (got_audio) {
                for (int i = 0; i < FFT_N; ++i) {
                    float s = ring[(ring_pos + i) % FFT_N] * hann[i];
                    buf[i] = std::complex<float>(s, 0.0f);
                }
                compute_fft(buf);

                float frame_max = 0.0f;
                std::array<float, VIS_BARS> raw{};
                for (int b = 0; b < VIS_BARS; ++b) {
                    int k0 = std::clamp((int)floorf(kBandEdges[b] * FFT_N / sr), 1, FFT_N / 2 - 1);
                    int k1 = std::clamp((int)ceilf(kBandEdges[b + 1] * FFT_N / sr), k0 + 1, FFT_N / 2);
                    float energy = 0.0f;
                    int cnt = 0;
                    for (int k = k0; k < k1; ++k) {
                        float mag = std::abs(buf[k]) / (FFT_N * 0.25f);
                        energy += mag * mag;
                        ++cnt;
                    }
                    float rms = cnt > 0 ? sqrtf(energy / (float)cnt) : 0.0f;
                    raw[b] = rms * kTilt[b];
                    if (raw[b] > frame_max) frame_max = raw[b];
                }
                if (frame_max > running_peak) running_peak = frame_max;
                else running_peak = std::max(0.03f, running_peak * 0.992f);

                std::array<float, VIS_BARS> norm{};
                for (int b = 0; b < VIS_BARS; ++b) {
                    float v = raw[b] / running_peak;
                    norm[b] = std::clamp(powf(v, 0.58f), 0.0f, 1.0f);
                }
                {
                    std::lock_guard<std::mutex> lk(g_bands_mtx);
                    g_target_bands = norm;
                }
            } else {
                std::lock_guard<std::mutex> lk(g_bands_mtx);
                for (int b = 0; b < VIS_BARS; ++b) g_target_bands[b] *= 0.85f;
            }
            Sleep(12);
        }
        ac->Stop();
    }
    if (fmt) CoTaskMemFree(fmt);
    if (cap) cap->Release();
    if (ac) ac->Release();
    if (dev) dev->Release();
    if (en) en->Release();
    CoUninitialize();
}

static std::wstring fmt_time(int64_t ms) {
    int64_t sec = std::max<int64_t>(0, ms / 1000);
    int64_t m = sec / 60, s = sec % 60;
    wchar_t b[32]; swprintf_s(b, L"%lld:%02lld", m, s); return b;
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
static ULONGLONG g_last_ms = 0, g_last_input_ms = 0;
static bool g_tb_fs_hidden = false;
static float g_vis[VIS_BARS] = {};
static int g_tb_w = 220;

static ui::Spring g_open_p(0.0f, 360.0f, 30.0f);
static ui::Spring g_hover_x(221.0f, 480.0f, 36.0f);
static ui::Spring g_hover_a(0.0f, 360.0f, 32.0f);
static ui::Spring g_play_pulse(1.0f, 520.0f, 26.0f);

static int compute_tb_width(const MediaSnap &snap) {
    std::wstring title = snap.available && !snap.title.empty() ? snap.title : L"Media";
    std::wstring artist = snap.available && !snap.artist.empty() ? snap.artist : L"No player";
    float tw = std::max(g_tb_surf.measure(title, 12.5f, 500), g_tb_surf.measure(artist, 11.5f, 400));
    float text_w = std::clamp(tw + 2.0f, 60.0f, 176.0f);
    // Exact tight rhythm: 6 pad + 32 cover + 8 gap + text_w + 8 gap + 50 vis + 6 pad
    return (int)ceilf(6.0f + 32.0f + 8.0f + text_w + 8.0f + VIS_AREA_W + 6.0f);
}

static void layout_taskbar(int w) {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!taskbar || !g_tb_hwnd) return;
    if (ui::is_fullscreen_on(taskbar)) {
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
    int y = tr.top + ((tr.bottom - tr.top) - TB_H) / 2;
    RECT cur{};
    if (!g_tb_shown || !GetWindowRect(g_tb_hwnd, &cur) || cur.left != x || cur.top != y || (cur.right - cur.left) != w) {
        SetWindowPos(g_tb_hwnd, HWND_TOPMOST, x, y, w, TB_H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        g_tb_shown = true;
        g_tb_w = w;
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

static void render_taskbar(float dt) {
    auto snap = get_snap();
    int tb_w = compute_tb_width(snap);
    layout_taskbar(tb_w);
    g_tb_surf.resize(tb_w, TB_H);
    POINT pt; GetCursorPos(&pt); RECT rc{};
    g_tb_hover = GetWindowRect(g_tb_hwnd, &rc) && PtInRect(&rc, pt);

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
    }

    if (!g_tb_surf.begin()) return;
    g_tb_surf.clear(0, 0, 0, 0);
    g_tb_surf.update_art(snap.thumb, snap.thumb_key);

    // Album-art dominant color for the visualizer (matches original Rust setting!).
    float ac_r = g_theme.ar, ac_g = g_theme.ag, ac_b = g_theme.ab;
    g_tb_surf.art_accent(g_theme.dark, g_theme.ar, g_theme.ag, g_theme.ab, ac_r, ac_g, ac_b);

    float fg = g_theme.fg();
    if (g_tb_hover) {
        g_tb_surf.fill_round(0.5f, 2.5f, (float)tb_w - 1.0f, (float)TB_H - 5.0f, ui::ds::R_ITEM, fg, fg, fg, g_theme.dark ? ui::ds::HOVER_DARK : ui::ds::HOVER_LIGHT);
    }

    // Tight 32x32 rounded album cover (exact original proportions)
    float cover_x = 6.0f, cover_sz = 32.0f, cover_y = (TB_H - cover_sz) * 0.5f;
    if (!g_tb_surf.draw_art(cover_x, cover_y, cover_sz, cover_sz, ui::ds::R_THUMB, 1.0f)) {
        g_tb_surf.fill_round(cover_x, cover_y, cover_sz, cover_sz, ui::ds::R_THUMB, ac_r, ac_g, ac_b, g_theme.dark ? 0.28f : 0.18f);
        g_tb_surf.icon_music_note(cover_x + cover_sz * 0.5f, TB_H * 0.5f, 16.0f, ac_r, ac_g, ac_b, 1.0f);
    } else {
        g_tb_surf.stroke_round(cover_x + 0.5f, cover_y + 0.5f, cover_sz - 1.0f, cover_sz - 1.0f, ui::ds::R_THUMB, ui::ds::BORDER_W, fg, fg, fg, 0.10f);
    }

    float text_x = cover_x + cover_sz + ui::ds::SP_SM;
    float vx0 = (float)tb_w - VIS_AREA_W - 6.0f;
    float text_w = std::max(0.0f, vx0 - ui::ds::SP_SM - text_x);
    std::wstring title = snap.available && !snap.title.empty() ? snap.title : L"Media";
    std::wstring artist = snap.available && !snap.artist.empty() ? snap.artist : (snap.available ? L"Playing" : L"No player");
    g_tb_surf.text(title, text_x, 4.0f, text_w, 16.0f, 12.5f, 500, 0, fg, fg, fg, 0.96f);
    g_tb_surf.text(artist, text_x, 19.0f, text_w, 16.0f, 11.5f, 400, 0, fg, fg, fg, g_theme.sec_a());

    // 10 tight album-art-colored WASAPI FFT bars (matches original Rust paint.rs!)
    float gap = std::clamp((VIS_AREA_W - VIS_BARS * VIS_BW) / (float)(VIS_BARS - 1), 1.0f, 3.0f);
    float total = VIS_BARS * VIS_BW + (VIS_BARS - 1) * gap;
    float start = vx0 + (VIS_AREA_W - total) * 0.5f;
    for (int i = 0; i < VIS_BARS; ++i) {
        float bh = 3.0f + std::clamp(g_vis[i], 0.0f, 1.0f) * 20.0f;
        float bx = start + i * (VIS_BW + gap);
        g_tb_surf.fill_round(bx, TB_H * 0.5f - bh * 0.5f, VIS_BW, bh, VIS_BW * 0.5f, ac_r, ac_g, ac_b, active ? 0.94f : 0.35f);
    }
    g_tb_surf.end();
}

static void render_popup() {
    if (!g_visible) return;
    auto snap = get_snap();
    float op = std::clamp(g_open_p.value, 0.0f, 1.0f);
    float ha = std::clamp(g_hover_a.value, 0.0f, 1.0f);
    float pp = std::max(0.5f, g_play_pulse.value);
    int dy = (int)lroundf(28.0f * (1.0f - op));
    SetLayeredWindowAttributes(g_hwnd, 0, (BYTE)(op * 255.0f + 0.5f), LWA_ALPHA);
    SetWindowPos(g_hwnd, nullptr, g_base_x, g_base_y + dy, MED_W, MED_H, SWP_NOZORDER | SWP_NOACTIVATE);

    if (!g_surf.begin()) return;
    g_surf.clear(0, 0, 0, 0);
    g_surf.update_art(snap.thumb, snap.thumb_key);

    // Use album-art dominant color for popup accent/seekbar too.
    float ac_r = g_theme.ar, ac_g = g_theme.ag, ac_b = g_theme.ab;
    g_surf.art_accent(g_theme.dark, g_theme.ar, g_theme.ag, g_theme.ab, ac_r, ac_g, ac_b);

    // Subtle album art ambient veil + unified glass tint
    if (g_theme.dark) g_surf.fill_round(0, 0, MED_W, MED_H, ui::ds::R_CARD, 18/255.f, 18/255.f, 20/255.f, ui::ds::GLASS_DARK);
    else g_surf.fill_round(0, 0, MED_W, MED_H, ui::ds::R_CARD, 248/255.f, 248/255.f, 250/255.f, ui::ds::GLASS_LIGHT);
    if (g_surf.art_bmp) {
        g_surf.draw_art_bg(MED_W, MED_H, g_theme.dark ? 0.14f : 0.09f);
    }

    float fg = g_theme.fg();
    // Crisp 80x80 rounded album cover (uniform 14px inset margin!)
    if (!g_surf.draw_art(14.0f, 14.0f, 80.0f, 80.0f, ui::ds::R_MEDIA, 1.0f)) {
        g_surf.fill_round(14.0f, 14.0f, 80.0f, 80.0f, ui::ds::R_MEDIA, ac_r, ac_g, ac_b, g_theme.dark ? 0.28f : 0.18f);
        g_surf.icon_music_note(54.0f, 54.0f, 36.0f, ac_r, ac_g, ac_b, 0.96f);
    } else {
        g_surf.stroke_round(14.5f, 14.5f, 79.0f, 79.0f, ui::ds::R_MEDIA, ui::ds::BORDER_W, fg, fg, fg, g_theme.dark ? 0.14f : 0.10f);
    }

    std::wstring title = snap.available && !snap.title.empty() ? snap.title : L"Media Controls";
    std::wstring artist = snap.available && !snap.artist.empty() ? snap.artist : L"No active player";
    g_surf.text(title, 108.0f, 14.0f, MED_W - 140.0f, 22.0f, 14.5f, 600, 0, fg, fg, fg, 0.98f);
    g_surf.text(artist, 108.0f, 35.0f, MED_W - 140.0f, 18.0f, 12.5f, 400, 0, fg, fg, fg, g_theme.sec_a());

    // Close X (native Segoe Fluent Icon)
    g_surf.icon_close(MED_W - 18.0f, 18.0f, 10.5f, fg, fg, fg, 0.65f);

    // Seekbar (album-art accent color, tabular timestamps!)
    float sx = 108.0f, sw = MED_W - 122.0f, sy = 60.0f;
    float ratio = g_drag_seek ? g_drag_ratio : (snap.dur_ms > 0 ? std::clamp((float)snap.pos_ms / (float)snap.dur_ms, 0.0f, 1.0f) : 0.0f);
    g_surf.fill_round(sx, sy - 2.0f, sw, 4.0f, 2.0f, fg, fg, fg, ui::ds::TRACK_A);
    g_surf.fill_round(sx, sy - 2.0f, sw * ratio, 4.0f, 2.0f, ac_r, ac_g, ac_b, 1.0f);
    if (snap.can_seek) {
        g_surf.fill_circle(sx + sw * ratio, sy, g_drag_seek ? 6.0f : 4.5f, ac_r, ac_g, ac_b, 1.0f);
        g_surf.text_tabular(fmt_time(snap.pos_ms), sx, sy + 5.0f, 50.0f, 14.0f, 10.5f, 400, 0, fg, fg, fg, 0.56f);
        g_surf.text_tabular(fmt_time(snap.dur_ms), sx + sw - 50.0f, sy + 5.0f, 50.0f, 14.0f, 10.5f, 400, 2, fg, fg, fg, 0.56f);
    }

    // Gliding control hover pill (optically centered under seekbar x=108..334 -> center 221)
    if (ha > 0.01f) {
        g_surf.fill_round(g_hover_x.value - 18.0f, 72.0f, 36.0f, 28.0f, ui::ds::R_ITEM, fg, fg, fg, (g_theme.dark ? 0.13f : 0.08f) * ha);
    }
    float cy = 86.0f;
    g_surf.icon_prev(175.0f, cy, 13.0f, fg, fg, fg, 0.94f);
    if (snap.playing) g_surf.icon_pause(221.0f, cy, 14.5f * pp, fg, fg, fg, 0.98f);
    else g_surf.icon_play(221.0f, cy, 14.5f * pp, fg, fg, fg, 0.98f);
    g_surf.icon_next(267.0f, cy, 13.0f, fg, fg, fg, 0.94f);

    g_surf.stroke_round(0.5f, 0.5f, MED_W - 1.0f, MED_H - 1.0f, ui::ds::R_CARD, ui::ds::BORDER_W, fg, fg, fg, g_theme.dark ? ui::ds::RIM_DARK : ui::ds::RIM_LIGHT);
    g_surf.end();
}

static void toggle_popup(bool force_open) {
    if (g_visible && !g_closing && !force_open) { g_closing = true; g_open_p.target = 0.0f; return; }
    g_theme.refresh();
    RECT wa{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_base_x = wa.left + 16;
    g_base_y = wa.bottom - MED_H - 16;
    if (!g_visible) {
        ui::dark_frame(g_hwnd, g_theme.dark);
        ui::apply_acrylic(g_hwnd, g_theme.dark, g_theme.dark ? 185 : 210);
        g_surf.open(&g_eng, g_hwnd, MED_W, MED_H);
        g_open_p.snap(0.0f); g_open_p.target = 1.0f;
        g_visible = true; g_closing = false;
        SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);
        SetWindowPos(g_hwnd, HWND_TOPMOST, g_base_x, g_base_y + 28, MED_W, MED_H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else if (g_closing) { g_closing = false; g_open_p.target = 1.0f; }
    g_last_input_ms = GetTickCount64();
}

static int hit_ctrl(int x, int y) {
    if (x >= MED_W - 30 && x <= MED_W - 6 && y >= 6 && y <= 28) return 4;
    if (y >= 72 && y <= 102) {
        if (x >= 156 && x <= 193) return 1;
        if (x >= 202 && x <= 240) return 2;
        if (x >= 249 && x <= 286) return 3;
    }
    return 0;
}
static LRESULT CALLBACK hook_proc(int code, WPARAM wp, LPARAM lp) {
    if (code >= 0) {
        auto *kb = (KBDLLHOOKSTRUCT *)lp;
        // Accept both physical and driver-injected media keys (headsets / Bluetooth / FN layers).
        if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
            if (kb->vkCode == VK_MEDIA_PLAY_PAUSE || kb->vkCode == VK_MEDIA_NEXT_TRACK || kb->vkCode == VK_MEDIA_PREV_TRACK)
                PostMessageW(g_hwnd, WM_USER + 41, kb->vkCode, 0);
            else if (kb->vkCode == 'M' && (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_MENU) & 0x8000))
                PostMessageW(g_hwnd, WM_USER + 42, 0, 0);
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (hwnd == g_tb_hwnd) {
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (msg == WM_LBUTTONDOWN) { toggle_popup(false); return 0; }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_USER + 41:
        if (ui::is_fullscreen_on(FindWindowW(L"Shell_TrayWnd", nullptr))) return 0;
        if (wp == VK_MEDIA_PLAY_PAUSE) g_play_pulse.snap(0.76f);
        g_play_pulse.target = 1.0f;
        toggle_popup(true);
        return 0;
    case WM_USER + 42:
        if (ui::is_fullscreen_on(FindWindowW(L"Shell_TrayWnd", nullptr))) return 0;
        toggle_popup(false);
        return 0;
    case WM_TIMER: {
        ULONGLONG now = GetTickCount64();
        float dt = (now - g_last_ms) / 1000.0f; g_last_ms = now;
        HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (taskbar && ui::is_fullscreen_on(taskbar)) {
            if (g_tb_shown) { ShowWindow(g_tb_hwnd, SW_HIDE); g_tb_shown = false; }
            if (g_visible) { g_visible = g_closing = false; ShowWindow(hwnd, SW_HIDE); g_surf.close_rt(); }
            g_vis_paused.store(true);
            if (!g_tb_fs_hidden) { g_tb_fs_hidden = true; SetTimer(hwnd, 1, 500, nullptr); }
            return 0;
        }
        if (g_tb_fs_hidden) {
            g_tb_fs_hidden = false;
            g_vis_paused.store(false);
            SetTimer(hwnd, 1, 16, nullptr);
        }
        render_taskbar(dt);
        if (g_visible) {
            POINT pt; GetCursorPos(&pt); RECT rc{};
            bool over = GetWindowRect(hwnd, &rc) && PtInRect(&rc, pt);
            if (!g_closing && (over || g_drag_seek)) g_last_input_ms = now;
            else if (!g_closing && now - g_last_input_ms > HIDE_MS) { g_closing = true; g_open_p.target = 0.0f; }
            bool show_h = (g_hover_ctrl >= 1 && g_hover_ctrl <= 3);
            if (show_h) g_hover_x.target = g_hover_ctrl == 1 ? 175.0f : (g_hover_ctrl == 2 ? 221.0f : 267.0f);
            g_hover_a.target = show_h ? 1.0f : 0.0f;
            bool m = g_open_p.step_norm(dt);
            m |= g_hover_x.step(dt);
            m |= g_hover_a.step_norm(dt);
            m |= g_play_pulse.step_norm(dt);
            if (g_closing && !m && g_open_p.value <= 0.005f) {
                g_visible = g_closing = false; ShowWindow(hwnd, SW_HIDE); g_surf.close_rt();
            } else render_popup();
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (g_drag_seek) {
            g_drag_ratio = std::clamp((x - 108.0f) / (MED_W - 122.0f), 0.0f, 1.0f);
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
        if (snap.can_seek && y >= 52 && y <= 68 && x >= 108 && x <= MED_W - 14) {
            g_drag_seek = true; SetCapture(hwnd);
            g_drag_ratio = std::clamp((x - 108.0f) / (MED_W - 122.0f), 0.0f, 1.0f);
        } else {
            int c = hit_ctrl(x, y);
            if (c == 4) { g_closing = true; g_open_p.target = 0.0f; }
            else if (c == 1 || c == 3) g_pending_cmd.store(c);
            else if (c == 2) { g_play_pulse.snap(0.76f); g_play_pulse.target = 1.0f; g_pending_cmd.store(2); }
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_drag_seek) {
            g_drag_seek = false; ReleaseCapture();
            auto snap = get_snap();
            if (snap.dur_ms > 0) { g_pending_seek_ms.store((int64_t)(g_drag_ratio * snap.dur_ms)); g_pending_cmd.store(4); }
        }
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR, int) {
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\CppMediaPillSingleInstance");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    timeBeginPeriod(1);
    g_theme.refresh();
    g_eng.init();

    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"CppMediaPillWnd";
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        L"CppMediaPillWnd", L"Media", WS_POPUP, -32000, -32000, MED_W, MED_H, nullptr, nullptr, hi, nullptr);
    ui::dark_frame(g_hwnd, g_theme.dark);
    ui::round_corners(g_hwnd, true);
    ui::disable_dwm_transitions(g_hwnd);
    ui::apply_acrylic(g_hwnd, g_theme.dark, g_theme.dark ? 185 : 210);
    SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);

    g_tb_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        L"CppMediaPillWnd", L"MediaTaskbarWidget", WS_POPUP, -32000, -32000, g_tb_w, TB_H, nullptr, nullptr, hi, nullptr);
    ui::border_none(g_tb_hwnd);
    ui::round_corners(g_tb_hwnd, false);
    ui::extend_glass(g_tb_hwnd);
    ui::apply_acrylic(g_tb_hwnd, g_theme.dark, 0);
    g_tb_surf.open(&g_eng, g_tb_hwnd, g_tb_w, TB_H);
    layout_taskbar(g_tb_w);

    std::thread tw(gsmtc_worker);
    std::thread tp(visualizer_worker);
    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, hook_proc, hi, 0);
    g_last_ms = GetTickCount64();
    SetTimer(g_hwnd, 1, 16, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    g_stop_worker.store(true);
    tw.join(); tp.join();
    if (g_hook) UnhookWindowsHookEx(g_hook);
    timeEndPeriod(1);
    return 0;
}
