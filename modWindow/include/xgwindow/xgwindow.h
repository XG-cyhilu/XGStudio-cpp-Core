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

#pragma once

#include <cstdint>
#include <string>

// XGWINDOW —— 窗口管理辅助（Windows / C++17 / 静态库）
//
// 置顶、无边框、DWM 圆角/深色标题栏、捕获排除、分层透明度、多显示器居中。
// 所有 hwnd 参数用 void*，不把 <windows.h> 带进公开头。

namespace xgwindow {

struct Rect {
    int32_t left = 0;
    int32_t top = 0;
    int32_t right = 0;
    int32_t bottom = 0;

    int32_t Width() const { return right - left; }
    int32_t Height() const { return bottom - top; }
};

enum class CornerPreference {
    Default = 0,     // 系统默认（Win11 圆角）
    DoNotRound = 1,  // 直角
    Round = 2,       // 圆角
    RoundSmall = 3,  // 小圆角
};

// 置顶 / 取消置顶（SetWindowPos + SWP_NOACTIVATE）。
bool SetTopMost(void* hwnd, bool on);
bool IsTopMost(void* hwnd);

// 无边框：去掉标题栏/边框改成 WS_POPUP，恢复时换回 WS_OVERLAPPEDWINDOW。
bool SetBorderless(void* hwnd, bool on);
bool IsBorderless(void* hwnd);

// DWM 圆角偏好（Windows 11；老系统返回 false）。
bool SetRoundedCorners(void* hwnd, CornerPreference pref);

// 深色标题栏（DWMWA_USE_IMMERSIVE_DARK_MODE，Win10 1809+ / Win11；老系统返回 false）。
bool SetDarkTitleBar(void* hwnd, bool dark);

// 捕获排除：WDA_EXCLUDEFROMCAPTURE（Win10 2004+），屏幕捕获/录屏里看不到该窗口。
bool SetExcludedFromCapture(void* hwnd, bool excluded);

// 分层窗口整体透明度（0=全透明，255=不透明）。
bool SetLayeredAlpha(void* hwnd, uint8_t alpha);

// 窗口在屏幕坐标里的矩形。
bool GetBounds(void* hwnd, Rect& out);
bool SetBounds(void* hwnd, const Rect& bounds);

// 把窗口居中到指定显示器（按工作区）：monitorIndex = -1 表示当前所在显示器；
// 越界索引退回主显示器。
bool CenterOnMonitor(void* hwnd, int monitorIndex = -1);

// 把窗口连同尺寸平移到指定显示器工作区中心；同 CenterOnMonitor，语义更明确。
bool MoveToMonitor(void* hwnd, int monitorIndex, bool center = true);

} // namespace xgwindow