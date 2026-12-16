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

// XGHOTKEY —— 全局热键（Windows / C++17 / 静态库）
//
// 基于 RegisterHotKey 的轻封装：后台线程消息循环收 WM_HOTKEY，支持冲突检测、
// 文本解析/格式化，回调在热键线程上执行（要更新 UI 请自己切回 UI 线程）。

namespace xghotkey {

// 修饰键位掩码与 Win32 MOD_* 一致，可直接传给 RegisterHotKey。
constexpr uint32_t kModAlt = 0x0001;
constexpr uint32_t kModCtrl = 0x0002;
constexpr uint32_t kModShift = 0x0004;
constexpr uint32_t kModWin = 0x0008;
constexpr uint32_t kModNoRepeat = 0x4000;

struct Hotkey {
    uint32_t modifiers = 0;  // kMod* 组合
    uint32_t vk = 0;         // 虚拟键码（VK_*）
};

// 解析形如 "Ctrl+Alt+K"、"win+shift+s"、"F12"、"Ctrl+Alt+NoRepeat+Space" 的文本。
bool ParseHotkey(const std::wstring& text, Hotkey& out, std::string* err = nullptr);

// 输出形如 "Ctrl+Alt+K"（修饰键顺序 Ctrl、Alt、Shift、Win；NoRepeat 放最后）。
std::wstring FormatHotkey(const Hotkey& hk);

// 全局探测这个组合是否已经被别的程序注册；可用于设置页冲突提示。
// 可用返回 true；被占用返回 false，err 带 "already registered (1409)"。
bool IsHotkeyAvailable(const Hotkey& hk, std::string* err = nullptr);

class HotkeyManager {
public:
    // 回调签名：(注册返回的 id, 热键)；在热键线程上执行。
    using Callback = std::function<void(int id, const Hotkey& hk)>;

    HotkeyManager() noexcept;
    ~HotkeyManager();

    HotkeyManager(const HotkeyManager&) = delete;
    HotkeyManager& operator=(const HotkeyManager&) = delete;
    HotkeyManager(HotkeyManager&&) = delete;
    HotkeyManager& operator=(HotkeyManager&&) = delete;

    // 起后台消息循环线程；重复 Start 会先 Stop。失败时 err 带原因。
    bool Start(std::string* err = nullptr);
    void Stop();
    bool Running() const;

    // 注册一个全局热键，返回 >0 的 id；失败返回 0，err 带系统错误码（被占用为 1409）。
    // 必须在 Start() 之后调用。
    int Register(const Hotkey& hk, Callback cb, std::string* err = nullptr);

    // 注销指定 id / 全部注销。
    bool Unregister(int id);
    void UnregisterAll();

    bool IsRegistered(int id) const;
    std::vector<int> RegisteredIds() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace xghotkey