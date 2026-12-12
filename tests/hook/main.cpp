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

#include "xghook/xghook.h"

#include "../test_util.h"

#include <windows.h>

namespace {

#if defined(_MSC_VER)
#define XGT_NOINLINE __declspec(noinline)
// GCC 在 -O2 下会为常量参数克隆一份 constprop 副本，调用会绕开原名函数
#define XGT_NOCLONE
#else
#define XGT_NOINLINE __attribute__((noinline))
#define XGT_NOCLONE __attribute__((noclone))
#endif

// 纯函数，开头有足够多可搬迁的指令（x64 需要 14 字节）。
// g_bias 是 volatile，防止编译器把 Target(7,3) 直接算成常量。
volatile int g_bias = 0;

XGT_NOINLINE XGT_NOCLONE int Target(int a, int b) {
    int bias = g_bias;
    volatile int v[8] = {a + bias, b, a + b, a - b, a * b, a ^ b, a | b, a & b};
    int s = 0;
    for (int i = 0; i < 8; ++i) s += v[i];
    return s;
}

int (*g_orig)(int, int) = nullptr;
int g_calls = 0;

XGT_NOINLINE int Detour(int a, int b) {
    ++g_calls;
    return g_orig(a, b) + 1000;
}

DWORD WINAPI FakePid() {
    return 4242;
}

} // namespace

int main() {
    std::string err;
    const int expected = Target(7, 3);

    xghook::InlineHook hook;
    XGT_CHECK(!hook.Attached());
    XGT_CHECK(!hook.Attach(nullptr, reinterpret_cast<void*>(&Detour), nullptr, &err));
    XGT_CHECK(!err.empty());

    err.clear();
    XGT_CHECK_MSG(hook.Attach(reinterpret_cast<void*>(&Target), reinterpret_cast<void*>(&Detour),
                              reinterpret_cast<void**>(&g_orig), &err), err.c_str());
    XGT_CHECK(hook.Attached());
    XGT_CHECK(hook.Enabled());
    XGT_CHECK(hook.Target() == reinterpret_cast<void*>(&Target));
    XGT_CHECK(hook.Trampoline() != nullptr);
    XGT_CHECK(g_orig != nullptr);

    XGT_CHECK(Target(7, 3) == expected + 1000);
    XGT_CHECK(g_calls == 1);
    XGT_CHECK(g_orig(7, 3) == expected);

    XGT_CHECK(hook.Disable(&err));
    XGT_CHECK(!hook.Enabled());
    XGT_CHECK(Target(7, 3) == expected);
    XGT_CHECK(g_calls == 1);

    XGT_CHECK(hook.Enable(&err));
    XGT_CHECK(Target(7, 3) == expected + 1000);
    XGT_CHECK(g_calls == 2);

    XGT_CHECK(hook.Detach(&err));
    XGT_CHECK(!hook.Attached());
    XGT_CHECK(hook.Trampoline() == nullptr);
    XGT_CHECK(Target(7, 3) == expected);

    // 可重复 Detach，也可再次 Attach
    XGT_CHECK(hook.Detach());
    XGT_CHECK_MSG(hook.Attach(reinterpret_cast<void*>(&Target), reinterpret_cast<void*>(&Detour),
                              reinterpret_cast<void**>(&g_orig), &err), err.c_str());
    XGT_CHECK(Target(7, 3) == expected + 1000);
    hook.Detach();
    XGT_CHECK(Target(7, 3) == expected);

    // ---------- IAT ----------
    err.clear();
    xghook::IatHook iat;
    void* pidOrig = nullptr;
    XGT_CHECK_MSG(iat.Attach(GetModuleHandleW(nullptr), "KERNEL32.dll", "GetCurrentProcessId",
                             reinterpret_cast<void*>(&FakePid), &pidOrig, &err), err.c_str());
    XGT_CHECK(iat.Attached());
    XGT_CHECK(iat.Slot() != nullptr);
    XGT_CHECK(pidOrig != nullptr);
    XGT_CHECK(GetCurrentProcessId() == 4242);

    // 直接读槽位，避免编译器把 GetCurrentProcessId() 当常量缓存
    using PidFn = DWORD(WINAPI*)();
    void** slot = iat.Slot();
    XGT_CHECK(*slot == reinterpret_cast<void*>(&FakePid));
    XGT_CHECK(reinterpret_cast<PidFn>(*slot)() == 4242);

    XGT_CHECK(iat.Disable(&err));
    XGT_CHECK(!iat.Enabled());
    XGT_CHECK(*slot == pidOrig);
    XGT_CHECK(reinterpret_cast<PidFn>(*slot)() != 4242);

    XGT_CHECK(iat.Enable(&err));
    XGT_CHECK(*slot == reinterpret_cast<void*>(&FakePid));
    XGT_CHECK(reinterpret_cast<PidFn>(*slot)() == 4242);

    XGT_CHECK(iat.Detach(&err));
    XGT_CHECK(!iat.Attached());
    XGT_CHECK(iat.Slot() == nullptr);
    XGT_CHECK(*slot == pidOrig);

    // 不存在的导入：应失败并带原因
    err.clear();
    XGT_CHECK(!iat.Attach(GetModuleHandleW(nullptr), "KERNEL32.dll", "NoSuchFunctionXgHook",
                          reinterpret_cast<void*>(&FakePid), nullptr, &err));
    XGT_CHECK(!err.empty());

    XGT_FINISH("hook");
}
