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

#include "xgsystheme/xgsystheme.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace xgsystheme {
namespace {

const wchar_t* const kPersonalizeKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
const wchar_t* const kDwmKey = L"Software\\Microsoft\\Windows\\DWM";

bool ReadHkcuDword(const wchar_t* subKey, const wchar_t* name, DWORD* out) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = sizeof(DWORD);
    DWORD value = 0;
    const LONG rc = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&value),
                                     &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || type != REG_DWORD) return false;
    *out = value;
    return true;
}

Mode ModeFromDword(DWORD v) { return v ? Mode::Light : Mode::Dark; }

// 0xAABBGGRR -> Color
Color FromAbgr(DWORD v) {
    Color c;
    c.r = static_cast<uint8_t>(v & 0xFF);
    c.g = static_cast<uint8_t>((v >> 8) & 0xFF);
    c.b = static_cast<uint8_t>((v >> 16) & 0xFF);
    c.a = static_cast<uint8_t>((v >> 24) & 0xFF);
    return c;
}

// 0xAARRGGBB -> Color
Color FromArgb(DWORD v) {
    Color c;
    c.b = static_cast<uint8_t>(v & 0xFF);
    c.g = static_cast<uint8_t>((v >> 8) & 0xFF);
    c.r = static_cast<uint8_t>((v >> 16) & 0xFF);
    c.a = static_cast<uint8_t>((v >> 24) & 0xFF);
    return c;
}

// 新 API 全部动态取，老系统上不至于连不上
using PFN_SetProcessDpiAwarenessContext = BOOL(WINAPI*)(void*);
using PFN_GetDpiForSystem = UINT(WINAPI*)();
using PFN_GetDpiForWindow = UINT(WINAPI*)(HWND);
using PFN_GetDpiForMonitor = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);

PFN_GetDpiForSystem LoadGetDpiForSystem() {
    static PFN_GetDpiForSystem fn = [] {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        return user32 ? reinterpret_cast<PFN_GetDpiForSystem>(
                            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForSystem")))
                      : nullptr;
    }();
    return fn;
}

PFN_GetDpiForMonitor LoadGetDpiForMonitor() {
    static PFN_GetDpiForMonitor fn = [] {
        HMODULE shcore = LoadLibraryW(L"shcore.dll");
        return shcore ? reinterpret_cast<PFN_GetDpiForMonitor>(
                            reinterpret_cast<void*>(GetProcAddress(shcore, "GetDpiForMonitor")))
                      : nullptr;
    }();
    return fn;
}

BOOL CALLBACK MonitorProc(HMONITOR mon, HDC, LPRECT, LPARAM param) {
    auto* out = reinterpret_cast<std::vector<Monitor>*>(param);
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(mon, &info)) return TRUE;

    Monitor m;
    m.device = info.szDevice;
    m.bounds = {info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right,
                info.rcMonitor.bottom};
    m.work = {info.rcWork.left, info.rcWork.top, info.rcWork.right, info.rcWork.bottom};
    m.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;

    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof dd;
    if (EnumDisplayDevicesW(info.szDevice, 0, &dd, 0)) m.description = dd.DeviceString;

    UINT dpiX = 96;
    UINT dpiY = 96;
    PFN_GetDpiForMonitor getDpi = LoadGetDpiForMonitor();
    if (!getDpi || FAILED(getDpi(mon, 0 /* MDT_EFFECTIVE_DPI */, &dpiX, &dpiY))) dpiX = SystemDpi();
    m.dpi = dpiX ? dpiX : 96;
    m.scale = static_cast<double>(m.dpi) / 96.0;

    out->push_back(std::move(m));
    return TRUE;
}

} // namespace

Mode AppsMode() {
    DWORD v = 0;
    if (!ReadHkcuDword(kPersonalizeKey, L"AppsUseLightTheme", &v)) return Mode::Unknown;
    return ModeFromDword(v);
}

Mode SystemMode() {
    DWORD v = 0;
    if (!ReadHkcuDword(kPersonalizeKey, L"SystemUsesLightTheme", &v)) return Mode::Unknown;
    return ModeFromDword(v);
}

bool HighContrast() {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof hc;
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0)) return false;
    return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

bool TransparencyEnabled() {
    DWORD v = 0;
    if (!ReadHkcuDword(kPersonalizeKey, L"EnableTransparency", &v)) return false;
    return v != 0;
}

AccentColor GetAccentColor() {
    AccentColor out;
    DWORD v = 0;
    if (ReadHkcuDword(kDwmKey, L"AccentColor", &v)) {
        out.accent = FromAbgr(v);
        out.valid = true;
    }
    if (ReadHkcuDword(kDwmKey, L"ColorizationColor", &v)) out.colorization = FromArgb(v);
    return out;
}

uint32_t SystemDpi() {
    if (PFN_GetDpiForSystem fn = LoadGetDpiForSystem()) {
        const UINT dpi = fn();
        if (dpi) return dpi;
    }
    HDC dc = GetDC(nullptr);
    const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    return dpi > 0 ? static_cast<uint32_t>(dpi) : 96u;
}

double SystemScale() { return static_cast<double>(SystemDpi()) / 96.0; }

std::vector<Monitor> Monitors() {
    std::vector<Monitor> out;
    EnumDisplayMonitors(nullptr, nullptr, MonitorProc, reinterpret_cast<LPARAM>(&out));
    return out;
}

PowerStatus Battery() {
    PowerStatus out;
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return out;

    out.present = sps.BatteryFlag != 128 && sps.BatteryFlag != 255;
    out.acOnline = sps.ACLineStatus == 1;
    out.charging = (sps.BatteryFlag & 8) != 0 || sps.BatteryFlag == 9;
    out.percent = sps.BatteryLifePercent == 255 ? -1 : static_cast<int>(sps.BatteryLifePercent);
    out.secondsLeft = sps.BatteryLifeTime == static_cast<DWORD>(-1)
                          ? -1
                          : static_cast<int>(sps.BatteryLifeTime);
    return out;
}

Snapshot GetSnapshot() {
    Snapshot s;
    s.apps = AppsMode();
    s.system = SystemMode();
    s.highContrast = HighContrast();
    s.transparency = TransparencyEnabled();
    s.accent = GetAccentColor();
    s.systemDpi = SystemDpi();
    s.systemScale = static_cast<double>(s.systemDpi) / 96.0;
    s.monitors = Monitors();
    s.power = Battery();
    return s;
}

void EnablePerMonitorDpi() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) return;
    auto setCtx = reinterpret_cast<PFN_SetProcessDpiAwarenessContext>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (setCtx) {
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
        if (setCtx(reinterpret_cast<void*>(static_cast<intptr_t>(-4)))) return;
        if (setCtx(reinterpret_cast<void*>(static_cast<intptr_t>(-3)))) return;
    }
    using PFN_SetProcessDPIAware = BOOL(WINAPI*)();
    auto setAware = reinterpret_cast<PFN_SetProcessDPIAware>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDPIAware")));
    if (setAware) setAware();
}

double ScaleForWindow(void* hwnd) {
    if (hwnd) {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        auto fn = user32 ? reinterpret_cast<PFN_GetDpiForWindow>(
                               reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")))
                         : nullptr;
        if (fn) {
            const UINT dpi = fn(static_cast<HWND>(hwnd));
            if (dpi) return static_cast<double>(dpi) / 96.0;
        }
    }
    return SystemScale();
}

// ---------------- ThemeWatcher ----------------

struct ThemeWatcher::Impl {
    std::thread thread;
    HANDLE stopEvent = nullptr;
    std::atomic<bool> running{false};
    std::function<void()> callback;

    ~Impl() { Stop(); }

    void Stop() {
        if (stopEvent) SetEvent(stopEvent);
        if (thread.joinable()) thread.join();
        running = false;
    }

    void Run() {
        HKEY personalize = nullptr;
        HKEY dwm = nullptr;
        RegOpenKeyExW(HKEY_CURRENT_USER, kPersonalizeKey, 0, KEY_NOTIFY, &personalize);
        RegOpenKeyExW(HKEY_CURRENT_USER, kDwmKey, 0, KEY_NOTIFY, &dwm);

        HANDLE evPersonalize = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE evDwm = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE waits[3] = {stopEvent, evPersonalize, evDwm};

        while (running.load()) {
            DWORD count = 1;   // waits[0] 永远是停止事件
            if (personalize) {
                ResetEvent(evPersonalize);
                if (RegNotifyChangeKeyValue(personalize, FALSE, REG_NOTIFY_CHANGE_LAST_SET,
                                            evPersonalize, TRUE) != ERROR_SUCCESS) {
                    break;
                }
                waits[count++] = evPersonalize;
            }
            if (dwm) {
                ResetEvent(evDwm);
                if (RegNotifyChangeKeyValue(dwm, FALSE, REG_NOTIFY_CHANGE_LAST_SET, evDwm, TRUE) !=
                    ERROR_SUCCESS) {
                    break;
                }
                waits[count++] = evDwm;
            }

            const DWORD w = WaitForMultipleObjects(count, waits, FALSE, INFINITE);
            if (w == WAIT_OBJECT_0) break;   // stop
            if (w == WAIT_FAILED) break;

            // 主题切换会连着写好几个值，等一下再回调，避免一次变化回调多次
            Sleep(150);
            if (!running.load()) break;
            if (callback) callback();
        }

        if (evPersonalize) CloseHandle(evPersonalize);
        if (evDwm) CloseHandle(evDwm);
        if (personalize) RegCloseKey(personalize);
        if (dwm) RegCloseKey(dwm);
    }
};

ThemeWatcher::ThemeWatcher() noexcept : impl_(new Impl()) {}
ThemeWatcher::~ThemeWatcher() { Stop(); }

bool ThemeWatcher::Start(std::function<void()> onChange) {
    Stop();
    impl_.reset(new Impl());
    if (!onChange) return false;

    impl_->callback = std::move(onChange);
    impl_->stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!impl_->stopEvent) return false;

    impl_->running = true;
    impl_->thread = std::thread([this] { impl_->Run(); });
    return true;
}

void ThemeWatcher::Stop() {
    if (!impl_) return;
    impl_->Stop();
    impl_.reset();
}

bool ThemeWatcher::Running() const { return impl_ && impl_->running.load(); }

} // namespace xgsystheme
