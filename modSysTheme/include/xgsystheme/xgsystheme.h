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
#include <functional>
#include <memory>
#include <string>
#include <vector>

// XGSYSTHEME —— 系统外观与显示/电源状态：深色浅色、强调色、高对比度、透明效果、
// DPI 缩放、显示器枚举、电池。全部只读，不改系统设置。
//
// 深色/浅色读的是"个性化"里那两个开关：
//   应用模式  HKCU\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize\AppsUseLightTheme
//   系统模式  同上 \SystemUsesLightTheme（任务栏、开始菜单）
//
// 强调色读 HKCU\Software\Microsoft\Windows\DWM\AccentColor（ABGR）与 ColorizationColor，
// 两个都在 DWM 键下，改主题时会一起变。

namespace xgsystheme {

enum class Mode {
    Unknown = -1,
    Light = 0,
    Dark = 1,
};

struct Rect {
    int32_t left = 0;
    int32_t top = 0;
    int32_t right = 0;
    int32_t bottom = 0;

    int32_t Width() const { return right - left; }
    int32_t Height() const { return bottom - top; }
};

struct Color {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;
};

struct AccentColor {
    Color accent;        // 强调色（AccentColor，取不到时为全 0）
    Color colorization;  // DWM 的 ColorizationColor，带 alpha
    bool valid = false;  // accent 是否真的读到了
};

struct Monitor {
    std::wstring device;       // \\.\DISPLAY1
    std::wstring description;  // 显卡/显示器名，可能为空
    Rect bounds;               // 物理像素
    Rect work;                 // 去掉任务栏后的工作区
    bool primary = false;
    uint32_t dpi = 96;
    double scale = 1.0;
};

struct PowerStatus {
    bool present = false;   // 有没有电池
    bool acOnline = false;  // 是否插着电
    bool charging = false;
    int percent = -1;       // 0..100，-1 表示未知
    int secondsLeft = -1;   // 剩余秒数，-1 表示未知/正在充电
};

// 一次性快照：给日志、诊断面板用，避免逐个调用时状态对不上。
struct Snapshot {
    Mode apps = Mode::Unknown;
    Mode system = Mode::Unknown;
    bool highContrast = false;
    bool transparency = false;
    AccentColor accent;
    uint32_t systemDpi = 96;
    double systemScale = 1.0;
    std::vector<Monitor> monitors;
    PowerStatus power;
};

Mode AppsMode();
Mode SystemMode();
bool HighContrast();
bool TransparencyEnabled();
AccentColor GetAccentColor();

// 系统 DPI（96 = 100%），以及对应缩放系数。
uint32_t SystemDpi();
double SystemScale();

std::vector<Monitor> Monitors();
PowerStatus Battery();
Snapshot GetSnapshot();

// 建窗口之前调用：优先 PER_MONITOR_AWARE_V2，失败退回 SetProcessDPIAware。
// 已经设置过（清单里声明了）就什么都不做。
void EnablePerMonitorDpi();

// 某个窗口所在显示器的缩放；hwnd 为空时退回系统缩放。
double ScaleForWindow(void* hwnd);

// 盯系统外观变化的监视线程。
//
// 注册表里的 AppsUseLightTheme 不会主动通知任何人，靠轮询既费电又慢半拍；这里建一个
// 不显示的顶层窗口收系统广播：
//   WM_SETTINGCHANGE (ImmersiveColorSet)   深浅色、透明效果、强调色
//   WM_DWMCOLORIZATIONCOLORCHANGED         DWM 着色色
//   WM_DISPLAYCHANGE / WM_POWERBROADCAST   分辨率、显示器插拔、电源状态
//   WM_THEMECHANGED / WM_SYSCOLORCHANGE    主题包、系统颜色
//   WM_WTSSESSION_CHANGE (LOCK / UNLOCK)   锁屏 / 解锁（锁屏期间可能换过主题）
// 收到后等 150 ms 合并，重新取一份 Snapshot，在监视线程上回调。
//
// 回调里拿到的是新快照，不要在里面直接摸窗口；跨线程要切到 UI 线程的话，把快照塞进
// 自己的队列（例如 XGTHREAD 的 MainQueue），别依赖回调线程。
class ThemeWatcher {
public:
    ThemeWatcher() noexcept;
    ~ThemeWatcher();
    ThemeWatcher(const ThemeWatcher&) = delete;
    ThemeWatcher& operator=(const ThemeWatcher&) = delete;

    // onChange 在监视线程上执行；返回 false 表示窗口没建起来。
    bool Start(std::function<void(const Snapshot&)> onChange);
    void Stop();
    bool Running() const;

    // 手动催一次：立刻重新取快照并回调（比如自己在别处改完主题）。
    void RequestRefresh();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace xgsystheme
