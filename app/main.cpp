#include "../common/modules.hpp"
#include "../common/settings.hpp"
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
        SetTimer(hwnd, 1, 1500, nullptr);
        return 0;
    }
    if (msg == WM_TIMER && wp == 1) {
        KillTimer(hwnd, 1);
        apply_taskbar_tweaks_if_enabled();
        return 0;
    }
    if (msg == WM_CPH_OPEN_SETTINGS) {
        launch_settings_thread();
        return 0;
    }
    if (msg == WM_CPH_QUIT_ALL || msg == WM_CLOSE || msg == WM_ENDSESSION) {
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
    SetTimer(g_sup_hwnd, 1, 1500, nullptr); // Auto-apply taskbar tweaks on startup if enabled in settings.json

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
