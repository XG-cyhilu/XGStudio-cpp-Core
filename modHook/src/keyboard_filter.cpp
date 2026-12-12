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

#include "keyboard_filter.h"

#include <windows.h>

#include <cstring>

namespace xghook {
namespace detail {

KeyFilter::KeyFilter() {
    std::memset(blocked_, 0, sizeof blocked_);
    std::memset(down_, 0, sizeof down_);
}

void KeyFilter::SetBlocked(const int* vks, size_t count) {
    std::memset(blocked_, 0, sizeof blocked_);
    if (!vks) return;
    for (size_t i = 0; i < count; ++i) {
        const int vk = vks[i];
        if (vk > 0 && vk < 256) blocked_[vk] = true;
    }
}

void KeyFilter::SetDeferModifiers(bool on) { defer_ = on; }

void KeyFilter::Reset() {
    std::memset(down_, 0, sizeof down_);
    pending_ = 0;
    pendingInjected_ = false;
}

bool KeyFilter::IsModifier(int vk) {
    switch (vk) {
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT:
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL:
    case VK_MENU:
    case VK_LMENU:
    case VK_RMENU:
    case VK_LWIN:
    case VK_RWIN:
        return true;
    default:
        return false;
    }
}

bool KeyFilter::AnyModifierDown() const {
    return down_[VK_SHIFT] || down_[VK_LSHIFT] || down_[VK_RSHIFT] || down_[VK_CONTROL] ||
           down_[VK_LCONTROL] || down_[VK_RCONTROL] || down_[VK_MENU] || down_[VK_LMENU] ||
           down_[VK_RMENU] || down_[VK_LWIN] || down_[VK_RWIN];
}

KeyDecision KeyFilter::OnDown(int vk) {
    KeyDecision d;
    if (vk <= 0 || vk >= 256) return d;

    const bool wasDown = down_[vk];
    // 先看别的修饰键有没有按着，再把自己按下去——否则自己也算"组合键的修饰键"
    const bool otherModDown = AnyModifierDown();
    down_[vk] = true;

    if (!blocked_[vk]) {
        // 普通键：如果正压着一个被吞掉的修饰键，就把它补发出去，让这组按键变成真正的组合键
        if (defer_ && pending_ && !pendingInjected_ && IsModifier(pending_)) {
            pendingInjected_ = true;
            d.injectDown = pending_;
        }
        return d;
    }

    // 被拦的键
    if (!wasDown && otherModDown) {
        // 已经有修饰键按住（Ctrl+A 之类），这是组合键，放行
        return d;
    }
    if (IsModifier(vk) && !defer_) {
        // 高级钩子没法延后判定，修饰键一律不拦，否则 Win+V 也会被吃掉
        return d;
    }
    if (pending_ == 0) {
        pending_ = vk;
    }
    d.swallow = true;
    return d;
}

KeyDecision KeyFilter::OnUp(int vk) {
    KeyDecision d;
    if (vk <= 0 || vk >= 256) return d;

    down_[vk] = false;

    if (!blocked_[vk]) return d;

    if (pending_ == vk) {
        d.swallow = true;
        if (pendingInjected_) d.injectUp = vk;
        pending_ = 0;
        pendingInjected_ = false;
        return d;
    }
    return d; // 当时当成组合键放行了，抬起也放行
}

void KeyFilter::NoteDown(int vk) {
    if (vk > 0 && vk < 256) down_[vk] = true;
}

void KeyFilter::NoteUp(int vk) {
    if (vk > 0 && vk < 256) down_[vk] = false;
}

} // namespace detail
} // namespace xghook
