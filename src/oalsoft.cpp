#include "oalsoft.h"
#include <objbase.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <algorithm>
#include <cstring>
#include <vector>

namespace tmshaders {
namespace oalsoft {
namespace {

constexpr int kAlcFrequency = 0x1007;
constexpr int kAlcFormatChannels = 0x1990; // ALC_FORMAT_CHANNELS_SOFT
constexpr int kAlcFormatType = 0x1991;     // ALC_FORMAT_TYPE_SOFT
constexpr int kAlcStereo = 0x1501;         // ALC_STEREO_SOFT
constexpr int kAlcShort = 0x1402;          // ALC_SHORT_SOFT
constexpr REFERENCE_TIME kBuffer = 300000; // 30 ms in 100 ns units
// PKEY_Device_FriendlyName (functiondiscoverykeys_devpkey.h), here to need no GUID library.
const PROPERTYKEY kFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

template <typename T>
bool resolve(const Api& api, T& fn, const char* name, std::string& why) {
    fn = reinterpret_cast<T>(api.proc(name));
    if (!fn && why.empty()) why = std::string("it has no ") + name;
    return fn != nullptr;
}

bool resolveAll(Api& api, std::string& why) {
    bool ok = true;
    ok &= resolve(api, api.loopbackOpenDevice, "alcLoopbackOpenDeviceSOFT", why);
    ok &= resolve(api, api.isRenderFormatSupported, "alcIsRenderFormatSupportedSOFT", why);
    ok &= resolve(api, api.renderSamples, "alcRenderSamplesSOFT", why);
    ok &= resolve(api, api.closeDevice, "alcCloseDevice", why);
    ok &= resolve(api, api.createContext, "alcCreateContext", why);
    ok &= resolve(api, api.destroyContext, "alcDestroyContext", why);
    ok &= resolve(api, api.makeContextCurrent, "alcMakeContextCurrent", why);
    ok &= resolve(api, api.processContext, "alcProcessContext", why);
    ok &= resolve(api, api.getString, "alcGetString", why);
    ok &= resolve(api, api.getIntegerv, "alcGetIntegerv", why);
    ok &= resolve(api, api.getError, "alcGetError", why);
    ok &= resolve(api, api.isExtensionPresent, "alcIsExtensionPresent", why);
    ok &= resolve(api, api.getCurrentContext, "alcGetCurrentContext", why);
    ok &= resolve(api, api.alGetString, "alGetString", why);
    return ok;
}

// Default playback device changes (Windows' sound settings, headphones plugged in): the thread
// reopens on its next wake-up.
class Notifier : public IMMNotificationClient {
public:
    Notifier(std::atomic<bool>& flag, HANDLE wake) : m_flag(flag), m_wake(wake) {}
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_refs); }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = InterlockedDecrement(&m_refs);
        if (n == 0) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *out = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eConsole) {
            m_flag = true;
            SetEvent(m_wake);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    volatile ULONG m_refs = 1;
    std::atomic<bool>& m_flag;
    HANDLE m_wake;
};

template <typename T>
void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

} // namespace

bool Api::load(const std::wstring& path, std::string& why) {
    module = LoadLibraryW(path.c_str());
    if (!module) {
        why = "soft_oal.dll not found beside the mod (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    ownModule = true;
    if (!resolveAll(*this, why)) {
        FreeLibrary(module);
        *this = Api();
        return false;
    }
    return true;
}

bool Api::use(HMODULE m, std::string& why) {
    module = m;
    ownModule = false;
    if (!resolveAll(*this, why)) {
        *this = Api();
        return false;
    }
    return true;
}

int loopbackAttributes(const int* callerAttrs, int* out, int capacity) {
    int n = 0;
    const auto put = [&](int key, int value) {
        if (n + 2 >= capacity) return false;
        out[n++] = key;
        out[n++] = value;
        return true;
    };
    if (!put(kAlcFormatChannels, kAlcStereo) || !put(kAlcFormatType, kAlcShort) || !put(kAlcFrequency, kRate)) return 0;
    for (const int* a = callerAttrs; a && a[0] != 0; a += 2) {
        if (a[0] == kAlcFrequency || a[0] == kAlcFormatChannels || a[0] == kAlcFormatType) continue;
        if (!put(a[0], a[1])) return 0;
    }
    if (n + 1 > capacity) return 0;
    out[n++] = 0;
    return n;
}

// --- Output -------------------------------------------------------------------------

struct Output::Device {
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioRenderClient* render = nullptr;
    HANDLE event = nullptr;
    UINT32 frames = 0;
    bool open = false;
};

bool Output::start(const Api& api, void* device) {
    if (m_thread.joinable()) return true;
    m_api = &api;
    m_device = device;
    m_stop = false;
    m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_wake) return false;
    m_thread = std::thread([this] { run(); });
    return true;
}

void Output::stop() {
    if (!m_thread.joinable()) return;
    m_stop = true;
    SetEvent(m_wake);
    m_thread.join();
    CloseHandle(m_wake);
    m_wake = nullptr;
}

void Output::setExporting(bool on) {
    std::lock_guard<std::mutex> lock(m_mixMu);
    m_exporting = on;
}

bool Output::render(short* out, int frames) {
    if (frames <= 0) return true;
    std::lock_guard<std::mutex> lock(m_mixMu);
    if (!m_exporting || !m_api || !m_device) {
        memset(out, 0, static_cast<size_t>(frames) * kChannels * sizeof(short));
        return false;
    }
    m_api->renderSamples(m_device, out, frames);
    std::lock_guard<std::mutex> s(m_statsMu);
    m_stats.framesExported += static_cast<uint64_t>(frames);
    return true;
}

Output::Stats Output::stats() const {
    std::lock_guard<std::mutex> lock(m_statsMu);
    return m_stats;
}

std::string Output::deviceName() const {
    std::lock_guard<std::mutex> lock(m_statsMu);
    return m_name;
}

bool Output::openDevice(Device& d) {
    HRESULT hr = S_OK;
    if (!d.enumerator) {
        hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&d.enumerator));
        if (FAILED(hr)) return false;
        Notifier* n = new Notifier(m_reopen, m_wake);
        if (SUCCEEDED(d.enumerator->RegisterEndpointNotificationCallback(n))) {
            m_notifier = n;
        } else {
            n->Release();
        }
    }
    hr = d.enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &d.device);
    if (FAILED(hr)) return false;
    hr = d.device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&d.client));
    if (FAILED(hr)) return false;
    WAVEFORMATEXTENSIBLE wf{};
    wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wf.Format.nChannels = kChannels;
    wf.Format.nSamplesPerSec = kRate;
    wf.Format.wBitsPerSample = 16;
    wf.Format.nBlockAlign = static_cast<WORD>(kChannels * 2);
    wf.Format.nAvgBytesPerSec = kRate * wf.Format.nBlockAlign;
    wf.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wf.Samples.wValidBitsPerSample = 16;
    wf.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    wf.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    // Windows converts the rate and the channels to the device's own mix (Windows 10 and newer).
    const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    hr = d.client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, kBuffer, 0, &wf.Format, nullptr);
    if (FAILED(hr)) return false;
    if (!d.event) d.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!d.event || FAILED(d.client->SetEventHandle(d.event)) || FAILED(d.client->GetBufferSize(&d.frames)) ||
        FAILED(d.client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&d.render))))
        return false;
    // Start with the buffer full of silence: the first mixed sound comes a buffer later, no crackle.
    BYTE* data = nullptr;
    if (SUCCEEDED(d.render->GetBuffer(d.frames, &data))) d.render->ReleaseBuffer(d.frames, AUDCLNT_BUFFERFLAGS_SILENT);
    if (FAILED(d.client->Start())) return false;
    std::string name = "?";
    IPropertyStore* props = nullptr;
    if (SUCCEEDED(d.device->OpenPropertyStore(STGM_READ, &props))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR) {
            const int n = WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, nullptr, 0, nullptr, nullptr);
            if (n > 1) {
                name.assign(static_cast<size_t>(n - 1), '\0');
                WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, &name[0], n, nullptr, nullptr);
            }
        }
        PropVariantClear(&v);
        props->Release();
    }
    std::lock_guard<std::mutex> lock(m_statsMu);
    m_name = name;
    m_stats.bufferMs = 1000.0 * d.frames / kRate;
    d.open = true;
    return true;
}

void Output::closeDevice(Device& d) {
    if (d.client) d.client->Stop();
    release(d.render);
    release(d.client);
    release(d.device);
    d.open = false;
}

void Output::run() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // Pro audio priority (Windows' multimedia scheduler), when available.
    HMODULE avrt = LoadLibraryW(L"avrt.dll");
    HANDLE task = nullptr;
    if (avrt) {
        using SetFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
        DWORD index = 0;
        if (auto set = reinterpret_cast<SetFn>(GetProcAddress(avrt, "AvSetMmThreadCharacteristicsW"))) task = set(L"Pro Audio", &index);
    }
    Device d;
    std::vector<short> scratch(static_cast<size_t>(kRate / 10) * kChannels);
    LARGE_INTEGER frequency, last;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&last);
    DWORD retryAt = 0;
    while (!m_stop) {
        if (m_reopen.exchange(false) && d.open) {
            closeDevice(d);
            std::lock_guard<std::mutex> lock(m_statsMu);
            m_stats.deviceChanges++;
        }
        if (!d.open && GetTickCount() >= retryAt) {
            if (openDevice(d)) {
                std::lock_guard<std::mutex> lock(m_statsMu);
                m_stats.opens++;
            } else {
                closeDevice(d);
                retryAt = GetTickCount() + 1000;
                std::lock_guard<std::mutex> lock(m_statsMu);
                m_stats.failedOpens++;
            }
            QueryPerformanceCounter(&last);
        }
        if (!d.open) {
            // No device: the mixer's clock keeps running (the game's streams go on), the sound is dropped.
            WaitForSingleObject(m_wake, 10);
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            int frames = static_cast<int>(static_cast<double>(now.QuadPart - last.QuadPart) * kRate / static_cast<double>(frequency.QuadPart));
            frames = (std::min)(frames, kRate / 10);
            if (frames <= 0) continue;
            last = now;
            std::lock_guard<std::mutex> lock(m_mixMu);
            if (!m_exporting) {
                m_api->renderSamples(m_device, scratch.data(), frames);
                std::lock_guard<std::mutex> s(m_statsMu);
                m_stats.framesDropped += static_cast<uint64_t>(frames);
            }
            continue;
        }
        HANDLE waits[2] = {d.event, m_wake};
        WaitForMultipleObjects(2, waits, FALSE, 200);
        if (m_stop) break;
        UINT32 padding = 0;
        HRESULT hr = d.client->GetCurrentPadding(&padding);
        if (SUCCEEDED(hr) && padding < d.frames) {
            const UINT32 frames = d.frames - padding;
            BYTE* data = nullptr;
            hr = d.render->GetBuffer(frames, &data);
            if (SUCCEEDED(hr)) {
                bool silent = true;
                {
                    std::lock_guard<std::mutex> lock(m_mixMu);
                    if (!m_exporting) {
                        m_api->renderSamples(m_device, data, static_cast<int>(frames));
                        silent = false;
                    }
                }
                hr = d.render->ReleaseBuffer(frames, silent ? AUDCLNT_BUFFERFLAGS_SILENT : 0);
                std::lock_guard<std::mutex> s(m_statsMu);
                if (!silent) m_stats.framesPlayed += frames;
                if (padding == 0) m_stats.underruns++;
            }
        }
        if (FAILED(hr)) {
            // AUDCLNT_E_DEVICE_INVALIDATED (unplugged, its format changed) and anything else: open again.
            closeDevice(d);
            std::lock_guard<std::mutex> lock(m_statsMu);
            m_stats.lost++;
        }
    }
    closeDevice(d);
    if (d.enumerator && m_notifier) {
        d.enumerator->UnregisterEndpointNotificationCallback(static_cast<IMMNotificationClient*>(m_notifier));
        static_cast<IMMNotificationClient*>(m_notifier)->Release();
        m_notifier = nullptr;
    }
    release(d.enumerator);
    if (d.event) CloseHandle(d.event);
    if (task && avrt) {
        using RevertFn = BOOL(WINAPI*)(HANDLE);
        if (auto revert = reinterpret_cast<RevertFn>(GetProcAddress(avrt, "AvRevertMmThreadCharacteristics"))) revert(task);
    }
    if (avrt) FreeLibrary(avrt);
    if (SUCCEEDED(com)) CoUninitialize();
}

} // namespace oalsoft
} // namespace tmshaders
