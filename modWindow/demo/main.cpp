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

// 创建一个不显示的窗口，依次试一遍窗口辅助接口。

#include <xgwindow/xgwindow.h>

#include <windows.h>
#include <cstdio>

namespace {

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int wmain() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = &Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"XGWindow.Demo";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"demo", WS_OVERLAPPEDWINDOW, 0, 0, 400, 300,
                                nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        std::printf("create window failed (%lu)\n", GetLastError());
        return 1;
    }

    xgwindow::SetBorderless(hwnd, true);
    xgwindow::SetTopMost(hwnd, true);
    const bool rounded = xgwindow::SetRoundedCorners(hwnd, xgwindow::CornerPreference::Round);
    const bool dark = xgwindow::SetDarkTitleBar(hwnd, true);
    const bool excluded = xgwindow::SetExcludedFromCapture(hwnd, true);
    xgwindow::SetLayeredAlpha(hwnd, 230);
    xgwindow::MoveToMonitor(hwnd, 0, true);
    const uint32_t dpi = xgwindow::GetWindowDpi(hwnd);
    xgwindow::SetClickThrough(hwnd, true);
    const bool clickThrough = xgwindow::IsClickThrough(hwnd);
    xgwindow::SetClickThrough(hwnd, false);
    const bool shadow = xgwindow::SetDropShadow(hwnd, true);
    xgwindow::FadeWindow(hwnd, 255, 200, 20);
    const bool snapped = xgwindow::SnapToEdge(hwnd, xgwindow::Edge::Left, false, 0);

    xgwindow::Rect rc{};
    xgwindow::GetBounds(hwnd, rc);
    std::printf("borderless=%d topmost=%d rounded=%d dark=%d excluded=%d bounds=%d,%d %dx%d\n",
                xgwindow::IsBorderless(hwnd) ? 1 : 0, xgwindow::IsTopMost(hwnd) ? 1 : 0,
                rounded ? 1 : 0, dark ? 1 : 0, excluded ? 1 : 0, rc.left, rc.top, rc.Width(),
                rc.Height());
    std::printf("dpi=%u clickThrough=%d shadow=%d snapped=%d\n", dpi, clickThrough ? 1 : 0,
                shadow ? 1 : 0, snapped ? 1 : 0);
    DestroyWindow(hwnd);
    return 0;
}