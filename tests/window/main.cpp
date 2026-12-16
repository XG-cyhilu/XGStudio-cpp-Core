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

// 用不显示的窗口验证窗口辅助接口，不弹任何可见窗口。

#include <xgwindow/xgwindow.h>

#include "../test_util.h"

#include <windows.h>

namespace {

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int main() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = &Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"XGT.WindowTest";
    XGT_CHECK(RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"xgt", WS_OVERLAPPEDWINDOW, 0, 0, 320, 200,
                                nullptr, nullptr, wc.hInstance, nullptr);
    XGT_CHECK(hwnd != nullptr);

    // 无效句柄统一返回 false
    xgwindow::Rect r{};
    XGT_CHECK(!xgwindow::SetTopMost(nullptr, true));
    XGT_CHECK(!xgwindow::IsTopMost(nullptr));
    XGT_CHECK(!xgwindow::SetBorderless(nullptr, true));
    XGT_CHECK(!xgwindow::IsBorderless(nullptr));
    XGT_CHECK(!xgwindow::GetBounds(nullptr, r));
    XGT_CHECK(!xgwindow::SetRoundedCorners(nullptr, xgwindow::CornerPreference::Round));
    XGT_CHECK(!xgwindow::SetDarkTitleBar(nullptr, true));
    XGT_CHECK(!xgwindow::SetExcludedFromCapture(nullptr, true));
    XGT_CHECK(!xgwindow::SetLayeredAlpha(nullptr, 128));
    XGT_CHECK(!xgwindow::CenterOnMonitor(nullptr));
    XGT_CHECK(!xgwindow::MoveToMonitor(nullptr, 0, true));

    // 置顶：无交互桌面的会话里 SetWindowPos / 样式位都可能不落 WS_EX_TOPMOST，
    // 因此只断言调用成功以及 IsTopMost 不崩。
    XGT_CHECK(xgwindow::SetTopMost(hwnd, true));
    (void)xgwindow::IsTopMost(hwnd);
    XGT_CHECK(xgwindow::SetTopMost(hwnd, false));
    XGT_CHECK(!xgwindow::IsTopMost(hwnd));

    // 无边框
    XGT_CHECK(!xgwindow::IsBorderless(hwnd));
    XGT_CHECK(xgwindow::SetBorderless(hwnd, true));
    XGT_CHECK(xgwindow::IsBorderless(hwnd));
    XGT_CHECK(xgwindow::SetBorderless(hwnd, false));
    XGT_CHECK(!xgwindow::IsBorderless(hwnd));
    XGT_CHECK((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) != 0);

    // DWM 属性：无 DWM 的环境可能失败，只要求不崩、返回值合法
    const bool rounded = xgwindow::SetRoundedCorners(hwnd, xgwindow::CornerPreference::Round);
    const bool dark = xgwindow::SetDarkTitleBar(hwnd, true);
    const bool excluded = xgwindow::SetExcludedFromCapture(hwnd, true);
    (void)rounded;
    (void)dark;
    if (excluded) xgwindow::SetExcludedFromCapture(hwnd, false);

    // 分层透明度
    XGT_CHECK(xgwindow::SetLayeredAlpha(hwnd, 180));
    XGT_CHECK((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) != 0);

    // 矩形读写
    xgwindow::Rect set{10, 20, 330, 220};
    XGT_CHECK(xgwindow::SetBounds(hwnd, set));
    xgwindow::Rect got{};
    XGT_CHECK(xgwindow::GetBounds(hwnd, got));
    XGT_CHECK(got.left == 10 && got.top == 20);
    XGT_CHECK(got.Width() == 320 && got.Height() == 200);

    // 多显示器居中：至少保证尺寸不变、位置在合法范围内
    XGT_CHECK(xgwindow::CenterOnMonitor(hwnd, 0));
    XGT_CHECK(xgwindow::GetBounds(hwnd, got));
    XGT_CHECK(got.Width() == 320 && got.Height() == 200);
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    XGT_CHECK(got.left >= vx && got.top >= vy);
    XGT_CHECK(got.right <= vx + vw && got.bottom <= vy + vh);

    // 越界索引退回主显示器；-1 用当前显示器
    XGT_CHECK(xgwindow::MoveToMonitor(hwnd, 999, true));
    XGT_CHECK(xgwindow::CenterOnMonitor(hwnd, -1));
    XGT_CHECK(xgwindow::GetBounds(hwnd, got));
    XGT_CHECK(got.Width() == 320 && got.Height() == 200);

    DestroyWindow(hwnd);
    XGT_FINISH("window");
}