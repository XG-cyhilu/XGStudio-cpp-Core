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

// XGHOOK 示例：先钩自己的函数，再钩本进程导入表里的 GetCurrentProcessId。

#include <xghook/xghook.h>

#include <windows.h>

#include <cstdio>

namespace {

#if defined(_MSC_VER)
#define XGDEMO_NOINLINE __declspec(noinline)
#else
#define XGDEMO_NOINLINE __attribute__((noinline))
#endif

volatile int g_sink = 0;

XGDEMO_NOINLINE int Add(int a, int b) {
    g_sink += a;
    return a + b + g_sink;
}

int (*g_addOrig)(int, int) = nullptr;
int g_addCalls = 0;

XGDEMO_NOINLINE int AddDetour(int a, int b) {
    ++g_addCalls;
    std::printf("  [inline] Add(%d, %d)\n", a, b);
    return g_addOrig(a, b) + 1000;
}

DWORD(WINAPI* g_pidOrig)() = nullptr;
int g_pidCalls = 0;

DWORD WINAPI PidDetour() {
    ++g_pidCalls;
    return 4242;
}

} // namespace

int wmain() {
    std::printf("inline 前：Add(2,3) = %d\n", Add(2, 3));

    xghook::InlineHook inlineHook;
    std::string err;
    if (!inlineHook.Attach(reinterpret_cast<void*>(&Add), reinterpret_cast<void*>(&AddDetour),
                           reinterpret_cast<void**>(&g_addOrig), &err)) {
        std::printf("inline Attach 失败：%s\n", err.c_str());
        return 1;
    }
    int hooked = Add(2, 3);
    std::printf("inline 后：Add(2,3) = %d（detour 次数 %d）\n", hooked, g_addCalls);
    std::printf("trampoline 直调：%d\n", g_addOrig(2, 3));
    inlineHook.Detach();
    std::printf("Detach 后：Add(2,3) = %d\n", Add(2, 3));

    xghook::IatHook iatHook;
    if (!iatHook.Attach(GetModuleHandleW(nullptr), "KERNEL32.dll", "GetCurrentProcessId",
                        reinterpret_cast<void*>(&PidDetour), reinterpret_cast<void**>(&g_pidOrig), &err)) {
        std::printf("IAT Attach 失败：%s\n", err.c_str());
        return 1;
    }
    DWORD pid = GetCurrentProcessId();
    std::printf("IAT 后：GetCurrentProcessId() = %lu（调用 %d 次）\n",
                static_cast<unsigned long>(pid), g_pidCalls);
    iatHook.Detach();
    std::printf("IAT Detach 后：GetCurrentProcessId() = %lu\n",
                static_cast<unsigned long>(GetCurrentProcessId()));
    return 0;
}
