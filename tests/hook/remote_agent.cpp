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

// agent 的单测：在本进程里直接调用 xghook_remote.dll 的两个导出，不注入。
// 这样 stub 生成 / trampoline / 卸载顺序的问题不用跨进程就能复现。

#include "xghook/xghook.h"

#include "../test_util.h"

#include "../../modHook/src/remote/proto.h"

#include <windows.h>

#include <cstdio>
#include <string>

#ifndef XGT_REMOTE_DLL
#error "XGT_REMOTE_DLL must point at xghook_remote.dll"
#endif

namespace {

// GCC 会对常量实参克隆一份 .constprop 副本，调用就绕开原函数了，必须 noclone。
#if defined(_MSC_VER)
#define XGT_NOINLINE __declspec(noinline)
#define XGT_NOCLONE
#else
#define XGT_NOINLINE __attribute__((noinline))
#define XGT_NOCLONE __attribute__((noclone))
#endif

volatile int g_bias = 0;

XGT_NOINLINE XGT_NOCLONE int LocalTarget(int a, int b) {
    const int bias = g_bias;
    volatile int v[8] = {a + bias, b, a + b, a - b, a * b, a ^ b, a | b, a & b};
    int s = 0;
    for (int i = 0; i < 8; ++i) s += v[i];
    return s;
}

XGT_NOINLINE XGT_NOCLONE int OtherTarget(int a) { return a * 3 + 1; }

using Fn = DWORD(WINAPI*)(LPVOID);

uint64_t ReadU64(uint64_t addr) {
    return *reinterpret_cast<volatile uint64_t*>(static_cast<uintptr_t>(addr));
}

volatile LONG g_stop = 0;
volatile LONG64 g_hits = 0;
volatile LONG g_exc = 0;

#if defined(_MSC_VER)
volatile ULONGLONG g_excAddr = 0;

LONG RecordExc(EXCEPTION_POINTERS* ep) {
    if (ep && ep->ExceptionRecord) {
        g_exc = static_cast<LONG>(ep->ExceptionRecord->ExceptionCode);
        g_excAddr = reinterpret_cast<ULONGLONG>(ep->ExceptionRecord->ExceptionAddress);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

// 另一个线程持续调用，用来复现"改字节时有人正跑在函数里"的竞争
DWORD WINAPI Hammer(LPVOID param) {
    auto* fn = reinterpret_cast<int (*)(int, int)>(param);
#if defined(_MSC_VER)
    __try {
        while (!g_stop) {
            if (fn(1, 2) == 13) ++g_hits;
        }
    } __except (RecordExc(GetExceptionInformation())) {
    }
#else
    // MinGW 没有 MSVC 的 __try/__except；被挂坏的话进程会直接挂，测试靠退出码发现
    while (!g_stop) {
        if (fn(1, 2) == 13) ++g_hits;
    }
#endif
    return 0;
}

} // namespace

int main() {
    HMODULE dll = LoadLibraryW(L"" XGT_REMOTE_DLL);
    if (!dll) {
        printf("cannot load agent dll (0x%08lx)\n", static_cast<unsigned long>(GetLastError()));
        return 1;
    }
    auto install = reinterpret_cast<Fn>(
        GetProcAddress(dll, "XghookRemoteInstall"));
    auto uninstall = reinterpret_cast<Fn>(
        GetProcAddress(dll, "XghookRemoteUninstall"));
    XGT_CHECK(install != nullptr);
    XGT_CHECK(uninstall != nullptr);
    if (!install || !uninstall) XGT_FINISH("hook_remote_agent");

    using xghook::remote::Param;

    // ---------- 计数模式 ----------
    {
        Param p{};
        p.magic = xghook::remote::kMagic;
        p.version = xghook::remote::kVersion;
        p.mode = xghook::remote::kModeCount;
        p.targetAddr = reinterpret_cast<uint64_t>(&LocalTarget);

        const DWORD rc = install(&p);
        XGT_CHECK(rc == ERROR_SUCCESS);
        XGT_CHECK(p.state == xghook::remote::kStateInstalled);
        XGT_CHECK(p.counterAddr != 0);
        XGT_CHECK(p.trampoline != 0);

        for (int i = 0; i < 100; ++i) {
            const int r = LocalTarget(1, 2);
            XGT_CHECK(r == 13);
        }
        XGT_CHECK(ReadU64(p.counterAddr) == 100);

        const DWORD rc2 = uninstall(&p);
        XGT_CHECK(rc2 == ERROR_SUCCESS);
        XGT_CHECK(p.state == xghook::remote::kStateDetached);
        XGT_CHECK(LocalTarget(1, 2) == 13);
    }

    // ---------- 并发：另一个线程狂调，主线程挂/摘（跨进程那条路径的同款竞争） ----------
    {
        g_stop = 0;
        g_hits = 0;
        HANDLE th = CreateThread(nullptr, 0, Hammer, reinterpret_cast<LPVOID>(&LocalTarget), 0,
                                 nullptr);
        Sleep(30);

        Param p{};
        p.magic = xghook::remote::kMagic;
        p.version = xghook::remote::kVersion;
        p.mode = xghook::remote::kModeCount;
        p.targetAddr = reinterpret_cast<uint64_t>(&LocalTarget);

        XGT_CHECK(install(&p) == ERROR_SUCCESS);
        Sleep(200);
        const uint64_t c = ReadU64(p.counterAddr);
        XGT_CHECK(c > 0);
        XGT_CHECK(uninstall(&p) == ERROR_SUCCESS);
        Sleep(50);

        g_stop = 1;
        WaitForSingleObject(th, 5000);
        CloseHandle(th);
        // 挂/摘期间被挂钩的线程不能炸
        XGT_CHECK(g_exc == 0);
        XGT_CHECK(g_hits > 0);    }

    // ---------- 改返回值 ----------
    {
        Param p{};
        p.magic = xghook::remote::kMagic;
        p.version = xghook::remote::kVersion;
        p.mode = xghook::remote::kModeReturn;
        p.targetAddr = reinterpret_cast<uint64_t>(&OtherTarget);
        p.value = 4242;

        XGT_CHECK(install(&p) == ERROR_SUCCESS);
        XGT_CHECK(p.state == xghook::remote::kStateInstalled);

        XGT_CHECK(OtherTarget(5) == 4242);
        XGT_CHECK(OtherTarget(7) == 4242);
        XGT_CHECK(ReadU64(p.counterAddr) == 2);

        XGT_CHECK(uninstall(&p) == ERROR_SUCCESS);
        // 换个参数，避免编译器把前面 Pure 函数的调用结果复用
        XGT_CHECK(OtherTarget(6) == 19);
    }

    // ---------- 错误路径 ----------
    {
        Param p{};
        p.magic = 0x12345678;
        p.version = xghook::remote::kVersion;
        XGT_CHECK(install(&p) == ERROR_INVALID_PARAMETER);

        p.magic = xghook::remote::kMagic;
        p.version = 99;
        XGT_CHECK(install(&p) == ERROR_INVALID_PARAMETER);

        p.magic = xghook::remote::kMagic;
        p.version = xghook::remote::kVersion;
        p.module; // 留空 -> 按 module 查会失败
        p.targetAddr = 0;
        XGT_CHECK(install(&p) == ERROR_MOD_NOT_FOUND);

        // 没装过就卸
        Param q{};
        q.magic = xghook::remote::kMagic;
        q.version = xghook::remote::kVersion;
        XGT_CHECK(uninstall(&q) == ERROR_NOT_FOUND);
    }

    FreeLibrary(dll);
    XGT_FINISH("hook_remote_agent");
}
