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

#include "mouse_filter.h"

#include <windows.h>

namespace xghook {
namespace detail {

MouseFilter::MouseFilter() { Reset(); }

void MouseFilter::Reset() {
    for (int i = 0; i < kMouseButtonCount; ++i) {
        blocked_[i] = false;
        swallowed_[i] = false;
    }
}

void MouseFilter::SetBlocked(const int* buttons, size_t count) {
    for (int i = 0; i < kMouseButtonCount; ++i) blocked_[i] = false;
    if (!buttons) return;
    for (size_t i = 0; i < count; ++i) {
        const int b = buttons[i];
        if (b >= 0 && b < kMouseButtonCount) blocked_[b] = true;
    }
}

MouseDecision MouseFilter::OnDown(int button, bool combo) {
    MouseDecision d;
    if (button < 0 || button >= kMouseButtonCount) return d;
    if (!blocked_[button]) return d;
    if (combo) return d;   // 组合键放行
    swallowed_[button] = true;
    d.swallow = true;
    return d;
}

MouseDecision MouseFilter::OnUp(int button) {
    MouseDecision d;
    if (button < 0 || button >= kMouseButtonCount) return d;
    if (!swallowed_[button]) return d;
    swallowed_[button] = false;
    d.swallow = true;
    return d;
}

int MouseFilter::ButtonFromMessage(unsigned msg, unsigned xbutton) {
    switch (msg) {
    case 0x0201u:   // WM_LBUTTONDOWN
    case 0x0202u:   // WM_LBUTTONUP
        return 0;
    case 0x0204u:   // WM_RBUTTONDOWN
    case 0x0205u:   // WM_RBUTTONUP
        return 1;
    case 0x0207u:   // WM_MBUTTONDOWN
    case 0x0208u:   // WM_MBUTTONUP
        return 2;
    case 0x020Bu:   // WM_XBUTTONDOWN
    case 0x020Cu:   // WM_XBUTTONUP
        if (xbutton == 1) return 3;
        if (xbutton == 2) return 4;
        return -1;
    default:
        return -1;
    }
}

bool MouseFilter::IsDownMessage(unsigned msg) {
    return msg == 0x0201u || msg == 0x0204u || msg == 0x0207u || msg == 0x020Bu;
}

bool MouseFilter::IsUpMessage(unsigned msg) {
    return msg == 0x0202u || msg == 0x0205u || msg == 0x0208u || msg == 0x020Cu;
}

bool MouseFilter::ModifiersDown() {
    // GetAsyncKeyState 看的是全局按键状态，钩子里用没问题
    const int keys[] = {VK_CONTROL, VK_SHIFT, VK_MENU, VK_LWIN, VK_RWIN};
    for (int vk : keys) {
        if (GetAsyncKeyState(vk) & 0x8000) return true;
    }
    return false;
}

} // namespace detail
} // namespace xghook