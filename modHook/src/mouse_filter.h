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

// 鼠标钩子的判定核心：低级（WH_MOUSE_LL）与高级（WH_MOUSE + DLL）共用。
// 规则和键盘一致：只拦"单独按下"的鼠标键；按下的这一刻有 Ctrl/Alt/Shift/Win 按住，
// 就当成组合键放行。鼠标键本身不是修饰键，所以不需要"延后 + 补发"。
//
// 按下被吞掉之后，对应的抬起也要吞，不然系统会收到一个没有按下的抬起。

#include <cstddef>
#include <cstdint>

namespace xghook {
namespace detail {

constexpr int kMouseButtonCount = 5;

struct MouseDecision {
    bool swallow = false;
};

class MouseFilter {
public:
    MouseFilter();

    // 拦截名单（0..4，对应 MouseButton）。重复设置会整体替换。
    void SetBlocked(const int* buttons, size_t count);

    // combo：按下的这一刻有键盘修饰键按住（Ctrl/Alt/Shift/Win）
    MouseDecision OnDown(int button, bool combo);
    MouseDecision OnUp(int button);

    void Reset();

    // 消息 -> 按钮号；不是鼠标键消息返回 -1。
    // xbutton：WM_XBUTTONDOWN/UP 时带的是 XBUTTON1 / XBUTTON2，别的消息忽略。
    static int ButtonFromMessage(unsigned msg, unsigned xbutton);
    static bool IsDownMessage(unsigned msg);
    static bool IsUpMessage(unsigned msg);

    // 键盘修饰键是否按住（Ctrl / Shift / Alt / Win）
    static bool ModifiersDown();

private:
    bool blocked_[kMouseButtonCount];
    bool swallowed_[kMouseButtonCount];
};

} // namespace detail
} // namespace xghook