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

// 被注入到各个 GUI 进程里的高级键盘钩子。只依赖共享内存里的名单，不做任何本地判断之外的事。
// 注意：WH_KEYBOARD 的 lParam 没有"这是注入事件"的标志，所以这里不补发按键，修饰键也不拦。

#include "keyboard_filter.h"
#include "kbd_proto.h"

#include <windows.h>

namespace {

xghook::detail::KeyFilter g_filter;
xghook::kbd::Config* g_cfg = nullptr;
uint32_t g_seenVersion = 0;
unsigned g_tries = 0;

// 懒打开共享内存；失败后每 20 次调用才重试一次，避免反复 OpenFileMapping
xghook::kbd::Config* Config() {
    if (g_cfg) return g_cfg;
    if (g_tries++ % 20u != 0u) return nullptr;
    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, xghook::kbd::kMappingName);
    if (!map) return nullptr;
    g_cfg = static_cast<xghook::kbd::Config*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(xghook::kbd::Config)));
    CloseHandle(map);
    return g_cfg;
}

} // namespace

extern "C" __declspec(dllexport) LRESULT CALLBACK XghookKbdProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        xghook::kbd::Config* cfg = Config();
        if (cfg && cfg->magic == xghook::kbd::kMagic && cfg->enabled) {
            if (cfg->version != g_seenVersion) {
                g_filter.SetBlocked(cfg->keys, cfg->keyCount);
                g_filter.SetDeferModifiers(false);
                g_seenVersion = cfg->version;
            }
            const bool down = (lp & (1u << 31)) == 0;
            const int vk = static_cast<int>(wp);
            const xghook::detail::KeyDecision d = down ? g_filter.OnDown(vk) : g_filter.OnUp(vk);
            if (d.swallow) return 1;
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
