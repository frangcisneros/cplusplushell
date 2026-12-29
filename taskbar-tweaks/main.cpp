#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <string>
#include "../common/settings.hpp"

// {B8C6E4B1-4E53-4A9E-9A55-7B2C1D9C0042}
static const GUID CLSID_CphTaskbarTap =
    { 0xb8c6e4b1, 0x4e53, 0x4a9e, { 0x9a, 0x55, 0x7b, 0x2c, 0x1d, 0x9c, 0x00, 0x42 } };

using PFN_IXDE = HRESULT(WINAPI *)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, REFCLSID, LPCWSTR);

static DWORD find_explorer_pid() {
    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!tb) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(tb, &pid);
    return pid;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR lpCmd, int) {
    std::wstring cmd = lpCmd ? lpCmd : L"";
    bool revert = (cmd.find(L"--revert") != std::wstring::npos);

    std::wstring flag = cfg::dir_path() + L"\\tweak-revert.flag";
    if (revert) {
        HANDLE hf = CreateFileW(flag.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf != INVALID_HANDLE_VALUE) CloseHandle(hf);
    } else {
        DeleteFileW(flag.c_str());
    }

    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dll(exe);
    auto sl = dll.rfind(L'\\');
    if (sl != std::wstring::npos) dll.resize(sl);
    dll += L"\\taskbar-tap.dll";
    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) return 2;

    DWORD pid = find_explorer_pid();
    if (!pid) return 3;

    HMODULE wux = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!wux) return 4;
    auto ixde = reinterpret_cast<PFN_IXDE>(GetProcAddress(wux, "InitializeXamlDiagnosticsEx"));
    if (!ixde) return 5;

    HRESULT hr = E_FAIL;
    int tried = 0;
    for (int i = 0; i < 64; ++i) {
        WCHAR conn[64]{};
        wsprintfW(conn, L"VisualDiagConnection%d", i + 1);
        tried = i + 1;
        hr = ixde(conn, pid, L"", dll.c_str(), CLSID_CphTaskbarTap, nullptr);
        if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
    }
    if (revert) DeleteFileW(flag.c_str());
    std::wstring logp = cfg::dir_path() + L"\\tweak.log";
    if (HANDLE lh = CreateFileW(logp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); lh != INVALID_HANDLE_VALUE) {
        char buf[256];
        int n = sprintf_s(buf, "revert=%d pid=%lu tried=%d hr=0x%08lX\n", revert ? 1 : 0, pid, tried, (unsigned long)hr);
        DWORD wr = 0; WriteFile(lh, buf, (DWORD)n, &wr, nullptr); CloseHandle(lh);
    }
    return SUCCEEDED(hr) ? 0 : (int)hr;
}
