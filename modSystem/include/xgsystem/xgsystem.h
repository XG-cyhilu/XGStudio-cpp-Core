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

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// XGSYSTEM —— 系统集成薄层（Windows / C++17 / 静态库）
//
// 三块：
//   * 外观与显示/电池快照（只读）：深浅色、强调色、高对比度、透明效果、DPI、显示器、电池；
//     ThemeWatcher 用隐藏窗口收系统广播（切主题、锁屏/解锁、显示器/电源变化）；
//   * 剪贴板：文本 / RGBA 图片 / 文件列表，Clear，以及 ClipboardWatcher 变化通知；
//   * 电源：电源计划枚举与切换、锁屏/睡眠/休眠/注销/重启/关机、SetThreadExecutionState 防休眠。

namespace xgsystem {

// ============================================================================
// 外观与显示
// ============================================================================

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

struct DisplayMode {
    int32_t width = 0;
    int32_t height = 0;
    uint32_t refreshHz = 0;
    uint32_t bitsPerPixel = 32;
};

struct DisplayInfo {
    std::wstring device;        // \\.\DISPLAY1
    std::wstring friendlyName;  // 显示器友好名，可能为空
    int32_t x = 0;              // 桌面坐标
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;
    uint32_t refreshHz = 0;
    bool primary = false;
};

// 当前活动显示配置（QueryDisplayConfig 读取）。
bool ListDisplays(std::vector<DisplayInfo>& out, std::string* err = nullptr);
// 某个设备支持的分辨率/刷新率列表（EnumDisplaySettingsEx）。
bool ListDisplayModes(const std::wstring& device, std::vector<DisplayMode>& out,
                      std::string* err = nullptr);
// 立即切换某个设备的分辨率/刷新率（ChangeDisplaySettingsEx）；不写注册表。
bool SetDisplayMode(const std::wstring& device, const DisplayMode& mode,
                    std::string* err = nullptr);
// 把指定设备设为主显示器。
bool SetPrimaryDisplay(const std::wstring& device, std::string* err = nullptr);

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

// ============================================================================
// 剪贴板
// ============================================================================

struct ClipboardImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;  // width * height * 4，R8G8B8A8，顶朝下
};

// 以下函数都会在内部重试打开剪贴板（别的进程可能短暂占用），失败时 err 带原因。
bool SetClipboardText(const std::wstring& text, std::string* err = nullptr);
bool GetClipboardText(std::wstring& out, std::string* err = nullptr);

// 写 CF_DIBV5（32 位带 alpha）；读取兼容 24/32 位的 CF_DIB / CF_DIBV5。
bool SetClipboardImage(const ClipboardImage& image, std::string* err = nullptr);
bool GetClipboardImage(ClipboardImage& out, std::string* err = nullptr);

// CF_HDROP 文件列表。
bool SetClipboardFiles(const std::vector<std::wstring>& paths, std::string* err = nullptr);
bool GetClipboardFiles(std::vector<std::wstring>& out, std::string* err = nullptr);

bool ClearClipboard(std::string* err = nullptr);

// 剪贴板变化监听：隐藏顶层窗口 + AddClipboardFormatListener（WM_CLIPBOARDUPDATE），
// 100 ms 防抖后在监视线程上回调（不带锁，不要在里面长时间阻塞）。
class ClipboardWatcher {
public:
    ClipboardWatcher() noexcept;
    ~ClipboardWatcher();
    ClipboardWatcher(const ClipboardWatcher&) = delete;
    ClipboardWatcher& operator=(const ClipboardWatcher&) = delete;

    bool Start(std::function<void()> onChange);
    void Stop();
    bool Running() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ============================================================================
// 电源
// ============================================================================

struct PowerPlanInfo {
    std::wstring id;    // GUID 字符串，形如 {381b4222-f694-41f0-9685-ff5bb260df2e}
    std::wstring name;
    bool active = false;
};

// 枚举电源计划（PowerEnumerate）。失败时 err 带原因，out 清空。
bool ListPowerPlans(std::vector<PowerPlanInfo>& out, std::string* err = nullptr);
bool GetActivePowerPlan(PowerPlanInfo& out, std::string* err = nullptr);
// id 用 ListPowerPlans 返回的 GUID 字符串；切计划通常不需要管理员。
bool SetActivePowerPlan(const std::wstring& id, std::string* err = nullptr);

enum class PowerAction {
    Sleep,      // 睡眠
    Hibernate,  // 休眠（系统未启用休眠会失败）
    Lock,       // 锁屏（LockWorkStation）
    LogOff,     // 注销
    Restart,    // 重启
    Shutdown,   // 关机
};

// 锁屏/睡眠等需要交互或权限；函数只负责发起，失败时返回 false 并给出系统错误码。
// 注意：测试里不要真的调用 Restart/Shutdown/LogOff/Sleep。
bool ExecutePowerAction(PowerAction action, std::string* err = nullptr);

// 防休眠（SetThreadExecutionState，作用于当前线程）：
//   keepSystem  = 系统保持唤醒；keepDisplay = 屏幕保持点亮。
// 返回 false 表示系统调用失败。
bool SetKeepAwake(bool keepSystem, bool keepDisplay);
// 恢复系统默认息屏/睡眠策略。
bool AllowSleep();

} // namespace xgsystem