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

// 被注入到各个 GUI 进程里的高级鼠标钩子。只看共享内存里的名单和键盘修饰键状态。
// 注意：WH_MOUSE 的 lParam 是 MOUSEHOOKSTRUCT，没有"这是注入事件"的标志，
// 这里不做注入判断；X 键（WM_XBUTTONDOWN/UP）的 XBUTTON1/2 在 wParam 的高字里。

#include "mouse_filter.h"
#include "mouse_proto.h"

#include <windows.h>

namespace {

xghook::detail::MouseFilter g_filter;
xghook::mouse::Config* g_cfg = nullptr;
uint32_t g_seenVersion = 0;
unsigned g_tries = 0;

// 懒打开共享内存；失败后每 20 次调用才重试一次，避免反复 OpenFileMapping
xghook::mouse::Config* Config() {
    if (g_cfg) return g_cfg;
    if (g_tries++ % 20u != 0u) return nullptr;
    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, xghook::mouse::kMappingName);
    if (!map) return nullptr;
    g_cfg = static_cast<xghook::mouse::Config*>(
        MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(xghook::mouse::Config)));
    CloseHandle(map);
    return g_cfg;
}

} // namespace

extern "C" __declspec(dllexport) LRESULT CALLBACK XghookMouseProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        xghook::mouse::Config* cfg = Config();
        if (cfg && cfg->magic == xghook::mouse::kMagic && cfg->enabled) {
            if (cfg->version != g_seenVersion) {
                g_filter.SetBlocked(cfg->buttons, cfg->buttonCount);
                g_seenVersion = cfg->version;
            }
            const unsigned msg = static_cast<unsigned>(wp);
            const unsigned xbutton = HIWORD(wp);
            const int b = xghook::detail::MouseFilter::ButtonFromMessage(msg, xbutton);
            if (b >= 0) {
                xghook::detail::MouseDecision d;
                if (xghook::detail::MouseFilter::IsDownMessage(msg)) {
                    d = g_filter.OnDown(b, xghook::detail::MouseFilter::ModifiersDown());
                } else {
                    d = g_filter.OnUp(b);
                }
                if (d.swallow) return 1;
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_DETACH) {
        g_filter.Reset();
        if (g_cfg) {
            UnmapViewOfFile(g_cfg);
            g_cfg = nullptr;
        }
    }
    return TRUE;
}