// Copyright 2026 XGstudio
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// SPDX-License-Identifier: Apache-2.0

#include "xgmedia/xgmedia.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

#include <objbase.h>
#include <string>
#include <vector>

namespace xgmedia {
namespace {

// 自己声明 GUID，避免 MinGW/MSVC 对 __uuidof 和导入库的差异
const CLSID kClsidMMDeviceEnumerator = {
    0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
const IID kIidIMMDeviceEnumerator = {
    0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
const IID kIidIAudioEndpointVolume = {
    0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};
const IID kIidIPropertyStore = {
    0x886D8EEB, 0x8CF2, 0x4446, {0x8D, 0x02, 0xCD, 0xBA, 0x1D, 0xBD, 0xCF, 0x99}};
const PROPERTYKEY kPkeyDeviceFriendlyName = {
    {0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};

struct ComInit {
    bool ok = false;
    ComInit() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ok = SUCCEEDED(hr);
    }
    ~ComInit() {
        if (ok) CoUninitialize();
    }
};

template <typename T>
void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

std::string HrError(const char* what, HRESULT hr) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "0x%08X", static_cast<unsigned>(hr));
    return std::string(what) + " (" + buf + ")";
}

std::wstring DeviceId(IMMDevice* dev) {
    LPWSTR id = nullptr;
    std::wstring out;
    if (dev && SUCCEEDED(dev->GetId(&id)) && id) {
        out = id;
        CoTaskMemFree(id);
    }
    return out;
}

std::wstring DeviceName(IMMDevice* dev) {
    IPropertyStore* store = nullptr;
    std::wstring out;
    if (dev && SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(store->GetValue(kPkeyDeviceFriendlyName, &pv)) && pv.vt == VT_LPWSTR &&
            pv.pwszVal) {
            out = pv.pwszVal;
        }
        PropVariantClear(&pv);
        store->Release();
    }
    return out;
}

HRESULT OpenEnumerator(IMMDeviceEnumerator** out) {
    return CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL, kIidIMMDeviceEnumerator,
                            reinterpret_cast<void**>(out));
}

// 读取设备当前静音/音量（用于枚举时带出状态；失败保持默认值）
void FillVolume(IMMDevice* dev, AudioDevice& info) {
    IAudioEndpointVolume* vol = nullptr;
    if (SUCCEEDED(dev->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(&vol))) &&
        vol) {
        BOOL mute = FALSE;
        float level = 0.0f;
        if (SUCCEEDED(vol->GetMute(&mute))) info.muted = mute != FALSE;
        if (SUCCEEDED(vol->GetMasterVolumeLevelScalar(&level))) info.volume = level;
        vol->Release();
    }
}

bool OpenDevice(const std::wstring& deviceId, IMMDeviceEnumerator* en, IMMDevice** out,
                std::string* err) {
    HRESULT hr = S_OK;
    if (deviceId.empty()) {
        hr = en->GetDefaultAudioEndpoint(eRender, eConsole, out);
        if (FAILED(hr)) {
            if (err) *err = HrError("no default render device", hr);
            return false;
        }
    } else {
        hr = en->GetDevice(deviceId.c_str(), out);
        if (FAILED(hr)) {
            if (err) *err = HrError("open audio device failed", hr);
            return false;
        }
    }
    if (!*out) {
        if (err) *err = "audio device unavailable";
        return false;
    }
    return true;
}

bool OpenEndpointVolume(const std::wstring& deviceId, IAudioEndpointVolume** out,
                        std::string* err) {
    ComInit com;
    IMMDeviceEnumerator* en = nullptr;
    HRESULT hr = OpenEnumerator(&en);
    if (FAILED(hr) || !en) {
        if (err) *err = HrError("create audio device enumerator failed", hr);
        return false;
    }
    IMMDevice* dev = nullptr;
    if (!OpenDevice(deviceId, en, &dev, err)) {
        en->Release();
        return false;
    }
    hr = dev->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr,
                       reinterpret_cast<void**>(out));
    dev->Release();
    en->Release();
    if (FAILED(hr) || !*out) {
        if (err) *err = HrError("open endpoint volume failed", hr);
        return false;
    }
    return true;
}

} // namespace

bool ListAudioDevices(std::vector<AudioDevice>& out, std::string* err) {
    out.clear();
    if (err) err->clear();
    ComInit com;
    IMMDeviceEnumerator* en = nullptr;
    HRESULT hr = OpenEnumerator(&en);
    if (FAILED(hr) || !en) {
        if (err) *err = HrError("create audio device enumerator failed", hr);
        return false;
    }

    std::wstring defaultId;
    IMMDevice* def = nullptr;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &def)) && def) {
        defaultId = DeviceId(def);
        def->Release();
    }

    IMMDeviceCollection* col = nullptr;
    hr = en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col);
    if (FAILED(hr) || !col) {
        en->Release();
        if (err) *err = HrError("enumerate audio devices failed", hr);
        return false;
    }
    UINT count = 0;
    col->GetCount(&count);
    std::vector<AudioDevice> devices;
    devices.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        IMMDevice* dev = nullptr;
        if (FAILED(col->Item(i, &dev)) || !dev) continue;
        AudioDevice d;
        d.id = DeviceId(dev);
        d.name = DeviceName(dev);
        if (d.name.empty()) d.name = d.id;
        d.isDefault = !defaultId.empty() && d.id == defaultId;
        FillVolume(dev, d);
        dev->Release();
        devices.push_back(std::move(d));
    }
    col->Release();
    en->Release();

    // 默认设备排前面，其余保持系统枚举顺序
    for (auto it = devices.begin(); it != devices.end(); ++it) {
        if (it->isDefault) {
            if (it != devices.begin()) {
                AudioDevice d = std::move(*it);
                devices.erase(it);
                devices.insert(devices.begin(), std::move(d));
            }
            break;
        }
    }
    out = std::move(devices);
    return true;
}

bool GetDefaultAudioDevice(AudioDevice& out, std::string* err) {
    out = AudioDevice{};
    std::vector<AudioDevice> list;
    if (!ListAudioDevices(list, err)) return false;
    for (const auto& d : list) {
        if (d.isDefault) {
            out = d;
            return true;
        }
    }
    if (err) *err = "no default render device";
    return false;
}

bool GetAudioVolume(const std::wstring& deviceId, float& level, bool* muted, std::string* err) {
    level = 0.0f;
    if (muted) *muted = false;
    if (err) err->clear();
    IAudioEndpointVolume* vol = nullptr;
    if (!OpenEndpointVolume(deviceId, &vol, err)) return false;
    float v = 0.0f;
    BOOL mute = FALSE;
    HRESULT hr = vol->GetMasterVolumeLevelScalar(&v);
    if (SUCCEEDED(hr)) hr = vol->GetMute(&mute);
    vol->Release();
    if (FAILED(hr)) {
        if (err) *err = HrError("get audio volume failed", hr);
        return false;
    }
    level = v;
    if (muted) *muted = mute != FALSE;
    return true;
}

bool SetAudioVolume(const std::wstring& deviceId, float level, std::string* err) {
    if (err) err->clear();
    if (level < 0.0f) level = 0.0f;
    if (level > 1.0f) level = 1.0f;
    IAudioEndpointVolume* vol = nullptr;
    if (!OpenEndpointVolume(deviceId, &vol, err)) return false;
    const HRESULT hr = vol->SetMasterVolumeLevelScalar(level, nullptr);
    vol->Release();
    if (FAILED(hr)) {
        if (err) *err = HrError("set audio volume failed", hr);
        return false;
    }
    return true;
}

bool SetAudioMuted(const std::wstring& deviceId, bool muted, std::string* err) {
    if (err) err->clear();
    IAudioEndpointVolume* vol = nullptr;
    if (!OpenEndpointVolume(deviceId, &vol, err)) return false;
    const HRESULT hr = vol->SetMute(muted ? TRUE : FALSE, nullptr);
    vol->Release();
    if (FAILED(hr)) {
        if (err) *err = HrError("set audio mute failed", hr);
        return false;
    }
    return true;
}

} // namespace xgmedia