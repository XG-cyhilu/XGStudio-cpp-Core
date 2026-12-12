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

// 只读校验：取值都在合法范围里，枚举出来的显示器和系统状态对得上。
// 不写注册表、不改主题，所以可以在无交互桌面的 CI 上跑。

#include <xgsystheme/xgsystheme.h>

#include "../test_util.h"

#include <atomic>
#include <chrono>
#include <thread>

int main() {
    xgsystheme::Snapshot s = xgsystheme::GetSnapshot();

    // 深浅色只可能是 Light / Dark / Unknown
    auto validMode = [](xgsystheme::Mode m) {
        return m == xgsystheme::Mode::Light || m == xgsystheme::Mode::Dark ||
               m == xgsystheme::Mode::Unknown;
    };
    XGT_CHECK(validMode(s.apps));
    XGT_CHECK(validMode(s.system));
    XGT_CHECK(s.apps == xgsystheme::AppsMode());
    XGT_CHECK(s.system == xgsystheme::SystemMode());

    // DPI：正常在 96~480，缩放和 DPI 一致
    XGT_CHECK(s.systemDpi >= 72 && s.systemDpi <= 768);
    XGT_CHECK(s.systemScale > 0.5 && s.systemScale < 8.0);
    XGT_CHECK(s.systemDpi == xgsystheme::SystemDpi());
    XGT_CHECK(s.systemScale == xgsystheme::SystemScale());

    // 强调色：读到了就必须是合法 alpha，读不到也不能崩
    if (s.accent.valid) {
        XGT_CHECK(s.accent.accent.a == 255 || s.accent.accent.a == 0);
    }
    XGT_CHECK(s.accent.valid == xgsystheme::GetAccentColor().valid);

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
    const xgsystheme::PowerStatus p = xgsystheme::Battery();
    XGT_CHECK(p.present == s.power.present);
    if (!p.present) {
        XGT_CHECK(p.percent == -1);
    } else {
        XGT_CHECK(p.percent >= 0 && p.percent <= 100);
    }

    // 高对比度与透明效果只是开关，取两次结果一致
    XGT_CHECK(xgsystheme::HighContrast() == s.highContrast);
    XGT_CHECK(xgsystheme::TransparencyEnabled() == s.transparency);

    // 窗口缩放：传空句柄退回系统缩放
    XGT_CHECK(xgsystheme::ScaleForWindow(nullptr) == xgsystheme::SystemScale());

    // 监视窗口：起来、能手动催一次、能停掉
    {
        xgsystheme::ThemeWatcher watcher;
        XGT_CHECK(!watcher.Start(nullptr));

        std::atomic<int> hits{0};
        std::atomic<bool> snapshotOk{false};
        XGT_CHECK(watcher.Start([&](const xgsystheme::Snapshot& s) {
            ++hits;
            if (s.systemDpi >= 72 && !s.monitors.empty()) snapshotOk = true;
        }));
        XGT_CHECK(watcher.Running());

        watcher.RequestRefresh();
        for (int i = 0; i < 40 && hits.load() == 0; ++i) Sleep(50);
        XGT_CHECK(hits.load() >= 1);
        XGT_CHECK(snapshotOk.load());

        // 系统广播也走一遍（CI 上不保证有人转发，只确认不会崩）
        DWORD_PTR ignored = 0;
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                            reinterpret_cast<LPARAM>(L"ImmersiveColorSet"), SMTO_ABORTIFHUNG, 500,
                            &ignored);

        watcher.Stop();
        XGT_CHECK(!watcher.Running());
    }

    XGT_FINISH("systheme");
}
