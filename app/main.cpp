#define UNICODE
#define _UNICODE
#include "../common/modules.hpp"
#include "../common/settings.hpp"
#include "../common/updater.hpp"
#include <shellapi.h>
#include <mmsystem.h>
#include <thread>
#include <atomic>
#include <mutex>
#include <string>

static HINSTANCE g_hi = nullptr;
static HWND g_sup_hwnd = nullptr;
static std::atomic<bool> g_settings_running{false};
static std::thread g_settings_thread;
static std::mutex g_settings_mtx;
static bool g_upd_tray_shown = false;

static constexpr UINT WM_UPD_TRAY = WM_APP + 77;
static constexpr UINT WM_UPD_READY = WM_APP + 78;
static constexpr UINT_PTR TIMER_TWEAKS = 1;
static constexpr UINT_PTR TIMER_UPD_INIT = 2;
static constexpr UINT_PTR TIMER_UPD_PERIODIC = 3;
static constexpr UINT_PTR TIMER_UPD_CLEANUP = 4;

static void launch_settings_thread() {
    if (HWND ex = FindWindowW(L"CplusplushellSettingsWnd", nullptr)) {
        ShowWindow(ex, SW_RESTORE);
        SetForegroundWindow(ex);
        return;
    }
    std::lock_guard<std::mutex> lk(g_settings_mtx);
    if (g_settings_running.load()) return;
    if (g_settings_thread.joinable()) g_settings_thread.join();
    g_settings_running.store(true);
    g_settings_thread = std::thread([]() {
        run_settings_module(g_hi);
        g_settings_running.store(false);
    });
}

static void remove_update_tray(HWND hwnd) {
    if (!g_upd_tray_shown) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 901;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_upd_tray_shown = false;
}

static void show_update_notification(HWND hwnd, const updater::ReleaseInfo &info) {
    if (!info.has_update) return;
    {
        auto &st = updater::state();
        std::lock_guard<std::mutex> lk(st.mtx);
        if (st.notified_tag == info.latest_tag) return;
        st.notified_tag = info.latest_tag;
    }

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 901;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_INFO;
    nid.uCallbackMessage = WM_UPD_TRAY;
    nid.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32516));
    nid.dwInfoFlags = NIIF_INFO;
    std::wstring tagw = updater::w_from_u8(info.latest_tag);
    swprintf_s(nid.szTip, L"cplusplushell %s disponible", tagw.c_str());
    swprintf_s(nid.szInfoTitle, L"Nueva versi\u00f3n de cplusplushell (%s)", tagw.c_str());
    swprintf_s(nid.szInfo, L"Hac\u00e9 clic ac\u00e1 para actualizar autom\u00e1ticamente desde Settings sin bajar nada a mano.");
    if (g_upd_tray_shown) {
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    } else {
        g_upd_tray_shown = (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
    }
    // Remove temporary notification icon after 25s if user didn't interact so tray stays spotless
    SetTimer(hwnd, TIMER_UPD_CLEANUP, 25000, nullptr);
}

static void trigger_bg_update_check(HWND hwnd) {
    if (!cfg::get().auto_check_updates) return;
    auto &st = updater::state();
    if (st.checking.exchange(true)) return;
    std::thread([hwnd]() {
        auto info = updater::check_latest_sync();
        updater::update_cached(info);
        updater::state().checking.store(false);
        if (info.has_update && hwnd) PostMessageW(hwnd, WM_UPD_READY, 0, 0);
    }).detach();
}

static void apply_taskbar_tweaks_if_enabled() {
    const auto &sc = cfg::get(true);
    if (!sc.tb_hide_start && !sc.tb_hide_control_center) return;
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring p(exe);
    auto sl = p.rfind(L'\\');
    if (sl != std::wstring::npos) p.resize(sl);
    p += L"\\taskbar-tweaks.exe";
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
        ShellExecuteW(nullptr, nullptr, p.c_str(), L"--apply", nullptr, SW_HIDE);
    }
}

static LRESULT CALLBACK sup_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static UINT s_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    if (msg == s_taskbar_created) {
        SetTimer(hwnd, TIMER_TWEAKS, 1500, nullptr);
        return 0;
    }
    if (msg == WM_TIMER) {
        if (wp == TIMER_TWEAKS) {
            KillTimer(hwnd, TIMER_TWEAKS);
            apply_taskbar_tweaks_if_enabled();
            return 0;
        }
        if (wp == TIMER_UPD_INIT) {
            KillTimer(hwnd, TIMER_UPD_INIT);
            trigger_bg_update_check(hwnd);
            return 0;
        }
        if (wp == TIMER_UPD_PERIODIC) {
            trigger_bg_update_check(hwnd);
            return 0;
        }
        if (wp == TIMER_UPD_CLEANUP) {
            KillTimer(hwnd, TIMER_UPD_CLEANUP);
            remove_update_tray(hwnd);
            return 0;
        }
    }
    if (msg == WM_UPD_READY) {
        auto info = updater::get_cached();
        if (info.has_update) show_update_notification(hwnd, info);
        return 0;
    }
    if (msg == WM_UPD_TRAY) {
        UINT ev = LOWORD(lp);
        if (ev == NIN_BALLOONUSERCLICK || ev == WM_LBUTTONUP || ev == WM_RBUTTONUP) {
            KillTimer(hwnd, TIMER_UPD_CLEANUP);
            remove_update_tray(hwnd);
            launch_settings_thread();
        } else if (ev == NIN_BALLOONTIMEOUT || ev == NIN_BALLOONHIDE) {
            KillTimer(hwnd, TIMER_UPD_CLEANUP);
            remove_update_tray(hwnd);
        }
        return 0;
    }
    if (msg == WM_CPH_OPEN_SETTINGS) {
        launch_settings_thread();
        return 0;
    }
    if (msg == WM_CPH_QUIT_ALL || msg == WM_CLOSE || msg == WM_ENDSESSION) {
        remove_update_tray(hwnd);
        auto close_cls = [](const wchar_t *cls) {
            if (HWND h = FindWindowW(cls, nullptr)) PostMessageW(h, WM_CLOSE, 0, 0);
        };
        close_cls(L"CppSpotlightWnd");
        close_cls(L"CppVolumePillWnd");
        close_cls(L"CppMediaPillWnd");
        close_cls(L"PlasmaCuotasIaWnd");
        close_cls(L"CplusplushellSettingsWnd");
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR lpCmd, int) {
    g_hi = hi;
    std::wstring cmd = lpCmd ? lpCmd : L"";
    bool want_settings = (cmd.find(L"--settings") != std::wstring::npos);

    // Handle CLI triggers against an already-running suite instance
    if (HWND sup = FindWindowW(CPH_SUPERVISOR_CLS, nullptr)) {
        if (want_settings) PostMessageW(sup, WM_CPH_OPEN_SETTINGS, 0, 0);
        else if (cmd.find(L"--toggle-spotlight") != std::wstring::npos) {
            if (HWND h = FindWindowW(L"CppSpotlightWnd", nullptr)) PostMessageW(h, WM_USER + 42, 0, 0);
        } else if (cmd.find(L"--toggle-volume") != std::wstring::npos) {
            if (HWND h = FindWindowW(L"CppVolumePillWnd", nullptr)) PostMessageW(h, WM_USER + 42, 0, 0);
        } else if (cmd.find(L"--toggle-media") != std::wstring::npos) {
            if (HWND h = FindWindowW(L"CppMediaPillWnd", nullptr)) PostMessageW(h, WM_USER + 42, 0, 0);
        } else if (cmd.find(L"--quit") != std::wstring::npos) {
            PostMessageW(sup, WM_CPH_QUIT_ALL, 0, 0);
        }
        return 0;
    }

    // Standalone Settings mode if suite isn't running yet
    if (want_settings) {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        timeBeginPeriod(1);
        int rc = run_settings_module(hi);
        timeEndPeriod(1);
        return rc;
    }

    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\CplusplushellSingleInstance");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    timeBeginPeriod(1);
    (void)cfg::get(true); // Ensure settings.json exists with user defaults

    WNDCLASSW wc{};
    wc.lpfnWndProc = sup_proc;
    wc.hInstance = hi;
    wc.lpszClassName = CPH_SUPERVISOR_CLS;
    RegisterClassW(&wc);
    g_sup_hwnd = CreateWindowExW(0, CPH_SUPERVISOR_CLS, L"cplusplushell", 0, 0, 0, 0, 0, nullptr, nullptr, hi, nullptr);
    SetTimer(g_sup_hwnd, TIMER_TWEAKS, 1500, nullptr);                  // Auto-apply taskbar tweaks on startup
    SetTimer(g_sup_hwnd, TIMER_UPD_INIT, 12000, nullptr);               // Quiet background update check 12s after boot
    SetTimer(g_sup_hwnd, TIMER_UPD_PERIODIC, 6 * 60 * 60 * 1000, nullptr); // Re-check every 6 hours

    // Each module runs cleanly on its own UI thread with its own D2D engine & message loop (zero cross-blocking!).
    std::thread t_spot([hi]() { run_spotlight_module(hi); });
    std::thread t_vol([hi]()  { run_volume_module(hi); });
    std::thread t_med([hi]()  { run_media_module(hi); });
    std::thread t_cuo([hi]()  { run_cuotas_module(hi); });

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (t_spot.joinable()) t_spot.join();
    if (t_vol.joinable())  t_vol.join();
    if (t_med.joinable())  t_med.join();
    if (t_cuo.joinable())  t_cuo.join();
    {
        std::lock_guard<std::mutex> lk(g_settings_mtx);
        if (g_settings_thread.joinable()) g_settings_thread.join();
    }
    timeEndPeriod(1);
    return 0;
}
