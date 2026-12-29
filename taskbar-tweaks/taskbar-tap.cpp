#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <ocidl.h>
#include <objbase.h>
#include <xamlOM.h>
#include <atomic>
#include <string>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include "../common/settings.hpp"

// {B8C6E4B1-4E53-4A9E-9A55-7B2C1D9C0042}
static const GUID CLSID_CphTaskbarTap =
    { 0xb8c6e4b1, 0x4e53, 0x4a9e, { 0x9a, 0x55, 0x7b, 0x2c, 0x1d, 0x9c, 0x00, 0x42 } };

static std::atomic<long> g_dll_refs{0};
static HMODULE g_mod = nullptr;

static bool read_revert_flag() {
    std::wstring p = cfg::dir_path() + L"\\tweak-revert.flag";
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static void tap_log(const char *msg) {
    wchar_t tmp[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, tmp) == 0) return;
    std::wstring p = std::wstring(tmp) + L"cph_tap.log";
    HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(h, msg, (DWORD)strlen(msg), &wr, nullptr);
        CloseHandle(h);
    }
}

class CphTap : public IObjectWithSite, public IVisualTreeServiceCallback2 {
    std::atomic<long> m_refs{1};
    IUnknown *m_site = nullptr;
    IXamlDiagnostics *m_diag = nullptr;
    IVisualTreeService3 *m_vts = nullptr;
    bool m_revert = false;
    bool m_hide_start = false;
    bool m_hide_cc = false;

    void apply_element(InstanceHandle handle, const std::wstring &type_name, const std::wstring &elem_name) {
        if (!m_diag || !handle) return;
        bool is_start_cand = (type_name.find(L"ExperienceToggleButton") != std::wstring::npos ||
                              elem_name == L"StartButton");
        bool is_cc_cand = (type_name.find(L"OmniButton") != std::wstring::npos ||
                           elem_name == L"ControlCenterButton");
        if (!is_start_cand && !is_cc_cand) return;

        char dbg[256];
        sprintf_s(dbg, "MATCH type=%ls name=%ls revert=%d start=%d cc=%d\n",
            type_name.c_str(), elem_name.c_str(), m_revert ? 1 : 0, m_hide_start ? 1 : 0, m_hide_cc ? 1 : 0);
        tap_log(dbg);

        IInspectable *insp = nullptr;
        HRESULT hr = m_diag->GetIInspectableFromHandle(handle, &insp);
        if (FAILED(hr) || !insp) {
            sprintf_s(dbg, "  GetIInspectable failed hr=0x%08lX\n", (unsigned long)hr);
            tap_log(dbg);
            return;
        }
        try {
            winrt::Windows::Foundation::IInspectable obj{ nullptr };
            winrt::attach_abi(obj, insp);
            auto fe = obj.try_as<winrt::Windows::UI::Xaml::FrameworkElement>();
            if (fe) {
                auto aid = winrt::Windows::UI::Xaml::Automation::AutomationProperties::GetAutomationId(fe);
                auto nm = fe.Name();
                sprintf_s(dbg, "  FE Name=%ls Aid=%ls\n", nm.c_str(), aid.c_str());
                tap_log(dbg);
                if (aid == L"StartButton" || nm == L"StartButton" || elem_name == L"StartButton") {
                    bool hide = (!m_revert && m_hide_start);
                    fe.Visibility(hide ? winrt::Windows::UI::Xaml::Visibility::Collapsed
                                       : winrt::Windows::UI::Xaml::Visibility::Visible);
                    tap_log(hide ? "  -> HID StartButton!\n" : "  -> RESTORED StartButton!\n");
                }
                if (nm == L"ControlCenterButton" || elem_name == L"ControlCenterButton") {
                    bool hide = (!m_revert && m_hide_cc);
                    fe.MaxWidth(hide ? 0.0 : std::numeric_limits<double>::infinity());
                    fe.Opacity(hide ? 0.0 : 1.0);
                    fe.IsHitTestVisible(!hide);
                    tap_log(hide ? "  -> HID ControlCenterButton!\n" : "  -> RESTORED ControlCenterButton!\n");
                }
            }
        } catch (...) {
            tap_log("  EXCEPTION in apply_element\n");
        }
    }

public:
    CphTap() { g_dll_refs.fetch_add(1); }
    ~CphTap() {
        if (m_vts) { m_vts->UnadviseVisualTreeChange(this); m_vts->Release(); m_vts = nullptr; }
        if (m_diag) { m_diag->Release(); m_diag = nullptr; }
        if (m_site) { m_site->Release(); m_site = nullptr; }
        g_dll_refs.fetch_sub(1);
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IObjectWithSite))
            *ppv = static_cast<IObjectWithSite *>(this);
        else if (IsEqualIID(riid, __uuidof(IVisualTreeServiceCallback)) || IsEqualIID(riid, __uuidof(IVisualTreeServiceCallback2)))
            *ppv = static_cast<IVisualTreeServiceCallback2 *>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)m_refs.fetch_add(1) + 1; }
    ULONG STDMETHODCALLTYPE Release() override {
        long r = m_refs.fetch_sub(1) - 1;
        if (r == 0) delete this;
        return (ULONG)r;
    }

    // IObjectWithSite
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown *pUnkSite) override {
        if (m_vts) { m_vts->UnadviseVisualTreeChange(this); m_vts->Release(); m_vts = nullptr; }
        if (m_diag) { m_diag->Release(); m_diag = nullptr; }
        if (m_site) { m_site->Release(); m_site = nullptr; }
        if (!pUnkSite) return S_OK;

        m_site = pUnkSite;
        m_site->AddRef();
        m_revert = read_revert_flag();
        const auto &sc = cfg::get(true);
        m_hide_start = sc.tb_hide_start;
        m_hide_cc = sc.tb_hide_control_center;

        char dbg[128];
        sprintf_s(dbg, "SetSite called revert=%d start=%d cc=%d\n", m_revert?1:0, m_hide_start?1:0, m_hide_cc?1:0);
        tap_log(dbg);

        if (SUCCEEDED(m_site->QueryInterface(__uuidof(IXamlDiagnostics), (void **)&m_diag)) && m_diag) {
            if (SUCCEEDED(m_site->QueryInterface(__uuidof(IVisualTreeService3), (void **)&m_vts)) && m_vts) {
                // AdviseVisualTreeChange from a worker thread avoids hanging Advising::RunOnUIThread.
                AddRef();
                HANDLE th = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
                    auto *self = reinterpret_cast<CphTap *>(p);
                    HRESULT hr = self->m_vts ? self->m_vts->AdviseVisualTreeChange(self) : E_FAIL;
                    char b[64]; sprintf_s(b, "AdviseVisualTreeChange hr=0x%08lX\n", (unsigned long)hr);
                    tap_log(b);
                    self->Release();
                    return 0;
                }, this, 0, nullptr);
                if (th) CloseHandle(th);
                else Release();
            }
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSite(REFIID riid, void **ppvSite) override {
        if (!m_site) return E_FAIL;
        return m_site->QueryInterface(riid, ppvSite);
    }

    // IVisualTreeServiceCallback
    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation, VisualElement elem, VisualMutationType mut) override {
        if (mut == Add) {
            std::wstring tn = elem.Type ? elem.Type : L"";
            std::wstring nm = elem.Name ? elem.Name : L"";
            apply_element(elem.Handle, tn, nm);
        }
        return S_OK;
    }

    // IVisualTreeServiceCallback2
    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) override {
        return S_OK;
    }
};

class CphFactory : public IClassFactory {
    std::atomic<long> m_refs{1};
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory))
            *ppv = static_cast<IClassFactory *>(this);
        else return E_NOINTERFACE;
        AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)m_refs.fetch_add(1) + 1; }
    ULONG STDMETHODCALLTYPE Release() override {
        long r = m_refs.fetch_sub(1) - 1;
        if (r == 0) delete this;
        return (ULONG)r;
    }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown *outer, REFIID riid, void **ppv) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        auto *obj = new CphTap();
        HRESULT hr = obj->QueryInterface(riid, ppv);
        obj->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        if (lock) g_dll_refs.fetch_add(1);
        else g_dll_refs.fetch_sub(1);
        return S_OK;
    }
};

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID *ppv) {
    if (!IsEqualCLSID(rclsid, CLSID_CphTaskbarTap)) return CLASS_E_CLASSNOTAVAILABLE;
    auto *f = new CphFactory();
    HRESULT hr = f->QueryInterface(riid, ppv);
    f->Release();
    return hr;
}

STDAPI DllCanUnloadNow() {
    return g_dll_refs.load() == 0 ? S_OK : S_FALSE;
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_mod = hMod;
        DisableThreadLibraryCalls(hMod);
    }
    return TRUE;
}
