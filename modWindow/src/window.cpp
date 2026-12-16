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

} // namespace xgwindow