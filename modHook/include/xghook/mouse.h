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
#include <memory>
#include <string>
#include <vector>

// XGHOOK 的鼠标部分：和键盘同一套规则——只拦"单独按下"的键，组合键（Ctrl/Shift/Alt/Win + 鼠标键）放行。
//
//   MouseHook        低级钩子（WH_MOUSE_LL）。全系统生效，不需要 DLL；注入事件（SendInput /
//                    触摸板模拟）直接放行，不会拦到程序自己合成的点击。
//   MouseHookGlobal  高级钩子（WH_MOUSE）。需要 xghook_mouse.dll，由系统注入到各个 GUI 进程；
//                    只能覆盖同位数进程。
//
// 鼠标键不是修饰键，所以两者都不需要"延后 + 补发"：按下那一刻看有没有键盘修饰键，
// 有就放行，没有就吞掉这次按下和对应的抬起。

namespace xghook {

enum class MouseButton {
    Left = 0,
    Right = 1,
    Middle = 2,
    X1 = 3,
    X2 = 4,
};

class MouseHook {
public:
    MouseHook() noexcept;
    ~MouseHook();

    MouseHook(const MouseHook&) = delete;
    MouseHook& operator=(const MouseHook&) = delete;
    MouseHook(MouseHook&&) = delete;
    MouseHook& operator=(MouseHook&&) = delete;

    // 安装钩子并起消息循环线程。重复 Start 会先 Stop。
    bool Start(const std::vector<MouseButton>& buttons, std::string* err = nullptr);
    void Stop();
    bool Running() const;

    uint64_t Blocked() const;   // 吞掉的事件数（按下 + 抬起各算一次）

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class MouseHookGlobal {
public:
    MouseHookGlobal() noexcept;
    ~MouseHookGlobal();

    MouseHookGlobal(const MouseHookGlobal&) = delete;
    MouseHookGlobal& operator=(const MouseHookGlobal&) = delete;
    MouseHookGlobal(MouseHookGlobal&&) = delete;
    MouseHookGlobal& operator=(MouseHookGlobal&&) = delete;

    // dllPath：xghook_mouse.dll 的绝对路径，位数要和本进程一致。
    bool Start(const std::wstring& dllPath, const std::vector<MouseButton>& buttons,
               std::string* err = nullptr);
    void Stop();
    bool Running() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace xghook