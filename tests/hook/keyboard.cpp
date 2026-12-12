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

// 键盘钩子测试：判定状态机 + 钩子安装/卸载 + 高级钩子 DLL 的钩子函数。
// 不真的发按键（CI 上没有可交互桌面），直接喂事件，结果可复现。

#include "xghook/keyboard.h"

#include "../test_util.h"

#include "../../modHook/src/keyboard_filter.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#ifndef XGT_KBD_DLL
#error "XGT_KBD_DLL must point at xghook_kbd.dll"
#endif

namespace {

using xghook::detail::KeyDecision;
using xghook::detail::KeyFilter;

// GetProcAddress 的 FARPROC 转 HOOKPROC，过一层 void* 避免 GCC 的函数指针转换警告。
HOOKPROC AsHookProc(FARPROC p) {
    return reinterpret_cast<HOOKPROC>(reinterpret_cast<void*>(p));
}

KeyFilter MakeFilter(const std::vector<int>& keys, bool defer) {    KeyFilter f;
    f.SetBlocked(keys.data(), keys.size());
    f.SetDeferModifiers(defer);
    return f;
}

} // namespace

int main() {
    const std::vector<int> winOnly = {VK_LWIN};
    const std::vector<int> aOnly = {'A'};
    const std::vector<int> both = {VK_LWIN, 'A'};

    // ---------- 状态机：低级钩子（允许延后） ----------
    {
        KeyFilter f = MakeFilter(winOnly, true);

        // 单按 Win：吞掉按下和抬起，不补发
        KeyDecision d = f.OnDown(VK_LWIN);
        XGT_CHECK(d.swallow);
        XGT_CHECK(d.injectDown == 0);
        d = f.OnUp(VK_LWIN);
        XGT_CHECK(d.swallow);
        XGT_CHECK(d.injectUp == 0);

        // Win + V：Win 先吞，V 按下时补发 Win down，组合键成立
        d = f.OnDown(VK_LWIN);
        XGT_CHECK(d.swallow);
        d = f.OnDown('V');
        XGT_CHECK(!d.swallow);
        XGT_CHECK(d.injectDown == VK_LWIN);
        d = f.OnUp('V');
        XGT_CHECK(!d.swallow);
        d = f.OnUp(VK_LWIN);
        XGT_CHECK(d.swallow);
        XGT_CHECK(d.injectUp == VK_LWIN);
    }

    // ---------- 状态机：单键 ----------
    {
        KeyFilter f = MakeFilter(aOnly, true);
        KeyDecision d = f.OnDown('A');
        XGT_CHECK(d.swallow);
        d = f.OnUp('A');
        XGT_CHECK(d.swallow);

        // 自动重复：一直吞
        d = f.OnDown('A');
        XGT_CHECK(d.swallow);
        d = f.OnDown('A');
        XGT_CHECK(d.swallow);
        f.OnUp('A');

        // Ctrl + A 是组合键，放行
        d = f.OnDown(VK_LCONTROL);
        XGT_CHECK(!d.swallow);
        d = f.OnDown('A');
        XGT_CHECK(!d.swallow);
        d = f.OnUp('A');
        XGT_CHECK(!d.swallow);
        f.OnUp(VK_LCONTROL);

        // Shift + A 同理
        f.OnDown(VK_LSHIFT);
        d = f.OnDown('A');
        XGT_CHECK(!d.swallow);
        f.OnUp('A');
        f.OnUp(VK_LSHIFT);
    }

    // ---------- 状态机：高级钩子（不延后，修饰键不拦） ----------
    {
        KeyFilter f = MakeFilter(both, false);
        KeyDecision d = f.OnDown(VK_LWIN);
        XGT_CHECK(!d.swallow); // 高级钩子不敢拦 Win，否则 Win+V 一起没了
        f.OnUp(VK_LWIN);

        d = f.OnDown('A');
        XGT_CHECK(d.swallow);
        f.OnUp('A');

        f.OnDown(VK_LCONTROL);
        d = f.OnDown('A');
        XGT_CHECK(!d.swallow);
        f.OnUp('A');
        f.OnUp(VK_LCONTROL);
    }

    // ---------- 注入事件只同步状态，不参与判定 ----------
    {
        KeyFilter f = MakeFilter(aOnly, true);
        f.NoteDown(VK_LCONTROL);       // 模拟补发出的 Ctrl
        KeyDecision d = f.OnDown('A');
        XGT_CHECK(!d.swallow);         // 因为有 Ctrl 按住，算组合键
        f.OnUp('A');
        f.NoteUp(VK_LCONTROL);
    }

    // ---------- 低级钩子真的装一遍 ----------
    {
        xghook::KeyboardHook hook;
        std::string err;
        XGT_CHECK_MSG(hook.Start({VK_F24}, &err), err.c_str());
        XGT_CHECK(hook.Running());
        XGT_CHECK(hook.Blocked() == 0);
        hook.Stop();
        XGT_CHECK(!hook.Running());

        err.clear();
        XGT_CHECK_MSG(hook.Start({VK_F24, VK_F23}, &err), err.c_str());
        XGT_CHECK(hook.Running());
        hook.Stop();
    }

    // ---------- 高级钩子：安装 + 直接调 DLL 的钩子函数 ----------
    {
        xghook::KeyboardHookGlobal hook;
        std::string err;
        XGT_CHECK_MSG(hook.Start(L"" XGT_KBD_DLL, {VK_F24}, &err), err.c_str());
        XGT_CHECK(hook.Running());

        HMODULE dll = GetModuleHandleW(L"" XGT_KBD_DLL);
        XGT_CHECK(dll != nullptr);
        if (dll) {
            auto proc = AsHookProc(GetProcAddress(dll, "XghookKbdProc"));
            XGT_CHECK(proc != nullptr);
            if (proc) {
                const LPARAM down = 0;
                const LPARAM up = static_cast<LPARAM>(1u) << 31;
                // F24 在名单里，单按要拦
                XGT_CHECK(proc(HC_ACTION, VK_F24, down) == 1);
                XGT_CHECK(proc(HC_ACTION, VK_F24, up) == 1);
                // 不在名单里的键放行
                XGT_CHECK(proc(HC_ACTION, VK_F23, down) == 0);
                XGT_CHECK(proc(HC_ACTION, VK_F23, up) == 0);
            }
        }

        hook.Stop();
        XGT_CHECK(!hook.Running());

        // 停用后再调，DLL 应该直接放行
        if (dll) {
            auto proc = AsHookProc(GetProcAddress(dll, "XghookKbdProc"));
            if (proc) XGT_CHECK(proc(HC_ACTION, VK_F24, 0) == 0);
        }
    }

    // ---------- 错误路径 ----------
    {
        xghook::KeyboardHookGlobal hook;
        std::string err;
        XGT_CHECK(!hook.Start(L"", {VK_F24}, &err));

        std::vector<int> tooMany(20, VK_F24);
        err.clear();
        XGT_CHECK(!hook.Start(L"" XGT_KBD_DLL, tooMany, &err));
        XGT_CHECK(err.find("too many") != std::string::npos);

        err.clear();
        XGT_CHECK(!hook.Start(L"Z:\\no_such_dir\\xghook_kbd.dll", {VK_F24}, &err));
        XGT_CHECK(!hook.Running());
    }

    XGT_FINISH("keyboard");
}
