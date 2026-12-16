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

// 解析一个热键、探测是否可用、注册后再注销。

#include <xghotkey/xghotkey.h>

#include <cstdio>

int wmain() {
    xghotkey::Hotkey hk;
    std::string err;
    if (!xghotkey::ParseHotkey(L"Ctrl+Alt+F12", hk, &err)) {
        std::printf("parse failed: %s\n", err.c_str());
        return 1;
    }
    const std::wstring text = xghotkey::FormatHotkey(hk);
    std::printf("parsed=%ls vk=0x%X mods=0x%X available=%d\n", text.c_str(), hk.vk,
                hk.modifiers, xghotkey::IsHotkeyAvailable(hk, &err) ? 1 : 0);

    xghotkey::HotkeyManager mgr;
    if (!mgr.Start(&err)) {
        std::printf("start failed: %s\n", err.c_str());
        return 1;
    }
    const int id = mgr.Register(hk, [](int, const xghotkey::Hotkey&) {}, &err);
    std::printf("register id=%d%s%s\n", id, id ? "" : " err=", id ? "" : err.c_str());
    if (id) mgr.Unregister(id);
    mgr.Stop();
    return 0;
}