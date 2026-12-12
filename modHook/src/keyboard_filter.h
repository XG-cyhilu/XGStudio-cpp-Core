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

// 键盘钩子的判定核心：与"钩子从哪来"无关，低级/高级共用同一套状态机。
// 规则只有一条：只拦"单独按下"的键；只要按下的这一刻有修饰键（Ctrl/Alt/Shift/Win）在按下状态，
// 就当成组合键放行。
//
// 修饰键本身（比如 Win）要拦住"单独按"、又不能拦 Win+V，就必须先吞、再根据后续按键决定：
// 吞下 Win 的 keydown 之后，如果又来了别的键，就补发一个 Win keydown，让系统认这是组合键；
// Win 抬起时再把补发的 keyup 还回去。这套"延后"只有低级钩子能做（能识别注入事件），
// 高级钩子（WH_KEYBOARD）拿不到注入标志，补发会自己吃自己，所以高级模式不拦修饰键。

#include <cstddef>
#include <cstdint>

namespace xghook {
namespace detail {

struct KeyDecision {
    bool swallow = false;  // 吞掉当前事件
    int injectDown = 0;    // 需要补发的 keydown（0 = 不需要）
    int injectUp = 0;      // 需要补发的 keyup
};

class KeyFilter {
public:
    KeyFilter();

    // 拦截名单（虚拟键码）。重复设置会整体替换。
    void SetBlocked(const int* vks, size_t count);

    // true：允许"延后 + 补发"（低级钩子）；false：修饰键一律不拦（高级钩子）。
    void SetDeferModifiers(bool on);

    KeyDecision OnDown(int vk);
    KeyDecision OnUp(int vk);

    // 补发出去的事件会再回到钩子里，这一步只同步按键状态，不参与拦截判定
    void NoteDown(int vk);
    void NoteUp(int vk);

    void Reset();

    static bool IsModifier(int vk);

private:
    bool AnyModifierDown() const;

    bool blocked_[256];
    bool down_[256];
    bool defer_ = false;
    int pending_ = 0;         // 已经被吞掉、还没决定是不是组合键的那个键
    bool pendingInjected_ = false;
};

} // namespace detail
} // namespace xghook
