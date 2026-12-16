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

#include <xghotkey/xghotkey.h>

#include "../test_util.h"

#include <windows.h>

#include <algorithm>

int main() {
    std::string err;
    xghotkey::Hotkey hk;

    // 解析与格式化
    XGT_CHECK_MSG(xghotkey::ParseHotkey(L"Ctrl+Alt+K", hk, &err), err.c_str());
    XGT_CHECK(hk.modifiers == (xghotkey::kModCtrl | xghotkey::kModAlt));
    XGT_CHECK(hk.vk == 'K');
    XGT_CHECK(xghotkey::FormatHotkey(hk) == L"Ctrl+Alt+K");

    XGT_CHECK(xghotkey::ParseHotkey(L"win+shift+s", hk, &err));
    XGT_CHECK(hk.modifiers == (xghotkey::kModWin | xghotkey::kModShift));
    XGT_CHECK(hk.vk == 'S');
    XGT_CHECK(xghotkey::FormatHotkey(hk) == L"Shift+Win+S");

    XGT_CHECK(xghotkey::ParseHotkey(L"F12", hk, &err));
    XGT_CHECK(hk.modifiers == 0 && hk.vk == VK_F12);
    XGT_CHECK(xghotkey::FormatHotkey(hk) == L"F12");

    XGT_CHECK(xghotkey::ParseHotkey(L"Ctrl-Alt-NoRepeat-Space", hk, &err));
    XGT_CHECK(hk.modifiers == (xghotkey::kModCtrl | xghotkey::kModAlt | xghotkey::kModNoRepeat));
    XGT_CHECK(hk.vk == VK_SPACE);
    XGT_CHECK(xghotkey::FormatHotkey(hk) == L"Ctrl+Alt+NoRepeat+Space");

    XGT_CHECK(xghotkey::ParseHotkey(L"ctrl + alt + 7", hk, &err));
    XGT_CHECK(hk.vk == '7');

    // 非法输入
    XGT_CHECK(!xghotkey::ParseHotkey(L"", hk, &err) && !err.empty());
    XGT_CHECK(!xghotkey::ParseHotkey(L"Ctrl+Alt", hk, &err) && !err.empty());
    XGT_CHECK(!xghotkey::ParseHotkey(L"Ctrl+Alt+K+L", hk, &err) && !err.empty());
    XGT_CHECK(!xghotkey::ParseHotkey(L"Ctrl+Alt+Bogus", hk, &err) && !err.empty());

    // 探测可用性（冷门组合）
    xghotkey::Hotkey probe;
    XGT_CHECK(xghotkey::ParseHotkey(L"Ctrl+Alt+Shift+F24", probe, &err));
    XGT_CHECK_MSG(xghotkey::IsHotkeyAvailable(probe, &err), err.c_str());

    // 未 Start 不能注册
    {
        xghotkey::HotkeyManager notStarted;
        XGT_CHECK(!notStarted.Running());
        XGT_CHECK(notStarted.Register(probe, nullptr, &err) == 0);
        XGT_CHECK(!err.empty());
    }

    {
        xghotkey::HotkeyManager mgr;
        XGT_CHECK_MSG(mgr.Start(&err), err.c_str());
        XGT_CHECK(mgr.Running());

        const int id = mgr.Register(probe, [](int, const xghotkey::Hotkey&) {}, &err);
        XGT_CHECK_MSG(id > 0, err.c_str());
        XGT_CHECK(mgr.IsRegistered(id));
        const auto ids = mgr.RegisteredIds();
        XGT_CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());

        // 重复注册冲突，错误码 1409
        err.clear();
        XGT_CHECK(mgr.Register(probe, nullptr, &err) == 0);
        XGT_CHECK(err.find("1409") != std::string::npos);

        // 外部探测也应看到被占用
        err.clear();
        XGT_CHECK(!xghotkey::IsHotkeyAvailable(probe, &err));
        XGT_CHECK(err.find("1409") != std::string::npos);

        XGT_CHECK(mgr.Unregister(id));
        XGT_CHECK(!mgr.IsRegistered(id));
        XGT_CHECK(!mgr.Unregister(id));
        XGT_CHECK_MSG(xghotkey::IsHotkeyAvailable(probe, &err), err.c_str());

        // 注销后可以重新注册
        const int id2 = mgr.Register(probe, nullptr, &err);
        XGT_CHECK_MSG(id2 > 0, err.c_str());
        XGT_CHECK(!mgr.RegisteredIds().empty());
        mgr.UnregisterAll();
        XGT_CHECK(mgr.RegisteredIds().empty());

        mgr.Stop();
        XGT_CHECK(!mgr.Running());
        XGT_CHECK(mgr.Register(probe, nullptr, &err) == 0);
    }

    XGT_FINISH("hotkey");
}