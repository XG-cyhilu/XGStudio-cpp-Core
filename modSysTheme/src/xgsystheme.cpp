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
#include <wtsapi32.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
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

namespace {

constexpr wchar_t kWindowClass[] = L"XGSysTheme.Watcher";
constexpr UINT_PTR kDebounceTimer = 1;
constexpr UINT kDebounceMs = 150;
constexpr UINT kStopMessage = WM_APP + 0x5E;
// WM_SETTINGCHANGE 是"只能同步发送"的系统消息，PostMessageW 会返回 ERROR_MESSAGE_SYNC_ONLY，
// 所以手动刷新走自己的窗口消息
constexpr UINT kRefreshMessage = WM_APP + 0x5F;

} // namespace

struct ThemeWatcher::Impl {
    std::thread thread;
    std::mutex mu;
    std::condition_variable cv;
    HWND hwnd = nullptr;
    DWORD tid = 0;
    bool ready = false;
    std::atomic<bool> running{false};
    std::function<void(const Snapshot&)> callback;

    ~Impl() { Stop(); }

    void Stop() {
        if (thread.joinable()) {
            HWND w = nullptr;
            {
                std::lock_guard<std::mutex> lk(mu);
                w = hwnd;
            }
            // 必须发到窗口上：线程消息（hwnd == NULL）不会被 DispatchMessage 交给窗口过程
            if (w) PostMessageW(w, kStopMessage, 0, 0);
            thread.join();
        }
        running = false;
    }

    void Notify() {
        if (!callback) return;
        callback(GetSnapshot());
    }

    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_SETTINGCHANGE: {
            // 只看"外观"这一类；别的设置变化跟本模块无关
            const auto* area = reinterpret_cast<const wchar_t*>(lp);
            if (!area || !*area || lstrcmpiW(area, L"ImmersiveColorSet") == 0) {
                SetTimer(hwnd, kDebounceTimer, kDebounceMs, nullptr);
            }
            return 0;
        }
        case kRefreshMessage:
        case WM_DWMCOLORIZATIONCOLORCHANGED:
        case WM_THEMECHANGED:
        case WM_SYSCOLORCHANGE:
        case WM_DISPLAYCHANGE:
        case WM_POWERBROADCAST: {
            if (msg == WM_POWERBROADCAST && wp != PBT_APMPOWERSTATUSCHANGE) return TRUE;
            SetTimer(hwnd, kDebounceTimer, kDebounceMs, nullptr);
            return 0;
        }
        case WM_WTSSESSION_CHANGE: {
            // 锁屏/解锁：锁屏期间用户可能换了主题，解锁回来重读一次
            if (wp == WTS_SESSION_LOCK || wp == WTS_SESSION_UNLOCK) {
                SetTimer(hwnd, kDebounceTimer, kDebounceMs, nullptr);
            }
            return 0;
        }
        case WM_TIMER: {
            if (wp == kDebounceTimer) {
                KillTimer(hwnd, kDebounceTimer);
                if (self) self->Notify();
            }
            return 0;
        }
        case kStopMessage: {
            WTSUnRegisterSessionNotification(hwnd);
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY: {
            if (self) self->hwnd = nullptr;
            PostQuitMessage(0);
            return 0;
        }
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
    }

    void Run() {
        HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = &Impl::Proc;
        wc.hInstance = instance;
        wc.lpszClassName = kWindowClass;
        RegisterClassExW(&wc);   // 重复注册（多个 watcher）会失败，忽略即可

        {
            std::lock_guard<std::mutex> lk(mu);
            tid = GetCurrentThreadId();
        }

        // 必须是不带 WS_VISIBLE 的顶层窗口：消息专用窗口（HWND_MESSAGE）收不到广播
        HWND hwnd = CreateWindowExW(0, kWindowClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                    instance, this);
        // 先置 running 再放开 ready，避免 Start 返回后立刻查 Running() 拿到 false
        running = true;
        {
            std::lock_guard<std::mutex> lk(mu);
            this->hwnd = hwnd;
            ready = true;
        }
        cv.notify_all();
        if (!hwnd) {
            running = false;
            return;
        }

        // 锁屏/解锁走 WTS 通知（WM_WTSSESSION_CHANGE）。注册失败不影响主题监听本身
        WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION);

        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        running = false;
    }
};

ThemeWatcher::ThemeWatcher() noexcept : impl_(new Impl()) {}
ThemeWatcher::~ThemeWatcher() { Stop(); }

bool ThemeWatcher::Start(std::function<void(const Snapshot&)> onChange) {
    Stop();
    impl_.reset(new Impl());
    if (!onChange) return false;

    impl_->callback = std::move(onChange);
    impl_->thread = std::thread([this] { impl_->Run(); });

    std::unique_lock<std::mutex> lk(impl_->mu);
    impl_->cv.wait_for(lk, std::chrono::seconds(3), [this] { return impl_->ready; });
    return impl_->hwnd != nullptr;
}

void ThemeWatcher::Stop() {
    if (!impl_) return;
    impl_->Stop();
    impl_.reset();
}

bool ThemeWatcher::Running() const { return impl_ && impl_->running.load(); }

void ThemeWatcher::RequestRefresh() {
    if (!impl_) return;
    HWND w = nullptr;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        w = impl_->hwnd;
    }
    if (w) PostMessageW(w, kRefreshMessage, 0, 0);
}

} // namespace xgsystheme
