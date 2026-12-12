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

// 被远程 Hook 的目标进程：不停地调用导出函数 XgtAdd，把结果写进共享内存。
// 名字用 "Local\" 前缀，只有同会话同用户的测试进程能打开。

#include "remote_shared.h"

#include <windows.h>

#include <cstdio>
#include <cwchar>

namespace {

volatile int g_bias = 0;

#if defined(_MSC_VER)
LONG Record(EXCEPTION_POINTERS* ep, XgtShared* sh) {
    if (ep && ep->ExceptionRecord) {
        sh->excCode = ep->ExceptionRecord->ExceptionCode;
        sh->excAddr = reinterpret_cast<uint64_t>(ep->ExceptionRecord->ExceptionAddress);
        if (ep->ExceptionRecord->NumberParameters > 0) {
            sh->excInfo0 = ep->ExceptionRecord->ExceptionInformation[0];
        }
        if (ep->ExceptionRecord->NumberParameters > 1) {
            sh->excInfo1 = ep->ExceptionRecord->ExceptionInformation[1];
        }
        sh->last = -1;
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

} // namespace

// GCC 会给常量实参生成 .constprop 克隆，内部调用就不走导出符号了，必须 noclone。
#if defined(_MSC_VER)
#define XGT_TARGET_ATTR __declspec(noinline) __declspec(dllexport)
#else
#define XGT_TARGET_ATTR __attribute__((noinline, noclone)) __declspec(dllexport)
#endif

// 导出给外部按名字找；prologue 里有一条 rip 相对的全局读取，顺便验证 trampoline 重定位。
extern "C" XGT_TARGET_ATTR int XgtAdd(int a, int b) {
    const int bias = g_bias;
    volatile int v[8] = {a + bias, b, a + b, a - b, a * b, a ^ b, a | b, a & b};
    int s = 0;
    for (int i = 0; i < 8; ++i) s += v[i];
    return s;
}

int main() {
    const DWORD pid = GetCurrentProcessId();

    wchar_t shmName[64] = {};
    std::swprintf(shmName, 64, L"Local\\xgt_hook_shm_%lu", static_cast<unsigned long>(pid));
    wchar_t stopName[64] = {};
    std::swprintf(stopName, 64, L"Local\\xgt_hook_stop_%lu", static_cast<unsigned long>(pid));

    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, shmName);
    if (!map) return 2;
    auto* sh = static_cast<XgtShared*>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(XgtShared)));
    if (!sh) return 3;

    sh->pid = pid;
    sh->calls = 0;
    sh->sum = 0;
    sh->last = 0;
    sh->magic = XGT_SHARED_MAGIC; // 最后写，测试不会读到半成品

    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, stopName);
    if (!stop) return 4;

    while (WaitForSingleObject(stop, 3) == WAIT_TIMEOUT) {
#if defined(_MSC_VER)
        __try {
            const int r = XgtAdd(1, 2);
            sh->last = r;
            sh->sum += r;
            ++sh->calls;
        } __except (Record(GetExceptionInformation(), sh)) {
            break;
        }
#else
        // MinGW 没有 MSVC 的 __try/__except，被挂坏时直接让进程退出，测试靠退出码发现
        const int r = XgtAdd(1, 2);
        sh->last = r;
        sh->sum += r;
        ++sh->calls;
#endif
    }
    return 0;
}
