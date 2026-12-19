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

#include "xgwindow/xgwindow.h"

#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <vector>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace xgwindow {
namespace {

HWND H(void* hwnd) { return static_cast<HWND>(hwnd); }

bool Valid(void* hwnd) { return hwnd != nullptr && IsWindow(H(hwnd)) != FALSE; }

struct MonitorEntry {
    HMONITOR handle = nullptr;
    RECT work{};
};

BOOL CALLBACK EnumProc(HMONITOR mon, HDC, LPRECT, LPARAM param) {
    auto* list = reinterpret_cast<std::vector<MonitorEntry>*>(param);
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    if (GetMonitorInfoW(mon, &mi)) list->push_back({mon, mi.rcWork});
    return TRUE;
}

RECT MonitorWorkArea(HWND hwnd, int monitorIndex) {
    if (monitorIndex < 0) {
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        if (mon && GetMonitorInfoW(mon, &mi)) return mi.rcWork;
    } else {
        std::vector<MonitorEntry> list;
        EnumDisplayMonitors(nullptr, nullptr, EnumProc, reinterpret_cast<LPARAM>(&list));
        if (monitorIndex >= 0 && static_cast<size_t>(monitorIndex) < list.size()) {
            return list[static_cast<size_t>(monitorIndex)].work;
        }
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (primary && GetMonitorInfoW(primary, &mi)) return mi.rcWork;
    return RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

} // namespace

bool SetTopMost(void* hwnd, bool on) {
    if (!Valid(hwnd)) return false;
    return SetWindowPos(H(hwnd), on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) != FALSE;
}

bool IsTopMost(void* hwnd) {
    if (!Valid(hwnd)) return false;
    return (GetWindowLongPtrW(H(hwnd), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
}

bool SetBorderless(void* hwnd, bool on) {
    if (!Valid(hwnd)) return false;
    HWND h = H(hwnd);
    LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
    if (on) {
        style &= ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW);
        style |= WS_POPUP;
    } else {
        style &= ~static_cast<LONG_PTR>(WS_POPUP);
        style |= WS_OVERLAPPEDWINDOW;
    }
    SetWindowLongPtrW(h, GWL_STYLE, style);
    return SetWindowPos(h, nullptr, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED) !=
           FALSE;
}

bool IsBorderless(void* hwnd) {
    if (!Valid(hwnd)) return false;
    const LONG_PTR style = GetWindowLongPtrW(H(hwnd), GWL_STYLE);
    return (style & WS_POPUP) != 0 && (style & WS_CAPTION) == 0;
}

bool SetRoundedCorners(void* hwnd, CornerPreference pref) {
    if (!Valid(hwnd)) return false;
    const int value = static_cast<int>(pref);
    return SUCCEEDED(DwmSetWindowAttribute(H(hwnd), DWMWA_WINDOW_CORNER_PREFERENCE, &value,
                                           sizeof value));
}

bool SetDarkTitleBar(void* hwnd, bool dark) {
    if (!Valid(hwnd)) return false;
    const BOOL value = dark ? TRUE : FALSE;
    HRESULT hr = DwmSetWindowAttribute(H(hwnd), DWMWA_USE_IMMERSIVE_DARK_MODE, &value,
                                       sizeof value);
    if (FAILED(hr)) {
        // Win10 1809~1903 用的是 19
        hr = DwmSetWindowAttribute(H(hwnd), 19, &value, sizeof value);
    }
    return SUCCEEDED(hr);
}

bool SetExcludedFromCapture(void* hwnd, bool excluded) {
    if (!Valid(hwnd)) return false;
    return SetWindowDisplayAffinity(H(hwnd), excluded ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE) != FALSE;
}

bool SetLayeredAlpha(void* hwnd, uint8_t alpha) {
    if (!Valid(hwnd)) return false;
    HWND h = H(hwnd);
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if ((ex & WS_EX_LAYERED) == 0) {
        SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    }
    return SetLayeredWindowAttributes(h, 0, alpha, LWA_ALPHA) != FALSE;
}

bool GetBounds(void* hwnd, Rect& out) {
    if (!Valid(hwnd)) return false;
    RECT rc{};
    if (!GetWindowRect(H(hwnd), &rc)) return false;
    out = Rect{rc.left, rc.top, rc.right, rc.bottom};
    return true;
}

bool SetBounds(void* hwnd, const Rect& bounds) {
    if (!Valid(hwnd)) return false;
    return SetWindowPos(H(hwnd), nullptr, bounds.left, bounds.top, bounds.Width(), bounds.Height(),
                        SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

bool CenterOnMonitor(void* hwnd, int monitorIndex) {
    if (!Valid(hwnd)) return false;
    HWND h = H(hwnd);
    RECT wrc{};
    if (!GetWindowRect(h, &wrc)) return false;
    const RECT work = MonitorWorkArea(h, monitorIndex);
    const int w = wrc.right - wrc.left;
    const int hgt = wrc.bottom - wrc.top;
    const int x = work.left + ((work.right - work.left) - w) / 2;
    const int y = work.top + ((work.bottom - work.top) - hgt) / 2;
    return SetWindowPos(h, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

bool MoveToMonitor(void* hwnd, int monitorIndex, bool center) {
    if (!Valid(hwnd)) return false;
    if (center || monitorIndex < 0) return CenterOnMonitor(hwnd, monitorIndex);
    HWND h = H(hwnd);
    const RECT work = MonitorWorkArea(h, monitorIndex);
    return SetWindowPos(h, nullptr, work.left, work.top, 0, 0,
                        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

namespace {

using SetThreadDpiCtxFn = HANDLE(WINAPI*)(HANDLE);
using GetThreadDpiCtxFn = HANDLE(WINAPI*)();
using GetAwarenessFn = int(WINAPI*)(HANDLE);
using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
using GetDpiForSystemFn = UINT(WINAPI*)();

HANDLE ToContext(DpiAwareness awareness) {
    switch (awareness) {
    case DpiAwareness::Unaware:
        return reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-1));
    case DpiAwareness::SystemAware:
        return reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-2));
    case DpiAwareness::PerMonitor:
        return reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-3));
    case DpiAwareness::PerMonitorV2:
        return reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-4));
    }
    return nullptr;
}

} // namespace

bool SetThreadDpiAwareness(DpiAwareness awareness) {
    HMODULE user = GetModuleHandleW(L"user32.dll");
    if (!user) return false;
    auto fn = reinterpret_cast<SetThreadDpiCtxFn>(
        reinterpret_cast<void*>(GetProcAddress(user, "SetThreadDpiAwarenessContext")));
    HANDLE ctx = ToContext(awareness);
    if (!fn || !ctx) return false;
    return fn(ctx) != nullptr;
}

DpiAwareness GetThreadDpiAwareness() {
    HMODULE user = GetModuleHandleW(L"user32.dll");
    if (!user) return DpiAwareness::Unaware;
    auto getCtx = reinterpret_cast<GetThreadDpiCtxFn>(
        reinterpret_cast<void*>(GetProcAddress(user, "GetThreadDpiAwarenessContext")));
    auto getAwareness = reinterpret_cast<GetAwarenessFn>(
        reinterpret_cast<void*>(GetProcAddress(user, "GetAwarenessFromDpiAwarenessContext")));
    if (!getCtx || !getAwareness) return DpiAwareness::Unaware;
    HANDLE ctx = getCtx();
    if (!ctx) return DpiAwareness::Unaware;
    if (ctx == ToContext(DpiAwareness::PerMonitorV2)) return DpiAwareness::PerMonitorV2;
    const int value = getAwareness(ctx);
    if (value == 2) return DpiAwareness::PerMonitor;
    if (value == 1) return DpiAwareness::SystemAware;
    return DpiAwareness::Unaware;
}

uint32_t GetWindowDpi(void* hwnd) {
    if (!Valid(hwnd)) return 0;
    HMODULE user = GetModuleHandleW(L"user32.dll");
    if (user) {
        auto fn = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user, "GetDpiForWindow")));
        if (fn) {
            const UINT dpi = fn(H(hwnd));
            if (dpi != 0) return dpi;
        }
        auto sys = reinterpret_cast<GetDpiForSystemFn>(
            reinterpret_cast<void*>(GetProcAddress(user, "GetDpiForSystem")));
        if (sys) {
            const UINT dpi = sys();
            if (dpi != 0) return dpi;
        }
    }
    HDC dc = GetDC(nullptr);
    const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    return static_cast<uint32_t>(dpi > 0 ? dpi : 96);
}

bool SetClickThrough(void* hwnd, bool on) {
    if (!Valid(hwnd)) return false;
    HWND h = H(hwnd);
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (on) {
        ex |= WS_EX_LAYERED | WS_EX_TRANSPARENT;
    } else {
        ex &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    }
    SetWindowLongPtrW(h, GWL_EXSTYLE, ex);
    return SetWindowPos(h, nullptr, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                            SWP_FRAMECHANGED) != FALSE;
}

bool IsClickThrough(void* hwnd) {
    if (!Valid(hwnd)) return false;
    return (GetWindowLongPtrW(H(hwnd), GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0;
}

bool SetDropShadow(void* hwnd, bool on) {
    if (!Valid(hwnd)) return false;
    HWND h = H(hwnd);
    LONG_PTR cls = GetClassLongPtrW(h, GCL_STYLE);
    if (on) {
        cls |= CS_DROPSHADOW;
    } else {
        cls &= ~static_cast<LONG_PTR>(CS_DROPSHADOW);
    }
    SetClassLongPtrW(h, GCL_STYLE, cls);
    return SetWindowPos(h, nullptr, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                            SWP_FRAMECHANGED) != FALSE;
}

bool FadeWindow(void* hwnd, uint8_t fromAlpha, uint8_t toAlpha, uint32_t durationMs) {
    if (!Valid(hwnd)) return false;
    if (!SetLayeredAlpha(hwnd, fromAlpha)) return false;
    if (durationMs == 0 || fromAlpha == toAlpha) return SetLayeredAlpha(hwnd, toAlpha);
    const int steps = std::max(1, static_cast<int>(durationMs / 15));
    const int from = fromAlpha;
    const int to = toAlpha;
    bool ok = true;
    for (int i = 1; i <= steps; ++i) {
        Sleep(std::max<uint32_t>(1, durationMs / static_cast<uint32_t>(steps)));
        const int a = from + (to - from) * i / steps;
        ok = SetLayeredAlpha(hwnd, static_cast<uint8_t>(a)) && ok;
    }
    return ok && SetLayeredAlpha(hwnd, toAlpha);
}

bool SnapToEdge(void* hwnd, Edge edge, bool halfScreen, uint32_t margin) {
    if (!Valid(hwnd)) return false;
    HWND h = H(hwnd);
    RECT wrc{};
    if (!GetWindowRect(h, &wrc)) return false;
    const RECT work = MonitorWorkArea(h, -1);
    int w = wrc.right - wrc.left;
    int hgt = wrc.bottom - wrc.top;
    const int m = static_cast<int>(margin);
    int x = wrc.left;
    int y = wrc.top;

    if (halfScreen) {
        if (edge == Edge::Left || edge == Edge::Right) {
            w = (work.right - work.left) / 2;
            hgt = work.bottom - work.top;
            y = work.top;
            x = (edge == Edge::Left) ? work.left + m : work.right - m - w;
        } else {
            w = work.right - work.left;
            hgt = (work.bottom - work.top) / 2;
            x = work.left;
            y = (edge == Edge::Top) ? work.top + m : work.bottom - m - hgt;
        }
    } else {
        switch (edge) {
        case Edge::Left:
            x = static_cast<int>(work.left) + m;
            y = std::clamp<int>(y, static_cast<int>(work.top), static_cast<int>(work.bottom) - hgt);
            break;
        case Edge::Right:
            x = static_cast<int>(work.right) - m - w;
            y = std::clamp<int>(y, static_cast<int>(work.top), static_cast<int>(work.bottom) - hgt);
            break;
        case Edge::Top:
            y = static_cast<int>(work.top) + m;
            x = std::clamp<int>(x, static_cast<int>(work.left), static_cast<int>(work.right) - w);
            break;
        case Edge::Bottom:
            y = static_cast<int>(work.bottom) - m - hgt;
            x = std::clamp<int>(x, static_cast<int>(work.left), static_cast<int>(work.right) - w);
            break;
        }
    }
    return SetWindowPos(h, nullptr, x, y, w, hgt,
                        SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

} // namespace xgwindow