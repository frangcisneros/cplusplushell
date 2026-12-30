#include "../common/d2d.hpp"
#include "../common/modules.hpp"
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audiopolicy.h>
#include <devicetopology.h>
#include <functiondiscoverykeys_devpkey.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>
#include <atomic>

namespace {

static constexpr int VOL_W = 248;
static constexpr int VOL_COLLAPSED_H = 48;
static constexpr int VOL_ROW_H = 34;
static constexpr int DEV_ROW_H = 28;
static constexpr int MAX_SESS = 5;
static constexpr int MAX_MON = 4;
static constexpr int MAX_DEVS = 5;
static constexpr int OSD_H = 52;
static constexpr int OSD_MIN_W = 180;
static constexpr int OSD_MAX_W = 380;
static constexpr ULONGLONG HIDE_MS = 1800;
static constexpr ULONGLONG OSD_HIDE_MS = 1800;

struct SessionItem {
    ISimpleAudioVolume *vol = nullptr;
    float level = 1.0f;
    bool muted = false;
    std::wstring name, exe;
};
struct MonitorItem {
    HANDLE phys = nullptr;
    DWORD mn = 0, cur = 0, mx = 100;
    float ratio = 0.5f;
    std::wstring name;
};
struct AudioDevItem {
    std::wstring id, name;
    int kind = 0; // 0=speaker, 1=bluetooth, 2=usb/headset
    bool is_default = false;
    bool is_bt = false;
    bool active = true; // false = paired unplugged BT headset
    GUID container_id{};
    bool has_container = false;
};

// Native Windows audio endpoint FormFactor & ContainerId keys + BT KSPROPERTY control (from fursonek/smooth).
static const PROPERTYKEY kPkeyFormFactor = { { 0x1DA5D803, 0xD492, 0x4EDD, { 0x8C, 0x23, 0xE0, 0xC0, 0xFF, 0xEE, 0x7F, 0x0E } }, 0 };
static const PROPERTYKEY kPkeyContainerId = { { 0x8C7ED206, 0x3F8A, 0x4827, { 0xB3, 0xAB, 0xAE, 0x9E, 0x1F, 0xAE, 0xFC, 0x6C } }, 2 };
static const GUID kKsPropSetBtAudio = { 0x7FA06C40, 0xB8F6, 0x4C7E, { 0x85, 0x56, 0xE8, 0xC3, 0x3A, 0x12, 0xE5, 0x4D } };
static constexpr ULONG kBtReconnect = 0;  // KSPROPERTY_ONESHOT_RECONNECT
static constexpr ULONG kBtDisconnect = 1; // KSPROPERTY_ONESHOT_DISCONNECT

struct BtKsProp { GUID Set; ULONG Id; ULONG Flags; };
MIDL_INTERFACE("28F54685-06FD-11D2-B27A-00A0C9223196")
IKsControlMini : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE KsProperty(BtKsProp *Property, ULONG PropertyLength, PVOID PropertyData, ULONG DataLength, ULONG *BytesReturned) = 0;
    virtual HRESULT STDMETHODCALLTYPE KsMethod(void *Method, ULONG MethodLength, PVOID MethodData, ULONG DataLength, ULONG *BytesReturned) = 0;
    virtual HRESULT STDMETHODCALLTYPE KsEvent(void *Event, ULONG EventLength, PVOID EventData, ULONG DataLength, ULONG *BytesReturned) = 0;
};

static bool bt_headset_toggle(const GUID &container, bool connect) {
    IMMDeviceEnumerator *en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return false;
    bool any = false;
    IMMDeviceCollection *coll = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eAll, DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED, &coll)) && coll) {
        UINT cnt = 0; coll->GetCount(&cnt);
        for (UINT i = 0; i < cnt; ++i) {
            IMMDevice *d = nullptr;
            if (FAILED(coll->Item(i, &d)) || !d) continue;
            IPropertyStore *ps = nullptr;
            GUID cid{};
            bool match = false;
            if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps) {
                PROPVARIANT pv; PropVariantInit(&pv);
                if (SUCCEEDED(ps->GetValue(kPkeyContainerId, &pv)) && pv.vt == VT_CLSID && pv.puuid) {
                    cid = *pv.puuid;
                    match = IsEqualGUID(cid, container) != FALSE;
                }
                PropVariantClear(&pv);
                ps->Release();
            }
            if (match) {
                IDeviceTopology *topo = nullptr;
                if (SUCCEEDED(d->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr, (void **)&topo)) && topo) {
                    IConnector *conn = nullptr;
                    if (SUCCEEDED(topo->GetConnector(0, &conn)) && conn) {
                        LPWSTR drv_id = nullptr;
                        if (SUCCEEDED(conn->GetDeviceIdConnectedTo(&drv_id)) && drv_id) {
                            IMMDevice *drv = nullptr;
                            if (SUCCEEDED(en->GetDevice(drv_id, &drv)) && drv) {
                                IKsControlMini *ks = nullptr;
                                if (SUCCEEDED(drv->Activate(__uuidof(IKsControlMini), CLSCTX_ALL, nullptr, (void **)&ks)) && ks) {
                                    BtKsProp prop = { kKsPropSetBtAudio, connect ? kBtReconnect : kBtDisconnect, 0x00000001 /* KSPROPERTY_TYPE_GET */ };
                                    ULONG ret = 0;
                                    if (SUCCEEDED(ks->KsProperty(&prop, sizeof(prop), nullptr, 0, &ret))) any = true;
                                    ks->Release();
                                }
                                drv->Release();
                            }
                            CoTaskMemFree(drv_id);
                        }
                        conn->Release();
                    }
                    topo->Release();
                }
            }
            d->Release();
        }
        coll->Release();
    }
    en->Release();
    return any;
}

// Undocumented IPolicyConfig / IPolicyConfigVista COM vtables (ported from Switchblade's audio_media_win.c).
// Windows 7-10 expose IPolicyConfig; Windows 11 answers IPolicyConfigVista (one fewer vtable slot).
static const CLSID kClsidPolicyConfig = { 0x870AF99C, 0x171D, 0x4F9E, { 0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9 } };
static const IID kIidPolicyConfig = { 0xF8679F50, 0x525A, 0x4293, { 0x8B, 0x1A, 0xB9, 0xEC, 0xCB, 0x56, 0xD4, 0x3C } };
static const CLSID kClsidPolicyConfigVista = { 0x294935CE, 0xF637, 0x4E7C, { 0xA4, 0x1B, 0xAB, 0x25, 0x54, 0x60, 0xB8, 0x62 } };
static const IID kIidPolicyConfigVista = { 0x568B9108, 0x44BF, 0x40B4, { 0x90, 0x06, 0x86, 0xAF, 0xE5, 0xB5, 0xA6, 0x20 } };

struct PolicyModernVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *, const IID *, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *);
    ULONG (STDMETHODCALLTYPE *Release)(void *);
    void *pad[10];
    HRESULT (STDMETHODCALLTYPE *SetDefaultEndpoint)(void *, LPCWSTR device_id, int role);
    void *set_visibility;
};
struct PolicyVistaVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *, const IID *, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *);
    ULONG (STDMETHODCALLTYPE *Release)(void *);
    void *pad[9]; // No ResetDeviceFormat slot on IPolicyConfigVista
    HRESULT (STDMETHODCALLTYPE *SetDefaultEndpoint)(void *, LPCWSTR device_id, int role);
    void *set_visibility;
};
struct PolicyObj { const void *vtbl; };

static bool set_default_audio_device(const std::wstring &dev_id) {
    if (dev_id.empty()) return false;
    PolicyObj *p = nullptr;
    if (SUCCEEDED(CoCreateInstance(kClsidPolicyConfig, nullptr, CLSCTX_ALL, kIidPolicyConfig, (void **)&p)) && p) {
        auto *v = (const PolicyModernVtbl *)p->vtbl;
        HRESULT hr = v->SetDefaultEndpoint(p, dev_id.c_str(), 0);
        v->SetDefaultEndpoint(p, dev_id.c_str(), 1);
        v->SetDefaultEndpoint(p, dev_id.c_str(), 2);
        v->Release(p);
        return SUCCEEDED(hr);
    }
    if (SUCCEEDED(CoCreateInstance(kClsidPolicyConfigVista, nullptr, CLSCTX_ALL, kIidPolicyConfigVista, (void **)&p)) && p) {
        auto *v = (const PolicyVistaVtbl *)p->vtbl;
        HRESULT hr = v->SetDefaultEndpoint(p, dev_id.c_str(), 0);
        v->SetDefaultEndpoint(p, dev_id.c_str(), 1);
        v->SetDefaultEndpoint(p, dev_id.c_str(), 2);
        v->Release(p);
        return SUCCEEDED(hr);
    }
    return false;
}

static ui::D2DEngine g_eng;
static ui::Surface g_surf;
static ui::Surface g_osd_surf;
static ui::Theme g_theme;
static HWND g_hwnd = nullptr;
static HWND g_osd_hwnd = nullptr;
static HHOOK g_hook = nullptr;
static IMMDeviceEnumerator *g_enum = nullptr;
static IAudioEndpointVolume *g_ep = nullptr;
static std::vector<SessionItem> g_sessions;
static std::vector<MonitorItem> g_monitors;
static std::vector<AudioDevItem> g_devices;
static std::wstring g_last_default_dev_id;
static float g_master = 0.5f;
static bool g_muted = false, g_visible = false, g_closing = false, g_expanded = false;
static bool g_drag_master = false, g_hover_master = false;
static int g_drag_sess = -1, g_drag_mon = -1, g_hover_row = -1, g_hover_mon = -1, g_hover_dev = -1;
static int g_base_x = 0, g_bottom_y = 0;
static int g_last_win_y = -99999, g_last_win_h = -1, g_last_alpha = -1;
static UINT g_frame_ms = 8;
static double g_last_t = 0.0;
static ULONGLONG g_last_input_ms = 0, g_last_self_ms = 0, g_last_self_dev_ms = 0;

// OSD toast state (lock keys & audio output switch)
enum class OsdKind { Lock, Device };
static OsdKind g_osd_kind = OsdKind::Lock;
static std::wstring g_osd_text;
static int g_osd_dev_kind = 0;
static bool g_osd_lock_on = false;
static bool g_osd_visible = false, g_osd_closing = false;
static int g_osd_w = OSD_MIN_W, g_osd_base_x = 0, g_osd_base_y = 0;
static int g_osd_last_y = -99999, g_osd_last_alpha = -1;
static double g_osd_last_t = 0.0;
static ULONGLONG g_osd_show_ms = 0;
static UINT g_pending_lock_vk = 0;
static ui::FluentTransition g_osd_tr;
static ui::Spring g_osd_bar = ui::Spring::bounce(0.0f);

struct DevNotify : IMMNotificationClient {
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
        if (flow == eRender && (role == eMultimedia || role == eConsole) && g_hwnd) {
            PostMessageW(g_hwnd, WM_USER + 44, 0, 0);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};
static DevNotify g_dev_cb;

struct VolCallback : IAudioEndpointVolumeCallback {
    LONG refs = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (riid == IID_IUnknown || riid == __uuidof(IAudioEndpointVolumeCallback)) { *ppv = this; AddRef(); return S_OK; }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { return InterlockedDecrement(&refs); }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA data) override {
        if (!data || !g_hwnd) return S_OK;
        // Ignore notifications triggered by our own UI sliders/key handler.
        if (GetTickCount64() - g_last_self_ms < 120) return S_OK;
        PostMessageW(g_hwnd, WM_USER + 43, 0, 0);
        return S_OK;
    }
};
static VolCallback g_vol_cb;

// Smooth motion springs (ported from fursonek/smooth crates/motion/src/lib.rs)
static ui::FluentTransition g_open_tr;
static ui::Spring g_height = ui::Spring::emerge((float)VOL_COLLAPSED_H);
static ui::Spring g_chev = ui::Spring::follow(0.0f);
static ui::Spring g_expand_fade = ui::Spring::follow(0.0f);
static ui::Spring g_master_vis = ui::Spring::follow(0.5f);
static ui::Spring g_thumb_r = ui::Spring::feedback(4.5f);
static ui::Spring g_mute_mix = ui::Spring::follow(0.0f);

static void read_master() {
    if (!g_ep) return;
    float v = 0.5f; BOOL m = FALSE;
    g_ep->GetMasterVolumeLevelScalar(&v);
    g_ep->GetMute(&m);
    g_master = v; g_muted = (m != FALSE);
}
static void rebind_master_endpoint() {
    if (g_ep) { g_ep->UnregisterControlChangeNotify(&g_vol_cb); g_ep->Release(); g_ep = nullptr; }
    IMMDeviceEnumerator *en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) && en) {
        IMMDevice *dev = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) && dev) {
            dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void **)&g_ep);
            dev->Release();
        }
        en->Release();
    }
    if (g_ep) g_ep->RegisterControlChangeNotify(&g_vol_cb);
    read_master();
}
static bool read_device_info(IMMDevice *dev, AudioDevItem &it) {
    if (!dev) return false;
    LPWSTR wid = nullptr;
    if (FAILED(dev->GetId(&wid)) || !wid) return false;
    it.id = wid;
    CoTaskMemFree(wid);
    DWORD st = 0;
    it.active = SUCCEEDED(dev->GetState(&st)) && (st == DEVICE_STATE_ACTIVE);
    IPropertyStore *ps = nullptr;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps)) && ps) {
        PROPVARIANT pv; PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
            it.name = pv.pwszVal;
        PropVariantClear(&pv);
        PropVariantInit(&pv);
        std::wstring enu;
        if (SUCCEEDED(ps->GetValue(PKEY_Device_EnumeratorName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
            enu = pv.pwszVal;
        PropVariantClear(&pv);
        // Exact native FormFactor detection (3=Headphones, 5=Headset) from fursonek/smooth
        DWORD ff = 0; bool have_ff = false;
        PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(kPkeyFormFactor, &pv)) && (pv.vt == VT_UI4 || pv.vt == VT_I4)) {
            ff = pv.ulVal; have_ff = true;
        }
        PropVariantClear(&pv);
        PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(kPkeyContainerId, &pv)) && pv.vt == VT_CLSID && pv.puuid) {
            it.container_id = *pv.puuid; it.has_container = true;
        }
        PropVariantClear(&pv);
        ps->Release();
        auto low = [](std::wstring s) { for (auto &c : s) c = (wchar_t)towlower(c); return s; };
        std::wstring el = low(enu), nl = low(it.name);
        it.is_bt = (el.find(L"bth") != std::wstring::npos || nl.find(L"bluetooth") != std::wstring::npos ||
                    nl.find(L"airpods") != std::wstring::npos || nl.find(L"buds") != std::wstring::npos);
        if (have_ff && (ff == 3 || ff == 5)) it.kind = 2; // Headphones / Headset
        else if (it.is_bt) it.kind = 1;
        else if (nl.find(L"headphone") != std::wstring::npos || nl.find(L"headset") != std::wstring::npos ||
                 nl.find(L"auricular") != std::wstring::npos) it.kind = 2;
        else it.kind = 0;
    }
    return !it.name.empty();
}
static bool get_default_device_info(AudioDevItem &out) {
    out = {};
    if (!g_enum) return false;
    IMMDevice *dd = nullptr;
    HRESULT hr = g_enum->GetDefaultAudioEndpoint(eRender, eMultimedia, &dd);
    if (FAILED(hr) || !dd) hr = g_enum->GetDefaultAudioEndpoint(eRender, eConsole, &dd);
    if (FAILED(hr) || !dd) return false;
    bool ok = read_device_info(dd, out);
    out.is_default = ok;
    dd->Release();
    return ok;
}
static void refresh_devices() {
    g_devices.clear();
    IMMDeviceEnumerator *en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return;
    std::wstring def_id;
    IMMDevice *dd = nullptr;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dd)) && dd) {
        LPWSTR wid = nullptr;
        if (SUCCEEDED(dd->GetId(&wid)) && wid) { def_id = wid; CoTaskMemFree(wid); }
        dd->Release();
    }
    IMMDeviceCollection *coll = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED, &coll)) && coll) {
        UINT cnt = 0; coll->GetCount(&cnt);
        for (UINT i = 0; i < cnt && (int)g_devices.size() < MAX_DEVS; ++i) {
            IMMDevice *dev = nullptr;
            if (FAILED(coll->Item(i, &dev)) || !dev) continue;
            AudioDevItem it;
            if (read_device_info(dev, it) && (it.active || (it.is_bt && it.has_container))) {
                it.is_default = it.active && (it.id == def_id);
                g_devices.push_back(std::move(it));
            }
            dev->Release();
        }
        coll->Release();
    }
    en->Release();
}
static void clear_sessions() {
    for (auto &s : g_sessions) if (s.vol) s.vol->Release();
    g_sessions.clear();
}
static void clear_monitors() {
    for (auto &m : g_monitors) if (m.phys) DestroyPhysicalMonitor(m.phys);
    g_monitors.clear();
}
static void refresh_sessions() {
    clear_sessions();
    IMMDeviceEnumerator *en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return;
    IMMDevice *dev = nullptr;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) && dev) {
        IAudioSessionManager2 *mgr = nullptr;
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void **)&mgr)) && mgr) {
            IAudioSessionEnumerator *se = nullptr;
            if (SUCCEEDED(mgr->GetSessionEnumerator(&se)) && se) {
                int cnt = 0; se->GetCount(&cnt);
                for (int i = 0; i < cnt && (int)g_sessions.size() < MAX_SESS; ++i) {
                    IAudioSessionControl *c = nullptr;
                    if (FAILED(se->GetSession(i, &c)) || !c) continue;
                    IAudioSessionControl2 *c2 = nullptr; DWORD pid = 0;
                    if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2))) && c2) { c2->GetProcessId(&pid); c2->Release(); }
                    ISimpleAudioVolume *sv = nullptr;
                    if (pid != 0 && SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&sv))) && sv) {
                        SessionItem it; it.vol = sv;
                        BOOL mu = FALSE; sv->GetMasterVolume(&it.level); sv->GetMute(&mu); it.muted = (mu != FALSE);
                        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                        if (hp) {
                            wchar_t p[MAX_PATH]{}; DWORD sz = MAX_PATH;
                            if (QueryFullProcessImageNameW(hp, 0, p, &sz)) it.exe = p;
                            CloseHandle(hp);
                        }
                        if (!it.exe.empty()) {
                            auto sl = it.exe.rfind(L'\\');
                            it.name = (sl != std::wstring::npos) ? it.exe.substr(sl + 1) : it.exe;
                            auto dot = it.name.rfind(L'.');
                            if (dot != std::wstring::npos) it.name.resize(dot);
                        } else it.name = L"App";
                        g_sessions.push_back(std::move(it));
                    }
                    c->Release();
                }
                se->Release();
            }
            mgr->Release();
        }
        dev->Release();
    }
    en->Release();
}
static std::vector<std::wstring> load_monitor_names() {
    std::vector<std::wstring> out;
    wchar_t ad[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH) == 0) return out;
    std::wstring path = std::wstring(ad) + L"\\FluentFlyout\\settings-native.json";
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return out;
    DWORD sz = GetFileSize(hf, nullptr);
    if (sz > 0 && sz < 256 * 1024) {
        std::string txt(sz, '\0');
        DWORD rd = 0; ReadFile(hf, txt.data(), sz, &rd, nullptr);
        auto pos = txt.find("\"monitor_names\"");
        if (pos != std::string::npos) {
            auto lb = txt.find('[', pos), rb = txt.find(']', lb == std::string::npos ? 0 : lb);
            if (lb != std::string::npos && rb != std::string::npos) {
                std::string arr = txt.substr(lb + 1, rb - lb - 1);
                size_t p = 0;
                while ((p = arr.find('"', p)) != std::string::npos) {
                    auto q = arr.find('"', p + 1);
                    if (q == std::string::npos) break;
                    std::string s = arr.substr(p + 1, q - p - 1);
                    int wn = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
                    std::wstring ws(wn, L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), ws.data(), wn);
                    out.push_back(ws);
                    p = q + 1;
                }
            }
        }
    }
    CloseHandle(hf);
    return out;
}

static std::vector<std::wstring> g_mon_names;

static BOOL CALLBACK mon_cb(HMONITOR hm, HDC, LPRECT, LPARAM) {
    if ((int)g_monitors.size() >= MAX_MON) return FALSE;
    DWORD n = 0;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(hm, &n) || n == 0) return TRUE;
    n = std::min<DWORD>(n, 2);
    PHYSICAL_MONITOR pm[2]{};
    if (GetPhysicalMonitorsFromHMONITOR(hm, n, pm)) {
        for (DWORD i = 0; i < n && (int)g_monitors.size() < MAX_MON; ++i) {
            DWORD mn = 0, cu = 0, mx = 0;
            if (GetMonitorBrightness(pm[i].hPhysicalMonitor, &mn, &cu, &mx) && mx > mn) {
                MonitorItem m;
                m.phys = pm[i].hPhysicalMonitor; m.mn = mn; m.cur = cu; m.mx = mx;
                m.ratio = (float)(cu - mn) / (float)(mx - mn);
                size_t idx = g_monitors.size();
                if (idx < g_mon_names.size() && !g_mon_names[idx].empty()) {
                    m.name = g_mon_names[idx];
                } else {
                    wchar_t b[32]; swprintf_s(b, L"Display %d", (int)idx + 1);
                    m.name = b;
                }
                g_monitors.push_back(std::move(m));
            } else DestroyPhysicalMonitor(pm[i].hPhysicalMonitor);
        }
    }
    return TRUE;
}
static void refresh_monitors() {
    clear_monitors();
    g_mon_names = load_monitor_names();
    EnumDisplayMonitors(nullptr, nullptr, mon_cb, 0);
}

static int devices_base_y() {
    int base = g_sessions.empty() ? 100 : 88 + (int)g_sessions.size() * VOL_ROW_H;
    if (!g_monitors.empty()) base += 32 + (int)g_monitors.size() * VOL_ROW_H + 6;
    return base;
}

static float target_h() {
    if (!g_expanded) return (float)VOL_COLLAPSED_H;
    int sc = (int)g_sessions.size(), mc = (int)g_monitors.size(), dc = (int)g_devices.size();
    int h = sc > 0 ? 84 + sc * VOL_ROW_H + 4 : 100;
    if (mc > 0) h += 32 + mc * VOL_ROW_H + 6;
    if (dc > 1) h += 30 + dc * DEV_ROW_H + 6;
    return (float)h;
}
static void draw_thumb(float cx, float cy, float inner_r, float a, bool muted = false) {
    float o = g_theme.dark ? 0.27f : 1.0f, rng = g_theme.dark ? 1.0f : 0.0f;
    g_surf.fill_circle(cx, cy, 8.0f, o, o, o, a);
    g_surf.stroke_circle(cx, cy, 8.0f, 1.0f, rng, rng, rng, 0.14f * a);
    float mm = muted ? 1.0f : 0.0f;
    float gray = g_theme.dark ? 0.62f : 0.48f;
    float ar = g_theme.ar * (1.0f - mm) + gray * mm;
    float ag = g_theme.ag * (1.0f - mm) + gray * mm;
    float ab = g_theme.ab * (1.0f - mm) + gray * mm;
    g_surf.fill_circle(cx, cy, inner_r, ar, ag, ab, a);
}

static void render_frame() {
    if (!g_visible) return;
    int h = std::max(VOL_COLLAPSED_H, (int)lroundf(g_height.value));
    float op = std::clamp(g_open_tr.progress, 0.0f, 1.0f);
    float ef = std::clamp(g_expand_fade.value, 0.0f, 1.0f);
    float mv = std::clamp(g_master_vis.value, 0.0f, 1.0f);
    float mm = std::clamp(g_mute_mix.value, 0.0f, 1.0f);
    // Subtle 14px Windows 11 native slide-up; skip redundant SetWindowPos/alpha calls!
    int dy = (int)lroundf(14.0f * (1.0f - op));
    int wy = g_bottom_y - h + dy;
    BYTE alpha = (BYTE)std::clamp((int)lroundf(op * 255.0f), 0, 255);
    if (alpha != g_last_alpha) {
        SetLayeredWindowAttributes(g_hwnd, 0, alpha, LWA_ALPHA);
        g_last_alpha = alpha;
    }
    if (wy != g_last_win_y || h != g_last_win_h) {
        SetWindowPos(g_hwnd, nullptr, g_base_x, wy, VOL_W, h, SWP_NOZORDER | SWP_NOACTIVATE);
        g_last_win_y = wy;
        g_last_win_h = h;
    }

    g_surf.resize(VOL_W, h);
    if (!g_surf.begin()) return;
    g_surf.clear(0, 0, 0, 0);

    g_surf.glass_panel(0, 0, (float)VOL_W, (float)h, ui::card_radius(), g_theme.dark);

    const auto &sc = cfg::get();
    float fg = g_theme.fg();
    float gray = g_theme.dark ? 0.58f : 0.45f;
    float ar = g_theme.ar * (1.0f - mm) + gray * mm;
    float ag = g_theme.ag * (1.0f - mm) + gray * mm;
    float ab = g_theme.ab * (1.0f - mm) + gray * mm;
    float r_card = ui::card_radius();

    // Master row style (default: block-meter Liquid Fill clipped strictly to [0, fill_w])
    float fill_w = std::clamp((float)VOL_W * mv, 0.0f, (float)VOL_W);
    if (sc.vol_style == "fluent-refined") {
        float tx = 48.0f, tw = (float)(VOL_W - 128);
        g_surf.icon_speaker(24.0f, 24.0f, 17.0f, mv, g_muted, fg, fg, fg, g_muted ? 0.62f : 0.96f);
        g_surf.fill_round(tx, 22.0f, tw, 4.0f, 2.0f, fg, fg, fg, ui::ds::TRACK_A);
        g_surf.fill_round(tx, 22.0f, tw * mv, 4.0f, 2.0f, ar, ag, ab, 0.96f);
        draw_thumb(tx + tw * mv, 24.0f, g_thumb_r.value, 1.0f, g_muted);
    } else if (sc.vol_style == "minimal-line") {
        g_surf.icon_speaker(24.0f, 24.0f, 17.0f, mv, g_muted, fg, fg, fg, g_muted ? 0.62f : 0.96f);
        std::wstring mlbl = L"Volume";
        for (auto &d : g_devices) if (d.is_default) {
            mlbl = (d.kind == 2) ? L"Headphones" : (d.kind == 1 ? L"Bluetooth" : L"Speakers");
            break;
        }
        g_surf.text(mlbl, 44.0f, 8.0f, 118.0f, 32.0f, 13.0f, 600, 0, fg, fg, fg, g_muted ? 0.58f : 0.96f);
        g_surf.fill_round(10.0f, (float)VOL_COLLAPSED_H - 5.0f, (float)(VOL_W - 20), 3.0f, 1.5f, fg, fg, fg, 0.14f);
        g_surf.fill_round(10.0f, (float)VOL_COLLAPSED_H - 5.0f, (float)(VOL_W - 20) * mv, 3.0f, 1.5f, ar, ag, ab, 0.98f);
    } else if (sc.vol_style == "smooth-pill") {
        if (fill_w > 1.0f) {
            g_surf.fill_round(6.0f, 6.0f, (float)(VOL_W - 12), 36.0f, std::min(r_card, 10.0f), fg, fg, fg, g_theme.dark ? 0.06f : 0.05f);
            g_surf.fill_round(6.0f, 6.0f, std::max(8.0f, (float)(VOL_W - 12) * mv), 36.0f, std::min(r_card, 10.0f), ar, ag, ab, g_theme.dark ? 0.34f : 0.24f);
        }
        g_surf.icon_speaker(24.0f, 24.0f, 17.0f, mv, g_muted, fg, fg, fg, g_muted ? 0.62f : 0.96f);
        std::wstring mlbl = L"Volume";
        for (auto &d : g_devices) if (d.is_default) {
            mlbl = (d.kind == 2) ? L"Headphones" : (d.kind == 1 ? L"Bluetooth" : L"Speakers");
            break;
        }
        g_surf.text(mlbl, 44.0f, 8.0f, 118.0f, 32.0f, 13.0f, 600, 0, fg, fg, fg, g_muted ? 0.58f : 0.96f);
    } else {
        if (fill_w > 1.0f && g_surf.rt) {
            g_surf.rt->PushAxisAlignedClip(D2D1::RectF(0.0f, 0.0f, fill_w, (float)VOL_COLLAPSED_H), D2D1_ANTIALIAS_MODE_ALIASED);
            g_surf.fill_round(0, 0, (float)VOL_W, (float)VOL_COLLAPSED_H, r_card, ar, ag, ab, g_theme.dark ? 0.34f : 0.24f);
            g_surf.rt->PopAxisAlignedClip();
        }
        g_surf.icon_speaker(24.0f, 24.0f, 17.0f, mv, g_muted, fg, fg, fg, g_muted ? 0.62f : 0.96f);
        std::wstring mlbl = L"Volume";
        for (auto &d : g_devices) if (d.is_default) {
            mlbl = (d.kind == 2) ? L"Headphones" : (d.kind == 1 ? L"Bluetooth" : L"Speakers");
            break;
        }
        g_surf.text(mlbl, 44.0f, 8.0f, 118.0f, 32.0f, 13.0f, 600, 0, fg, fg, fg, g_muted ? 0.58f : 0.96f);
    }
    wchar_t pct[16]; swprintf_s(pct, L"%d%%", (int)lroundf(g_master * 100.0f));
    g_surf.text_tabular(pct, (float)(VOL_W - 82), 8.0f, 44.0f, 32.0f, 14.0f, 700, 2, fg, fg, fg, g_muted ? 0.55f : 0.98f);
    g_surf.icon_chevron(VOL_W - 20.0f, 24.0f, 10.5f, g_chev.value * 180.0f, fg, fg, fg, 0.86f);

    // Mixer + brightness + output devices
    if (ef > 0.02f && h > 54) {
        g_surf.line(ui::ds::SP_MD, 50.0f, VOL_W - ui::ds::SP_MD, 50.0f, ui::ds::BORDER_W, fg, fg, fg, ui::ds::DIVIDER_A * ef);
        if (h > 64) {
            std::wstring hdr = (g_hover_row >= 0 && g_hover_row < (int)g_sessions.size()) ? g_sessions[g_hover_row].name : L"Volume Mixer";
            g_surf.text(hdr, ui::ds::SP_LG, 55.0f, VOL_W - 32.0f, 22.0f, 12.5f, 600, 0,
                g_hover_row >= 0 ? g_theme.ar : fg, g_hover_row >= 0 ? g_theme.ag : fg, g_hover_row >= 0 ? g_theme.ab : fg, ef);
        }
        float stx = 48.0f, stw = (float)(VOL_W - 100);
        for (int i = 0; i < (int)g_sessions.size(); ++i) {
            float ry = (float)(82 + i * VOL_ROW_H); if (ry > h - 6) break;
            auto &s = g_sessions[i];
            if (g_hover_row == i) g_surf.fill_round(ui::ds::SP_SM, ry + 1.0f, VOL_W - 16.0f, 32.0f, ui::ds::R_ITEM, fg, fg, fg, (g_theme.dark ? ui::ds::HOVER_DARK : ui::ds::HOVER_LIGHT) * ef);
            g_surf.draw_icon(s.exe, 13.0f, ry + 7.0f, 20.0f, (s.muted ? 0.45f : 1.0f) * ef);
            g_surf.fill_round(stx, ry + 15.0f, stw, 4.0f, 2.0f, fg, fg, fg, ui::ds::TRACK_A * ef);
            g_surf.fill_round(stx, ry + 15.0f, stw * s.level, 4.0f, 2.0f, s.muted ? gray : g_theme.ar, s.muted ? gray : g_theme.ag, s.muted ? gray : g_theme.ab, ef);
            draw_thumb(stx + stw * s.level, ry + 17.0f, g_drag_sess == i ? 3.8f : (g_hover_row == i ? 5.2f : 4.5f), ef, s.muted);
            wchar_t sp[16]; swprintf_s(sp, L"%d", (int)lroundf(s.level * 100.0f));
            g_surf.text_tabular(sp, (float)(VOL_W - 44), ry + 7.0f, 32.0f, 20.0f, 11.5f, 400, 1, fg, fg, fg, 0.85f * ef);
        }
        int base = g_sessions.empty() ? 100 : 88 + (int)g_sessions.size() * VOL_ROW_H;
        if (!g_monitors.empty() && base < h - 8) {
            g_surf.line(ui::ds::SP_MD, (float)base, VOL_W - ui::ds::SP_MD, (float)base, ui::ds::BORDER_W, fg, fg, fg, ui::ds::DIVIDER_A * ef);
            std::wstring bh = (g_hover_mon >= 0 && g_hover_mon < (int)g_monitors.size()) ? g_monitors[g_hover_mon].name : L"Brightness";
            g_surf.text(bh, ui::ds::SP_LG, (float)(base + 5), VOL_W - 32.0f, 22.0f, 12.5f, 600, 0,
                g_hover_mon >= 0 ? g_theme.ar : fg, g_hover_mon >= 0 ? g_theme.ag : fg, g_hover_mon >= 0 ? g_theme.ab : fg, ef);
            for (int i = 0; i < (int)g_monitors.size(); ++i) {
                float ry = (float)(base + 32 + i * VOL_ROW_H); if (ry > h - 6) break;
                auto &m = g_monitors[i];
                if (g_hover_mon == i) g_surf.fill_round(ui::ds::SP_SM, ry + 1.0f, VOL_W - 16.0f, 32.0f, ui::ds::R_ITEM, fg, fg, fg, (g_theme.dark ? ui::ds::HOVER_DARK : ui::ds::HOVER_LIGHT) * ef);
                g_surf.icon_sun(23.0f, ry + 17.0f, 16.0f, fg, fg, fg, 0.88f * ef);
                g_surf.fill_round(stx, ry + 15.0f, stw, 4.0f, 2.0f, fg, fg, fg, ui::ds::TRACK_A * ef);
                g_surf.fill_round(stx, ry + 15.0f, stw * m.ratio, 4.0f, 2.0f, g_theme.ar, g_theme.ag, g_theme.ab, ef);
                draw_thumb(stx + stw * m.ratio, ry + 17.0f, g_drag_mon == i ? 3.8f : (g_hover_mon == i ? 5.2f : 4.5f), ef, false);
                wchar_t mp[16]; swprintf_s(mp, L"%d", (int)lroundf(m.ratio * 100.0f));
                g_surf.text_tabular(mp, (float)(VOL_W - 44), ry + 7.0f, 32.0f, 20.0f, 11.5f, 400, 1, fg, fg, fg, 0.85f * ef);
            }
        }
        int dbase = devices_base_y();
        if (g_devices.size() > 1 && dbase < h - 8) {
            g_surf.line(ui::ds::SP_MD, (float)dbase, VOL_W - ui::ds::SP_MD, (float)dbase, ui::ds::BORDER_W, fg, fg, fg, ui::ds::DIVIDER_A * ef);
            g_surf.text(L"Output Device", ui::ds::SP_LG, (float)(dbase + 5), VOL_W - 32.0f, 20.0f, 12.5f, 600, 0, fg, fg, fg, ef);
            for (int i = 0; i < (int)g_devices.size(); ++i) {
                float ry = (float)(dbase + 28 + i * DEV_ROW_H); if (ry > h - 6) break;
                auto &d = g_devices[i];
                bool hov = (g_hover_dev == i);
                if (hov || d.is_default) {
                    float a = hov ? (g_theme.dark ? ui::ds::HOVER_DARK : ui::ds::HOVER_LIGHT) : (g_theme.dark ? 0.05f : 0.03f);
                    g_surf.fill_round(ui::ds::SP_SM, ry + 1.0f, VOL_W - 16.0f, DEV_ROW_H - 2.0f, ui::ds::R_ITEM,
                        d.is_default ? g_theme.ar : fg, d.is_default ? g_theme.ag : fg, d.is_default ? g_theme.ab : fg, (d.is_default ? 0.14f : a) * ef);
                }
                g_surf.icon_output_device(23.0f, ry + DEV_ROW_H * 0.5f, 14.0f, d.kind,
                    d.is_default ? g_theme.ar : fg, d.is_default ? g_theme.ag : fg, d.is_default ? g_theme.ab : fg, (d.is_default ? 1.0f : (d.active ? 0.80f : 0.42f)) * ef);
                g_surf.text(d.name, 40.0f, ry, VOL_W - (d.is_bt ? 86.0f : 72.0f), (float)DEV_ROW_H, 12.0f, d.is_default ? 600 : 400, 0,
                    fg, fg, fg, (d.is_default ? 0.98f : (d.active ? 0.82f : 0.48f)) * ef);
                if (d.is_bt && d.has_container) {
                    float bx = d.is_default ? (VOL_W - 44.0f) : (VOL_W - 22.0f);
                    g_surf.icon_link(bx, ry + DEV_ROW_H * 0.5f, 11.5f, d.active,
                        d.active ? g_theme.ar : fg, d.active ? g_theme.ag : fg, d.active ? g_theme.ab : fg, (d.active ? 0.9f : 0.65f) * ef);
                }
                if (d.is_default) {
                    g_surf.icon_check(VOL_W - 22.0f, ry + DEV_ROW_H * 0.5f, 11.5f, g_theme.ar, g_theme.ag, g_theme.ab, ef);
                }
            }
        }
    }

    g_surf.glass_rim(0, 0, (float)VOL_W, (float)h, r_card, g_theme.dark);
    g_surf.end();
}

static bool g_style_init = false;
static bool g_style_dark = true;
static std::string g_style_mat, g_style_corners;
static float g_style_op = -1.0f;
static bool g_vol_clickthrough = false;
static std::atomic<bool> g_d3d_fs{false};

static void sync_vol_window_style(bool force = false) {
    const auto &sc = cfg::get();
    if (!force && g_style_init && g_style_dark == g_theme.dark &&
        g_style_mat == sc.material && g_style_corners == sc.corners &&
        fabsf(g_style_op - sc.opacity) < 0.005f) {
        return;
    }
    ui::apply_window_style(g_hwnd, g_theme.dark, VOL_W, g_last_win_h > 0 ? g_last_win_h : VOL_COLLAPSED_H);
    ui::apply_window_style(g_osd_hwnd, g_theme.dark, g_osd_w, OSD_H);
    g_style_init = true;
    g_style_dark = g_theme.dark;
    g_style_mat = sc.material;
    g_style_corners = sc.corners;
    g_style_op = sc.opacity;
}

static void set_vol_clickthrough(bool on) {
    if (on == g_vol_clickthrough || !g_hwnd) return;
    LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
    if (on) ex |= WS_EX_TRANSPARENT;
    else    ex &= ~WS_EX_TRANSPARENT;
    SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex);
    g_vol_clickthrough = on;
}

static void open_vol(bool expand_too) {
    g_theme.refresh();
    const auto &sc = cfg::get();
    g_open_tr.open_dur = sc.motion_open_dur();
    g_open_tr.close_dur = sc.motion_close_dur();

    HWND fg_win = GetForegroundWindow();
    bool fs = ui::is_fullscreen_on(nullptr);
    RECT wa{};
    if (fs && fg_win) {
        MONITORINFO mi{ sizeof(mi) };
        if (GetMonitorInfoW(MonitorFromWindow(fg_win, MONITOR_DEFAULTTONEAREST), &mi)) wa = mi.rcMonitor;
        else SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    }
    g_base_x = wa.left + (wa.right - wa.left - VOL_W) / 2;
    g_bottom_y = wa.bottom - (fs ? 28 : 16);
    g_frame_ms = ui::refresh_interval_ms();
    double now = ui::now_sec();

    if (expand_too) {
        g_expanded = !g_expanded;
        if (g_expanded) { refresh_sessions(); refresh_monitors(); refresh_devices(); }
        g_chev.target = g_expanded ? 1.0f : 0.0f;
        g_expand_fade.target = g_expanded ? 1.0f : 0.0f;
    }
    // Click-through overlay while in fullscreen (collapsed) so games never lose mouse/focus!
    set_vol_clickthrough(fs && !g_expanded);

    if (!g_visible) {
        sync_vol_window_style(false);
        if (g_devices.empty()) refresh_devices();
        g_surf.open(&g_eng, g_hwnd, VOL_W, VOL_COLLAPSED_H);
        g_open_tr.snap(0.0f);
        g_open_tr.open(now);
        g_height.snap((float)VOL_COLLAPSED_H);
        if (!expand_too) {
            g_chev.snap(0.0f); g_expand_fade.snap(0.0f);
            g_expanded = false;
        }
        g_master_vis.snap(g_master);
        g_mute_mix.snap(g_muted ? 1.0f : 0.0f);
        g_thumb_r.snap(4.5f);
        g_hover_dev = -1;
        g_visible = true; g_closing = false;
        g_last_alpha = 0; g_last_win_y = g_bottom_y - VOL_COLLAPSED_H + 14; g_last_win_h = VOL_COLLAPSED_H;
        SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);
        SetWindowPos(g_hwnd, HWND_TOPMOST, g_base_x, g_last_win_y, VOL_W, VOL_COLLAPSED_H,
            SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    } else if (g_closing) {
        g_closing = false;
        g_open_tr.open(now);
    }
    g_last_input_ms = GetTickCount64();
    g_last_t = now;
    SetTimer(g_hwnd, 1, g_frame_ms, nullptr);
}

static void render_osd() {
    if (!g_osd_visible || !g_osd_hwnd) return;
    float op = std::clamp(g_osd_tr.progress, 0.0f, 1.0f);
    int dy = (int)lroundf(14.0f * (1.0f - op));
    int wy = g_osd_base_y + dy;
    BYTE alpha = (BYTE)std::clamp((int)lroundf(op * 255.0f), 0, 255);
    if (alpha != g_osd_last_alpha) {
        SetLayeredWindowAttributes(g_osd_hwnd, 0, alpha, LWA_ALPHA);
        g_osd_last_alpha = alpha;
    }
    if (wy != g_osd_last_y) {
        SetWindowPos(g_osd_hwnd, nullptr, g_osd_base_x, wy, g_osd_w, OSD_H, SWP_NOZORDER | SWP_NOACTIVATE);
        g_osd_last_y = wy;
    }

    g_osd_surf.resize(g_osd_w, OSD_H);
    if (!g_osd_surf.begin()) return;
    g_osd_surf.clear(0, 0, 0, 0);

    g_osd_surf.glass_panel(0, 0, (float)g_osd_w, (float)OSD_H, ui::card_radius(), g_theme.dark);

    float fg = g_theme.fg();
    bool accent_icon = (g_osd_kind == OsdKind::Device) || g_osd_lock_on;
    float ir = accent_icon ? g_theme.ar : fg;
    float ig = accent_icon ? g_theme.ag : fg;
    float ib = accent_icon ? g_theme.ab : fg;
    float ia = accent_icon ? 0.98f : 0.72f;

    if (g_osd_kind == OsdKind::Lock) {
        g_osd_surf.icon_lock_state(26.0f, 22.0f, 17.5f, g_osd_lock_on, ir, ig, ib, ia);
    } else {
        g_osd_surf.icon_output_device(26.0f, 22.0f, 17.5f, g_osd_dev_kind, ir, ig, ib, ia);
    }
    g_osd_surf.text(g_osd_text, 44.0f, 6.0f, (float)g_osd_w - 60.0f, 32.0f, 13.5f, 500, 1, fg, fg, fg, 0.96f);

    float bp = std::clamp(g_osd_bar.value, 0.0f, 1.0f);
    float iw = 34.0f + bp * 30.0f;
    float io = 0.25f + bp * 0.75f;
    g_osd_surf.fill_round((float)g_osd_w * 0.5f - iw * 0.5f, (float)OSD_H - 9.0f, iw, 3.0f, 1.5f, g_theme.ar, g_theme.ag, g_theme.ab, io);

    g_osd_surf.glass_rim(0, 0, (float)g_osd_w, (float)OSD_H, ui::card_radius(), g_theme.dark);
    g_osd_surf.end();
}

static void show_osd(OsdKind kind, const std::wstring &text, int dev_kind, bool lock_on) {
    if (!g_osd_hwnd) return;
    g_theme.refresh();
    const auto &sc = cfg::get();
    g_osd_tr.open_dur = sc.motion_open_dur();
    g_osd_tr.close_dur = sc.motion_close_dur();
    g_osd_kind = kind;
    g_osd_text = text;
    g_osd_dev_kind = dev_kind;
    g_osd_lock_on = lock_on;

    if (!g_osd_surf.rt) g_osd_surf.open(&g_eng, g_osd_hwnd, OSD_MIN_W, OSD_H);
    float tw = g_osd_surf.measure(text, 13.5f, 500);
    g_osd_w = std::clamp((int)ceilf(tw + 74.0f), OSD_MIN_W, OSD_MAX_W);

    RECT wa{};
    HWND fg_win = GetForegroundWindow();
    bool fs = ui::is_fullscreen_on(nullptr);
    if (fs && fg_win) {
        MONITORINFO mi{ sizeof(mi) };
        if (GetMonitorInfoW(MonitorFromWindow(fg_win, MONITOR_DEFAULTTONEAREST), &mi)) wa = mi.rcMonitor;
        else SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    }
    g_osd_base_x = wa.left + (wa.right - wa.left - g_osd_w) / 2;
    g_osd_base_y = wa.bottom - OSD_H - (fs ? 28 : 16);
    if (g_visible) {
        int vol_h = std::max(VOL_COLLAPSED_H, (int)lroundf(g_height.value));
        g_osd_base_y -= (vol_h + 10);
    }

    double now = ui::now_sec();
    g_frame_ms = ui::refresh_interval_ms();
    float bar_target = (kind == OsdKind::Device || lock_on) ? 1.0f : 0.0f;
    if (!g_osd_visible) {
        sync_vol_window_style(false);
        g_osd_surf.open(&g_eng, g_osd_hwnd, g_osd_w, OSD_H);
        g_osd_tr.snap(0.0f);
        g_osd_tr.open(now);
        g_osd_bar.snap(kind == OsdKind::Device ? 0.0f : (lock_on ? 0.0f : 1.0f));
        g_osd_bar.target = bar_target;
        g_osd_visible = true; g_osd_closing = false;
        g_osd_last_alpha = 0; g_osd_last_y = g_osd_base_y + 14;
        SetLayeredWindowAttributes(g_osd_hwnd, 0, 0, LWA_ALPHA);
        SetWindowPos(g_osd_hwnd, HWND_TOPMOST, g_osd_base_x, g_osd_last_y, g_osd_w, OSD_H,
            SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    } else {
        g_osd_closing = false;
        g_osd_tr.open(now);
        g_osd_bar.target = bar_target;
        SetWindowPos(g_osd_hwnd, nullptr, g_osd_base_x, g_osd_base_y, g_osd_w, OSD_H,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        g_osd_last_y = g_osd_base_y;
    }
    g_osd_show_ms = GetTickCount64();
    g_osd_last_t = now;
    SetTimer(g_hwnd, 2, g_frame_ms, nullptr);
    render_osd();
}

static LRESULT CALLBACK hook_proc(int code, WPARAM wp, LPARAM lp) {
    if (code >= 0 && cfg::get().mod_volume_enabled) {
        auto *kb = (KBDLLHOOKSTRUCT *)lp;
        // Accept both physical and driver-injected volume keys (FN keys / wireless headsets / Bluetooth).
        if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
            if (kb->vkCode == VK_VOLUME_UP || kb->vkCode == VK_VOLUME_DOWN || kb->vkCode == VK_VOLUME_MUTE) {
                // In true D3D Exclusive Fullscreen (QUNS=3), unsigned Win32 HWNDs cannot render above the game
                // without kicking it out of fullscreen; let Windows' native ZBID_SYSTEM_TOOLS OSD show cleanly!
                if (g_d3d_fs.load()) return CallNextHookEx(nullptr, code, wp, lp);
                PostMessageW(g_hwnd, WM_USER + 40, kb->vkCode, 0);
                // Swallow volume keys so Windows' overlapping native OSD never appears on desktop / borderless!
                return 1;
            }
            if (kb->vkCode == 'V' && (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_MENU) & 0x8000)) {
                PostMessageW(g_hwnd, WM_USER + 42, 0, 0);
            }
        } else if (wp == WM_KEYUP || wp == WM_SYSKEYUP) {
            if (kb->vkCode == VK_CAPITAL || kb->vkCode == VK_NUMLOCK || kb->vkCode == VK_SCROLL) {
                PostMessageW(g_hwnd, WM_USER + 45, kb->vkCode, 0);
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (hwnd == g_osd_hwnd) {
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATEANDEAT;
        if (msg == WM_NCACTIVATE) return TRUE;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (msg == cfg::changed_msg()) {
        const auto &sc = cfg::get(true);
        g_theme.refresh();
        sync_vol_window_style(true);
        if (!sc.mod_volume_enabled) {
            if (g_visible) { g_visible = g_closing = false; ShowWindow(g_hwnd, SW_HIDE); }
            if (g_osd_visible) { g_osd_visible = g_osd_closing = false; ShowWindow(g_osd_hwnd, SW_HIDE); }
            return 0;
        }
        if (g_visible) render_frame();
        if (g_osd_visible) render_osd();
        return 0;
    }
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return g_vol_clickthrough ? MA_NOACTIVATEANDEAT : MA_NOACTIVATE;
    case WM_NCACTIVATE: return TRUE;
    case WM_USER + 40: {
        read_master();
        const auto &sc = cfg::get();
        float step = std::clamp(sc.vol_step, 1, 10) / 100.0f;
        g_last_self_ms = GetTickCount64();
        if (wp == VK_VOLUME_UP) {
            g_master = std::clamp(g_master + step, 0.0f, 1.0f); g_muted = false;
            if (g_ep) { g_ep->SetMute(FALSE, nullptr); g_ep->SetMasterVolumeLevelScalar(g_master, nullptr); }
            if (sc.vol_chime) MessageBeep(0xFFFFFFFF);
        } else if (wp == VK_VOLUME_DOWN) {
            g_master = std::clamp(g_master - step, 0.0f, 1.0f);
            if (g_ep) g_ep->SetMasterVolumeLevelScalar(g_master, nullptr);
            if (sc.vol_chime) MessageBeep(0xFFFFFFFF);
        } else if (wp == VK_VOLUME_MUTE) {
            g_muted = !g_muted; if (g_ep) g_ep->SetMute(g_muted ? TRUE : FALSE, nullptr);
        }
        open_vol(false);
        return 0;
    }
    case WM_USER + 42: if (!cfg::get().mod_volume_enabled) return 0; read_master(); open_vol(true); return 0;
    case WM_USER + 43: if (!cfg::get().mod_volume_enabled) return 0; read_master(); if (!g_d3d_fs.load()) open_vol(false); return 0;
    case WM_USER + 44: {
        if (!cfg::get().mod_volume_enabled) return 0;
        AudioDevItem dev;
        if (!get_default_device_info(dev)) return 0;
        if (dev.id == g_last_default_dev_id) return 0;
        g_last_default_dev_id = dev.id;
        g_last_self_ms = GetTickCount64();
        rebind_master_endpoint();
        if (g_expanded) {
            refresh_devices();
            refresh_sessions();
        }
        if (GetTickCount64() - g_last_self_dev_ms > 500 && cfg::get().osd_output_device) {
            std::wstring nl = dev.name;
            for (auto &c : nl) c = (wchar_t)towlower(c);
            const wchar_t *short_name = (dev.kind == 2 ||
                nl.find(L"headphone") != std::wstring::npos ||
                nl.find(L"headset") != std::wstring::npos ||
                nl.find(L"auricular") != std::wstring::npos ||
                nl.find(L"airpod") != std::wstring::npos ||
                nl.find(L"buds") != std::wstring::npos) ? L"Headphones" :
                (dev.kind == 1 ? L"Bluetooth" : L"Speakers");
            std::wstring label = (cfg::get().osd_label_mode == "full" && !dev.name.empty()) ? dev.name : short_name;
            show_osd(OsdKind::Device, label, dev.kind, true);
        }
        return 0;
    }
    case WM_USER + 45: {
        g_pending_lock_vk = (UINT)wp;
        SetTimer(hwnd, 3, 20, nullptr);
        return 0;
    }
    case WM_TIMER: {
        if (wp == 4) {
            g_d3d_fs.store(ui::is_exclusive_d3d_fullscreen());
            return 0;
        }
        if (wp == 3) {
            KillTimer(hwnd, 3);
            const auto &sc = cfg::get();
            bool on = (GetKeyState((int)g_pending_lock_vk) & 1) != 0;
            std::wstring label;
            if (g_pending_lock_vk == VK_CAPITAL && sc.osd_caps_lock) label = on ? L"Caps Lock On" : L"Caps Lock Off";
            else if (g_pending_lock_vk == VK_NUMLOCK && sc.osd_num_lock) label = on ? L"Num Lock On" : L"Num Lock Off";
            else if (g_pending_lock_vk == VK_SCROLL && sc.osd_scroll_lock) label = on ? L"Scroll Lock On" : L"Scroll Lock Off";
            if (!label.empty()) show_osd(OsdKind::Lock, label, 0, on);
            return 0;
        }
        if (wp == 2) {
            double now_s = ui::now_sec();
            float dt = (float)(now_s - g_osd_last_t);
            g_osd_last_t = now_s;
            ULONGLONG now = GetTickCount64();
            if (!g_osd_closing && now - g_osd_show_ms > (ULONGLONG)cfg::get().osd_duration_ms) {
                g_osd_closing = true;
                g_osd_tr.close(now_s);
            }
            bool m = g_osd_tr.step(now_s);
            m |= g_osd_bar.step_norm(dt);
            if (g_osd_closing && !m && g_osd_tr.progress <= 0.004f) {
                g_osd_visible = g_osd_closing = false;
                g_osd_last_y = -99999; g_osd_last_alpha = -1;
                ShowWindow(g_osd_hwnd, SW_HIDE);
                g_osd_surf.close_rt();
                KillTimer(hwnd, 2);
                return 0;
            }
            render_osd();
            return 0;
        }
        double now_s = ui::now_sec();
        float dt = (float)(now_s - g_last_t);
        g_last_t = now_s;
        ULONGLONG now = GetTickCount64();
        POINT pt; GetCursorPos(&pt); RECT rc{};
        bool over = GetWindowRect(hwnd, &rc) && PtInRect(&rc, pt);
        if (!g_closing && (over || g_drag_master || g_drag_sess >= 0 || g_drag_mon >= 0)) g_last_input_ms = now;
        else if (!g_closing && now - g_last_input_ms > (ULONGLONG)cfg::get().vol_auto_hide_ms) { g_closing = true; g_open_tr.close(now_s); }

        g_height.target = target_h();
        g_thumb_r.target = g_drag_master ? 3.7f : (g_hover_master ? 5.6f : 4.5f);
        g_mute_mix.target = g_muted ? 1.0f : 0.0f;
        bool m = g_open_tr.step(now_s);
        m |= g_height.step(dt);
        m |= g_chev.step_norm(dt);
        m |= g_expand_fade.step_norm(dt);
        m |= g_thumb_r.step(dt, 0.01f, 0.01f);
        m |= g_mute_mix.step_norm(dt);
        if (g_drag_master) g_master_vis.snap(g_master);
        else { g_master_vis.target = g_master; m |= g_master_vis.step_norm(dt); }

        if (g_closing && !m && g_open_tr.progress <= 0.004f) {
            g_visible = g_closing = g_expanded = false;
            g_hover_master = false; g_hover_row = g_hover_mon = g_hover_dev = -1;
            g_last_win_y = -99999; g_last_win_h = -1; g_last_alpha = -1;
            ShowWindow(hwnd, SW_HIDE);
            clear_monitors();
            g_surf.close_rt();
            KillTimer(hwnd, 1);
            return 0;
        }
        render_frame();
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        g_last_input_ms = GetTickCount64();
        if (x >= 4 && x <= 42 && y >= 7 && y <= 43) {
            g_muted = !g_muted; if (g_ep) g_ep->SetMute(g_muted ? TRUE : FALSE, nullptr);
        } else if (x >= VOL_W - 40 && x <= VOL_W - 4 && y >= 7 && y <= 43) {
            open_vol(true);
        } else if (x >= 44 && x <= VOL_W - 40 && y >= 0 && y <= VOL_COLLAPSED_H) {
            g_drag_master = true; SetCapture(hwnd);
            g_master = std::clamp((float)x / (float)VOL_W, 0.0f, 1.0f);
            if (g_ep) g_ep->SetMasterVolumeLevelScalar(g_master, nullptr);
        } else if (g_expanded) {
            for (int i = 0; i < (int)g_sessions.size(); ++i) {
                int ry = 82 + i * VOL_ROW_H;
                if (y >= ry && y < ry + VOL_ROW_H) {
                    if (x >= 8 && x <= 40) {
                        g_sessions[i].muted = !g_sessions[i].muted;
                        g_sessions[i].vol->SetMute(g_sessions[i].muted ? TRUE : FALSE, nullptr);
                    } else if (x >= 44 && x <= VOL_W - 48) {
                        g_drag_sess = i; SetCapture(hwnd);
                        float r = std::clamp((x - 48.0f) / (VOL_W - 100.0f), 0.0f, 1.0f);
                        g_sessions[i].level = r; g_sessions[i].vol->SetMasterVolume(r, nullptr);
                    }
                    break;
                }
            }
            int base = g_sessions.empty() ? 100 : 88 + (int)g_sessions.size() * VOL_ROW_H;
            for (int i = 0; i < (int)g_monitors.size(); ++i) {
                int ry = base + 32 + i * VOL_ROW_H;
                if (y >= ry && y < ry + VOL_ROW_H && x >= 44 && x <= VOL_W - 48) {
                    g_drag_mon = i; SetCapture(hwnd);
                    auto &m = g_monitors[i];
                    m.ratio = std::clamp((x - 48.0f) / (VOL_W - 100.0f), 0.0f, 1.0f);
                    m.cur = m.mn + (DWORD)lroundf(m.ratio * (m.mx - m.mn));
                    SetMonitorBrightness(m.phys, m.cur);
                    break;
                }
            }
            int dbase = devices_base_y();
            if (g_devices.size() > 1) {
                for (int i = 0; i < (int)g_devices.size(); ++i) {
                    int ry = dbase + 28 + i * DEV_ROW_H;
                    if (y >= ry && y < ry + DEV_ROW_H && x >= 8 && x <= VOL_W - 8) {
                        auto &d = g_devices[i];
                        bool hit_bt_btn = d.is_bt && d.has_container &&
                            ((d.is_default && x >= VOL_W - 56 && x <= VOL_W - 32) || (!d.is_default && x >= VOL_W - 34));
                        if (!d.active && d.is_bt && d.has_container) {
                            bt_headset_toggle(d.container_id, true);
                            show_osd(OsdKind::Device, L"Connecting\u2026", d.kind, true);
                        } else if (hit_bt_btn) {
                            bt_headset_toggle(d.container_id, false);
                            show_osd(OsdKind::Device, L"Disconnected", d.kind, false);
                        } else if (d.active) {
                            g_last_self_ms = GetTickCount64();
                            g_last_self_dev_ms = g_last_self_ms;
                            if (set_default_audio_device(d.id)) {
                                g_last_default_dev_id = d.id;
                                rebind_master_endpoint();
                                refresh_devices();
                                refresh_sessions();
                            }
                        }
                        break;
                    }
                }
            }
        }
        render_frame();
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_drag_master || g_drag_sess >= 0 || g_drag_mon >= 0) ReleaseCapture();
        g_drag_master = false; g_drag_sess = g_drag_mon = -1;
        g_last_input_ms = GetTickCount64();
        return 0;
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        g_hover_master = (x >= 44 && x <= VOL_W - 40 && y >= 0 && y <= VOL_COLLAPSED_H);
        if (g_drag_master) {
            g_last_self_ms = GetTickCount64();
            g_master = std::clamp((float)x / (float)VOL_W, 0.0f, 1.0f);
            if (g_ep) g_ep->SetMasterVolumeLevelScalar(g_master, nullptr);
            g_last_input_ms = g_last_self_ms;
        } else if (g_drag_sess >= 0 && g_drag_sess < (int)g_sessions.size()) {
            float r = std::clamp((x - 48.0f) / (VOL_W - 100.0f), 0.0f, 1.0f);
            g_sessions[g_drag_sess].level = r; g_sessions[g_drag_sess].vol->SetMasterVolume(r, nullptr);
            g_last_input_ms = GetTickCount64();
        } else if (g_drag_mon >= 0 && g_drag_mon < (int)g_monitors.size()) {
            auto &m = g_monitors[g_drag_mon];
            m.ratio = std::clamp((x - 48.0f) / (VOL_W - 100.0f), 0.0f, 1.0f);
            m.cur = m.mn + (DWORD)lroundf(m.ratio * (m.mx - m.mn));
            SetMonitorBrightness(m.phys, m.cur);
            g_last_input_ms = GetTickCount64();
        } else if (g_expanded) {
            int nhr = -1, nhm = -1, nhd = -1;
            for (int i = 0; i < (int)g_sessions.size(); ++i) {
                int ry = 82 + i * VOL_ROW_H;
                if (y >= ry && y < ry + VOL_ROW_H) { nhr = i; break; }
            }
            int base = g_sessions.empty() ? 100 : 88 + (int)g_sessions.size() * VOL_ROW_H;
            for (int i = 0; i < (int)g_monitors.size(); ++i) {
                int ry = base + 32 + i * VOL_ROW_H;
                if (y >= ry && y < ry + VOL_ROW_H) { nhm = i; break; }
            }
            int dbase = devices_base_y();
            if (g_devices.size() > 1) {
                for (int i = 0; i < (int)g_devices.size(); ++i) {
                    int ry = dbase + 28 + i * DEV_ROW_H;
                    if (y >= ry && y < ry + DEV_ROW_H) { nhd = i; break; }
                }
            }
            g_hover_row = nhr; g_hover_mon = nhm; g_hover_dev = nhd;
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        float step = std::clamp(cfg::get().vol_step, 1, 10) / 100.0f;
        g_master = std::clamp(g_master + (d > 0 ? step : -step), 0.0f, 1.0f);
        if (g_ep) g_ep->SetMasterVolumeLevelScalar(g_master, nullptr);
        g_last_input_ms = GetTickCount64();
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int run_volume_module(HINSTANCE hi) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_theme.refresh();
    g_eng.init();

    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&g_enum))) && g_enum) {
        AudioDevItem initial_dev;
        if (get_default_device_info(initial_dev)) g_last_default_dev_id = initial_dev.id;
        IMMDevice *dev = nullptr;
        if (SUCCEEDED(g_enum->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) && dev) {
            dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void **)&g_ep);
            dev->Release();
        }
    }
    if (g_ep) g_ep->RegisterControlChangeNotify(&g_vol_cb);
    read_master();

    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"CppVolumePillWnd";
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        L"CppVolumePillWnd", L"Volume", WS_POPUP, -32000, -32000, VOL_W, VOL_COLLAPSED_H, nullptr, nullptr, hi, nullptr);
    ui::dark_frame(g_hwnd, g_theme.dark);
    ui::round_corners(g_hwnd, true);
    ui::disable_dwm_transitions(g_hwnd);
    ui::apply_acrylic(g_hwnd, g_theme.dark, 0);
    SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);

    g_osd_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED,
        L"CppVolumePillWnd", L"OSD", WS_POPUP, -32000, -32000, OSD_MIN_W, OSD_H, nullptr, nullptr, hi, nullptr);
    ui::dark_frame(g_osd_hwnd, g_theme.dark);
    ui::round_corners(g_osd_hwnd, true);
    ui::disable_dwm_transitions(g_osd_hwnd);
    ui::apply_acrylic(g_osd_hwnd, g_theme.dark, 0);
    SetLayeredWindowAttributes(g_osd_hwnd, 0, 0, LWA_ALPHA);

    if (g_enum) g_enum->RegisterEndpointNotificationCallback(&g_dev_cb);
    g_d3d_fs.store(ui::is_exclusive_d3d_fullscreen());
    SetTimer(g_hwnd, 4, 350, nullptr);
    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, hook_proc, hi, 0);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    clear_sessions(); clear_monitors();
    if (g_ep) { g_ep->UnregisterControlChangeNotify(&g_vol_cb); g_ep->Release(); }
    if (g_enum) { g_enum->UnregisterEndpointNotificationCallback(&g_dev_cb); g_enum->Release(); }
    if (g_hook) UnhookWindowsHookEx(g_hook);
    CoUninitialize();
    return 0;
}
