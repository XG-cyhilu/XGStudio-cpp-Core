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
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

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

    // 序列解析与格式化
    std::vector<xghotkey::Hotkey> seq;
    XGT_CHECK_MSG(xghotkey::ParseHotkeySequence(L"Ctrl+K, Ctrl+C", seq, &err), err.c_str());
    XGT_CHECK(seq.size() == 2);
    XGT_CHECK(seq[0].vk == 'K' && seq[1].vk == 'C');
    XGT_CHECK(xghotkey::FormatHotkeySequence(seq) == L"Ctrl+K, Ctrl+C");
    XGT_CHECK_MSG(xghotkey::ParseHotkeySequence(L"Alt+F1 -> Shift+F2", seq, &err), err.c_str());
    XGT_CHECK(seq.size() == 2 && seq[0].vk == VK_F1 && seq[1].vk == VK_F2);
    XGT_CHECK(!xghotkey::ParseHotkeySequence(L"Ctrl+K", seq, &err) && !err.empty());
    XGT_CHECK(!xghotkey::ParseHotkeySequence(L"Ctrl+K, , Ctrl+C", seq, &err) && !err.empty());
    XGT_CHECK(!xghotkey::ParseHotkeySequence(L"Ctrl+K, Bogus", seq, &err) && !err.empty());
    XGT_CHECK(xghotkey::FormatHotkeySequence({}) == L"");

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

        // 占用查询：识别本进程注册；不带 manager 时外部只能看到 busy
        auto occ = xghotkey::QueryHotkeyOccupant(probe, &mgr);
        XGT_CHECK(occ.busy && occ.ownedByCurrentProcess && !occ.available);
        XGT_CHECK(occ.processId == GetCurrentProcessId());
        XGT_CHECK(occ.hotkeyId == id && occ.error == 1409);
        auto occExternal = xghotkey::QueryHotkeyOccupant(probe, nullptr);
        XGT_CHECK(occExternal.busy && !occExternal.available && !occExternal.ownedByCurrentProcess);
        XGT_CHECK(occExternal.processId == 0 && occExternal.error == 1409);
        XGT_CHECK(mgr.FindRegistered(probe) == id);
        xghotkey::Hotkey invalidHk;
        XGT_CHECK(xghotkey::QueryHotkeyOccupant(invalidHk, &mgr).error != 0);

        XGT_CHECK(mgr.Unregister(id));
        XGT_CHECK(!mgr.IsRegistered(id));
        XGT_CHECK(!mgr.Unregister(id));
        XGT_CHECK(mgr.FindRegistered(probe) == 0);
        XGT_CHECK(xghotkey::QueryHotkeyOccupant(probe, &mgr).available);
        XGT_CHECK_MSG(xghotkey::IsHotkeyAvailable(probe, &err), err.c_str());

        // 注销后可以重新注册
        const int id2 = mgr.Register(probe, nullptr, &err);
        XGT_CHECK_MSG(id2 > 0, err.c_str());
        XGT_CHECK(!mgr.RegisteredIds().empty());
        mgr.UnregisterAll();
        XGT_CHECK(mgr.RegisteredIds().empty());

        // 热键序列：Ctrl+Alt+Shift+F23 -> Ctrl+Alt+Shift+F24
        auto tapCombo = [](uint32_t vk, uint32_t holdMs) {
            keybd_event(VK_CONTROL, 0, 0, 0);
            keybd_event(VK_MENU, 0, 0, 0);
            keybd_event(VK_SHIFT, 0, 0, 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            keybd_event(static_cast<BYTE>(vk), 0, 0, 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(holdMs));
            keybd_event(static_cast<BYTE>(vk), 0, KEYEVENTF_KEYUP, 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            keybd_event(VK_SHIFT, 0, KEYEVENTF_KEYUP, 0);
            keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
            keybd_event(VK_CONTROL, 0, KEYEVENTF_KEYUP, 0);
        };
        auto waitFor = [](const std::atomic<int>& counter, int want, int timeoutMs) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
            while (counter.load() < want && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return counter.load() >= want;
        };

        std::atomic<int> seqFired{0};
        const int seqId = mgr.RegisterSequence(
            L"Ctrl+Alt+Shift+F23, Ctrl+Alt+Shift+F24",
            [&](int, const xghotkey::Hotkey& h) {
                if (h.vk == VK_F24) seqFired.fetch_add(1);
            },
            1500, &err);
        XGT_CHECK_MSG(seqId > 0, err.c_str());
        XGT_CHECK(mgr.IsRegistered(seqId));
        XGT_CHECK(mgr.FindRegistered(probe) == 0);
        tapCombo(VK_F23, 30);
        tapCombo(VK_F24, 30);
        XGT_CHECK_MSG(waitFor(seqFired, 1, 1500), "sequence hotkey did not fire");

        // 长按：按住 300ms 触发一次；短按不触发
        std::atomic<int> holdFired{0};
        xghotkey::Hotkey holdKey;
        XGT_CHECK(xghotkey::ParseHotkey(L"Ctrl+Alt+Shift+F22", holdKey, &err));
        const int holdId = mgr.RegisterHold(
            holdKey, 300, [&](int, const xghotkey::Hotkey&) { holdFired.fetch_add(1); }, &err);
        XGT_CHECK_MSG(holdId > 0, err.c_str());
        tapCombo(VK_F22, 60);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        XGT_CHECK(holdFired.load() == 0);
        tapCombo(VK_F22, 480);
        XGT_CHECK_MSG(waitFor(holdFired, 1, 1000), "hold hotkey did not fire");
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        XGT_CHECK(holdFired.load() == 1);
        XGT_CHECK(mgr.IsRegistered(holdId));
        mgr.Unregister(holdId);
        mgr.Unregister(seqId);

        mgr.Stop();
        XGT_CHECK(!mgr.Running());
        XGT_CHECK(mgr.Register(probe, nullptr, &err) == 0);
    }

    XGT_FINISH("hotkey");
}