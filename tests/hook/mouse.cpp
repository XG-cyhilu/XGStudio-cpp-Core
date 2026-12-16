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

// 鼠标钩子测试：判定状态机 + 钩子安装/卸载 + 高级钩子 DLL 的钩子函数。
// 不真的发鼠标事件，直接喂状态机，结果可复现。

#include "xghook/mouse.h"

#include "../test_util.h"

#include "../../modHook/src/mouse_filter.h"

#include <windows.h>

#include <string>
#include <vector>

#ifndef XGT_MOUSE_DLL
#error "XGT_MOUSE_DLL must point at xghook_mouse.dll"
#endif

namespace {

using xghook::detail::MouseDecision;
using xghook::detail::MouseFilter;

HOOKPROC AsHookProc(FARPROC p) {
    return reinterpret_cast<HOOKPROC>(reinterpret_cast<void*>(p));
}

} // namespace

int main() {
    const int middle = static_cast<int>(xghook::MouseButton::Middle);
    const int left = static_cast<int>(xghook::MouseButton::Left);
    const int x1 = static_cast<int>(xghook::MouseButton::X1);
    const int x2 = static_cast<int>(xghook::MouseButton::X2);

    // ---------- 消息 -> 按钮号 ----------
    {
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_LBUTTONDOWN, 0) == left);
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_LBUTTONUP, 0) == left);
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_RBUTTONDOWN, 0) == 1);
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_MBUTTONDOWN, 0) == middle);
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_XBUTTONDOWN, XBUTTON1) == x1);
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_XBUTTONDOWN, XBUTTON2) == x2);
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_XBUTTONUP, XBUTTON1) == x1);
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_XBUTTONDOWN, 0) == -1);
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_MOUSEMOVE, 0) == -1);
        XGT_CHECK(MouseFilter::ButtonFromMessage(WM_MOUSEWHEEL, 0) == -1);

        XGT_CHECK(MouseFilter::IsDownMessage(WM_LBUTTONDOWN));
        XGT_CHECK(MouseFilter::IsDownMessage(WM_MBUTTONDOWN));
        XGT_CHECK(MouseFilter::IsDownMessage(WM_XBUTTONDOWN));
        XGT_CHECK(!MouseFilter::IsDownMessage(WM_LBUTTONUP));
        XGT_CHECK(MouseFilter::IsUpMessage(WM_LBUTTONUP));
        XGT_CHECK(MouseFilter::IsUpMessage(WM_XBUTTONUP));
        XGT_CHECK(!MouseFilter::IsUpMessage(WM_LBUTTONDOWN));
    }

    // ---------- 状态机：单按要拦，按下和抬起一起吞 ----------
    {
        MouseFilter f;
        f.SetBlocked(&middle, 1);

        MouseDecision d = f.OnDown(middle, false);
        XGT_CHECK(d.swallow);
        d = f.OnUp(middle);
        XGT_CHECK(d.swallow);

        // 再松开一次（没对应的按下）：放行
        d = f.OnUp(middle);
        XGT_CHECK(!d.swallow);
    }

    // ---------- 状态机：组合键放行 ----------
    {
        MouseFilter f;
        f.SetBlocked(&middle, 1);

        MouseDecision d = f.OnDown(middle, true);   // Ctrl + 中键
        XGT_CHECK(!d.swallow);
        d = f.OnUp(middle);
        XGT_CHECK(!d.swallow);

        // 组合键放行过之后，下一次单按还是要拦
        d = f.OnDown(middle, false);
        XGT_CHECK(d.swallow);
        f.OnUp(middle);
    }

    // ---------- 状态机：不在名单里的键放行 ----------
    {
        MouseFilter f;
        const int list[] = {x1, x2};
        f.SetBlocked(list, 2);

        XGT_CHECK(!f.OnDown(left, false).swallow);
        XGT_CHECK(!f.OnUp(left).swallow);
        XGT_CHECK(f.OnDown(x1, false).swallow);
        XGT_CHECK(f.OnUp(x1).swallow);
        XGT_CHECK(f.OnDown(x2, false).swallow);
        XGT_CHECK(f.OnUp(x2).swallow);
    }

    // ---------- 低级钩子真的装一遍 ----------
    {
        xghook::MouseHook hook;
        std::string err;
        XGT_CHECK_MSG(hook.Start({xghook::MouseButton::Middle}, &err), err.c_str());
        XGT_CHECK(hook.Running());
        XGT_CHECK(hook.Blocked() == 0);
        hook.Stop();
        XGT_CHECK(!hook.Running());

        err.clear();
        XGT_CHECK_MSG(hook.Start({xghook::MouseButton::X1, xghook::MouseButton::X2}, &err),
                      err.c_str());
        XGT_CHECK(hook.Running());
        hook.Stop();
    }

    // ---------- 高级钩子：安装 + 直接调 DLL 的钩子函数 ----------
    {
        xghook::MouseHookGlobal hook;
        std::string err;
        XGT_CHECK_MSG(
            hook.Start(L"" XGT_MOUSE_DLL, {xghook::MouseButton::Middle}, &err), err.c_str());
        XGT_CHECK(hook.Running());

        HMODULE dll = GetModuleHandleW(L"" XGT_MOUSE_DLL);
        XGT_CHECK(dll != nullptr);
        if (dll) {
            auto proc = AsHookProc(GetProcAddress(dll, "XghookMouseProc"));
            XGT_CHECK(proc != nullptr);
            if (proc) {
                MOUSEHOOKSTRUCT mhs{};
                // 中键在名单里：按下、抬起都要拦
                XGT_CHECK(proc(HC_ACTION, WM_MBUTTONDOWN, reinterpret_cast<LPARAM>(&mhs)) == 1);
                XGT_CHECK(proc(HC_ACTION, WM_MBUTTONUP, reinterpret_cast<LPARAM>(&mhs)) == 1);
                // 左键不在名单里：放行
                XGT_CHECK(proc(HC_ACTION, WM_LBUTTONDOWN, reinterpret_cast<LPARAM>(&mhs)) == 0);
                XGT_CHECK(proc(HC_ACTION, WM_LBUTTONUP, reinterpret_cast<LPARAM>(&mhs)) == 0);
            }
        }

        hook.Stop();
        XGT_CHECK(!hook.Running());

        // 停用后再调，DLL 应该直接放行
        if (dll) {
            auto proc = AsHookProc(GetProcAddress(dll, "XghookMouseProc"));
            MOUSEHOOKSTRUCT mhs{};
            if (proc) XGT_CHECK(proc(HC_ACTION, WM_MBUTTONDOWN, reinterpret_cast<LPARAM>(&mhs)) == 0);
        }
    }

    // ---------- 错误路径 ----------
    {
        xghook::MouseHookGlobal hook;
        std::string err;
        XGT_CHECK(!hook.Start(L"", {xghook::MouseButton::Middle}, &err));

        std::vector<xghook::MouseButton> tooMany(20, xghook::MouseButton::Middle);
        err.clear();
        XGT_CHECK(!hook.Start(L"" XGT_MOUSE_DLL, tooMany, &err));
        XGT_CHECK(err.find("too many") != std::string::npos);

        err.clear();
        XGT_CHECK(!hook.Start(L"Z:\\no_such_dir\\xghook_mouse.dll", {xghook::MouseButton::Middle},
                              &err));
        XGT_CHECK(!hook.Running());
    }

    XGT_FINISH("mouse");
}