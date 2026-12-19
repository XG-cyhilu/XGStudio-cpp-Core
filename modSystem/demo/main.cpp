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

// 把当前机器的外观/显示/电源状态、剪贴板与电源计划打一遍。

#include <xgsystem/xgsystem.h>

#include <cstdio>

namespace {

const char* ModeName(xgsystem::Mode m) {
    switch (m) {
    case xgsystem::Mode::Light:
        return "light";
    case xgsystem::Mode::Dark:
        return "dark";
    default:
        return "unknown";
    }
}

} // namespace

int wmain() {
    xgsystem::Snapshot s = xgsystem::GetSnapshot();

    std::printf("apps=%s system=%s highContrast=%d transparency=%d\n", ModeName(s.apps),
                ModeName(s.system), s.highContrast ? 1 : 0, s.transparency ? 1 : 0);
    if (s.accent.valid) {
        std::printf("accent=#%02X%02X%02X colorization=#%02X%02X%02X a=%u\n", s.accent.accent.r,
                    s.accent.accent.g, s.accent.accent.b, s.accent.colorization.r,
                    s.accent.colorization.g, s.accent.colorization.b, s.accent.colorization.a);
    } else {
        std::printf("accent=unavailable\n");
    }
    std::printf("dpi=%u scale=%.2f monitors=%zu\n", s.systemDpi, s.systemScale, s.monitors.size());

    for (const auto& m : s.monitors) {
        std::printf("  %ls %ls %dx%d at (%d,%d) work %dx%d dpi=%u scale=%.2f%s\n", m.device.c_str(),
                    m.description.c_str(), m.bounds.Width(), m.bounds.Height(), m.bounds.left,
                    m.bounds.top, m.work.Width(), m.work.Height(), m.dpi, m.scale,
                    m.primary ? " primary" : "");
    }

    if (s.power.present) {
        std::printf("battery=%d%% ac=%d charging=%d left=%ds\n", s.power.percent,
                    s.power.acOnline ? 1 : 0, s.power.charging ? 1 : 0, s.power.secondsLeft);
    } else {
        std::printf("battery=not present\n");
    }

    std::string err;
    std::vector<xgsystem::DisplayInfo> displays;
    if (xgsystem::ListDisplays(displays, &err)) {
        for (const auto& d : displays) {
            std::printf("display %ls %ls %dx%d @%uHz at (%d,%d)%s\n", d.device.c_str(),
                        d.friendlyName.c_str(), d.width, d.height, d.refreshHz, d.x, d.y,
                        d.primary ? " primary" : "");
            std::vector<xgsystem::DisplayMode> modes;
            if (xgsystem::ListDisplayModes(d.device, modes, &err) && !modes.empty()) {
                std::printf("  modes=%zu first=%dx%d@%uHz\n", modes.size(), modes.front().width,
                            modes.front().height, modes.front().refreshHz);
            }
        }
    } else {
        std::printf("displays: %s\n", err.c_str());
    }

    std::wstring text;
    if (xgsystem::GetClipboardText(text, &err)) {
        std::printf("clipboard text length=%zu\n", text.size());
    } else {
        std::printf("clipboard text: %s\n", err.c_str());
    }

    std::vector<xgsystem::PowerPlanInfo> plans;
    if (xgsystem::ListPowerPlans(plans, &err)) {
        for (const auto& p : plans) std::printf("power plan %ls%s\n", p.name.c_str(), p.active ? " (active)" : "");
    } else {
        std::printf("power plans: %s\n", err.c_str());
    }
    return 0;
}