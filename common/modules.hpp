#pragma once
#include <windows.h>

int run_spotlight_module(HINSTANCE hi);
int run_volume_module(HINSTANCE hi);
int run_media_module(HINSTANCE hi);
int run_cuotas_module(HINSTANCE hi);
int run_settings_module(HINSTANCE hi);

static constexpr UINT WM_CPH_OPEN_SETTINGS = WM_USER + 100;
static constexpr UINT WM_CPH_QUIT_ALL      = WM_USER + 101;
static constexpr const wchar_t *CPH_SUPERVISOR_CLS = L"CplusplushellSupervisorWnd";

inline void cph_open_settings() {
    if (HWND sup = FindWindowW(CPH_SUPERVISOR_CLS, nullptr)) {
        PostMessageW(sup, WM_CPH_OPEN_SETTINGS, 0, 0);
    }
}
