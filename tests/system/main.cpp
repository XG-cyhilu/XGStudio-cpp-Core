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

// 只读校验 + 剪贴板往返 + 电源计划枚举，不真的锁屏/关机/睡眠。

#include <xgsystem/xgsystem.h>

#include "../test_util.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <thread>

int main() {
    xgsystem::Snapshot s = xgsystem::GetSnapshot();

    // 深浅色只可能是 Light / Dark / Unknown
    auto validMode = [](xgsystem::Mode m) {
        return m == xgsystem::Mode::Light || m == xgsystem::Mode::Dark ||
               m == xgsystem::Mode::Unknown;
    };
    XGT_CHECK(validMode(s.apps));
    XGT_CHECK(validMode(s.system));
    XGT_CHECK(s.apps == xgsystem::AppsMode());
    XGT_CHECK(s.system == xgsystem::SystemMode());

    // DPI：正常在 72~768，缩放和 DPI 一致
    XGT_CHECK(s.systemDpi >= 72 && s.systemDpi <= 768);
    XGT_CHECK(s.systemScale > 0.5 && s.systemScale < 8.0);
    XGT_CHECK(s.systemDpi == xgsystem::SystemDpi());
    XGT_CHECK(s.systemScale == xgsystem::SystemScale());

    // 强调色：读到了就必须是合法 alpha，读不到也不能崩
    if (s.accent.valid) {
        XGT_CHECK(s.accent.accent.a == 255 || s.accent.accent.a == 0);
    }
    XGT_CHECK(s.accent.valid == xgsystem::GetAccentColor().valid);

    // 至少有一台显示器，且有一台是 primary
    XGT_CHECK(!s.monitors.empty());
    bool sawPrimary = false;
    for (const auto& m : s.monitors) {
        XGT_CHECK(m.bounds.Width() > 0);
        XGT_CHECK(m.bounds.Height() > 0);
        XGT_CHECK(m.work.Width() > 0 && m.work.Height() > 0);
        XGT_CHECK(m.work.left >= m.bounds.left && m.work.top >= m.bounds.top);
        XGT_CHECK(m.work.right <= m.bounds.right && m.work.bottom <= m.bounds.bottom);
        XGT_CHECK(m.dpi >= 72 && m.dpi <= 768);
        XGT_CHECK(m.scale > 0.5 && m.scale < 8.0);
        XGT_CHECK(!m.device.empty());
        if (m.primary) sawPrimary = true;
    }
    XGT_CHECK(sawPrimary);

    // 电池：没有电池时 present=false、percent=-1；有时 percent 必须在 0..100
    const xgsystem::PowerStatus p = xgsystem::Battery();
    XGT_CHECK(p.present == s.power.present);
    if (!p.present) {
        XGT_CHECK(p.percent == -1);
    } else {
        XGT_CHECK(p.percent >= 0 && p.percent <= 100);
    }

    // 高对比度与透明效果只是开关，取两次结果一致
    XGT_CHECK(xgsystem::HighContrast() == s.highContrast);
    XGT_CHECK(xgsystem::TransparencyEnabled() == s.transparency);

    // 窗口缩放：传空句柄退回系统缩放
    XGT_CHECK(xgsystem::ScaleForWindow(nullptr) == xgsystem::SystemScale());

    // 监视窗口：起来、能手动催一次、能停掉
    {
        xgsystem::ThemeWatcher watcher;
        XGT_CHECK(!watcher.Start(nullptr));

        std::atomic<int> hits{0};
        std::atomic<bool> snapshotOk{false};
        XGT_CHECK(watcher.Start([&](const xgsystem::Snapshot& snap) {
            ++hits;
            if (snap.systemDpi >= 72 && !snap.monitors.empty()) snapshotOk = true;
        }));
        XGT_CHECK(watcher.Running());

        watcher.RequestRefresh();
        for (int i = 0; i < 40 && hits.load() == 0; ++i) Sleep(50);
        XGT_CHECK(hits.load() >= 1);
        XGT_CHECK(snapshotOk.load());

        watcher.Stop();
        XGT_CHECK(!watcher.Running());
    }

    // 剪贴板：先备份文本，测完尽量恢复
    std::wstring oldText;
    std::string err;
    const bool hadOldText = xgsystem::GetClipboardText(oldText);

    {
        XGT_CHECK_MSG(xgsystem::SetClipboardText(L"XG 剪贴板 ✓", &err), err.c_str());
        std::wstring text;
        XGT_CHECK_MSG(xgsystem::GetClipboardText(text, &err), err.c_str());
        XGT_CHECK(text == L"XG 剪贴板 ✓");

        xgsystem::ClipboardImage img;
        img.width = 2;
        img.height = 2;
        img.rgba = {
            255, 0,   0,   255, 0,   255, 0,   128,
            0,   0,   255, 64,  10,  20,  30,  200,
        };
        XGT_CHECK_MSG(xgsystem::SetClipboardImage(img, &err), err.c_str());
        xgsystem::ClipboardImage back;
        XGT_CHECK_MSG(xgsystem::GetClipboardImage(back, &err), err.c_str());
        XGT_CHECK(back.width == 2 && back.height == 2);
        XGT_CHECK(back.rgba == img.rgba);

        std::vector<std::wstring> files = {L"C:\\XG a.txt", L"C:\\中文 b.txt"};
        XGT_CHECK_MSG(xgsystem::SetClipboardFiles(files, &err), err.c_str());
        std::vector<std::wstring> backFiles;
        XGT_CHECK_MSG(xgsystem::GetClipboardFiles(backFiles, &err), err.c_str());
        XGT_CHECK(backFiles == files);

        // 剪贴板变化监听
        xgsystem::ClipboardWatcher watcher;
        XGT_CHECK(!watcher.Start(nullptr));
        std::atomic<int> changes{0};
        XGT_CHECK(watcher.Start([&] { ++changes; }));
        XGT_CHECK(watcher.Running());
        XGT_CHECK(xgsystem::SetClipboardText(L"watcher", &err));
        for (int i = 0; i < 60 && changes.load() == 0; ++i) Sleep(50);
        XGT_CHECK(changes.load() >= 1);
        watcher.Stop();
        XGT_CHECK(!watcher.Running());

        XGT_CHECK_MSG(xgsystem::ClearClipboard(&err), err.c_str());
        std::wstring empty;
        XGT_CHECK(!xgsystem::GetClipboardText(empty));
        XGT_CHECK(empty.empty());
    }
    if (hadOldText) {
        xgsystem::SetClipboardText(oldText);
    } else {
        xgsystem::ClearClipboard();
    }

    // 电源：计划枚举 + 防休眠；不触发锁屏/关机/睡眠
    {
        std::vector<xgsystem::PowerPlanInfo> plans;
        XGT_CHECK_MSG(xgsystem::ListPowerPlans(plans, &err), err.c_str());
        XGT_CHECK(!plans.empty());
        int activeCount = 0;
        for (const auto& plan : plans) {
            XGT_CHECK(!plan.id.empty());
            XGT_CHECK(!plan.name.empty());
            if (plan.active) ++activeCount;
        }
        XGT_CHECK(activeCount == 1);

        xgsystem::PowerPlanInfo active;
        XGT_CHECK_MSG(xgsystem::GetActivePowerPlan(active, &err), err.c_str());
        XGT_CHECK(active.active);
        XGT_CHECK(!active.id.empty());
        XGT_CHECK_MSG(xgsystem::SetActivePowerPlan(active.id, &err), err.c_str());

        XGT_CHECK(xgsystem::SetKeepAwake(true, true));
        XGT_CHECK(xgsystem::AllowSleep());

        XGT_CHECK(!xgsystem::SetActivePowerPlan(L"not-a-guid", &err));
        XGT_CHECK(!err.empty());
        XGT_CHECK(!xgsystem::ExecutePowerAction(static_cast<xgsystem::PowerAction>(99), &err));
    }

    // 显示配置：QueryDisplayConfig 枚举 + 模式列表；不改真实分辨率
    {
        std::vector<xgsystem::DisplayInfo> displays;
        XGT_CHECK_MSG(xgsystem::ListDisplays(displays, &err), err.c_str());
        XGT_CHECK(!displays.empty());
        bool hasPrimary = false;
        for (const auto& d : displays) {
            XGT_CHECK(!d.device.empty());
            XGT_CHECK(d.width > 0 && d.height > 0);
            XGT_CHECK(d.refreshHz > 0);
            if (d.primary) hasPrimary = true;
        }
        XGT_CHECK(hasPrimary);

        std::vector<xgsystem::DisplayMode> modes;
        XGT_CHECK_MSG(xgsystem::ListDisplayModes(displays[0].device, modes, &err), err.c_str());
        XGT_CHECK(!modes.empty());
        bool foundCurrent = false;
        for (const auto& m : modes) {
            XGT_CHECK(m.width > 0 && m.height > 0);
            if (m.width == displays[0].width && m.height == displays[0].height) foundCurrent = true;
        }
        XGT_CHECK(foundCurrent);

        xgsystem::DisplayMode bad;
        bad.width = 1;
        bad.height = 1;
        XGT_CHECK(!xgsystem::SetDisplayMode(displays[0].device, bad, &err));
        XGT_CHECK(!err.empty());
        XGT_CHECK(!xgsystem::SetDisplayMode(L"", bad, &err));
        XGT_CHECK(!xgsystem::SetPrimaryDisplay(L"", &err));
        XGT_CHECK(!xgsystem::SetPrimaryDisplay(L"\\\\.\\DISPLAY_NOPE", &err));
        XGT_CHECK(!err.empty());
    }

    XGT_FINISH("system");
}