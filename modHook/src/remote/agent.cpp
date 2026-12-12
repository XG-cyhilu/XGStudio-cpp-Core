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

// agent 侧：被注入到目标进程里执行，用本进程的内联 Hook 改目标函数，
// 再把计数/结果写回调用方给的参数块。只导出两个函数：
//   XghookRemoteInstall(LPVOID param)   -> 挂 Hook，*original 写进 param->trampoline
//   XghookRemoteUninstall(LPVOID param) -> 摘 Hook，释放 stub

#include "proto.h"

#include "xghook/xghook.h"

#include <windows.h>

#include <cstdio>
#include <cstring>

namespace {

constexpr size_t kMaxHooks = 8;
constexpr size_t kStubSize = 128;

SRWLOCK g_lock = SRWLOCK_INIT;

struct Entry {
    xghook::remote::Param* param;
    xghook::InlineHook* hook;
    void* stub;
    void* counter; // 只有 agent 自己分配的才算
};

Entry g_entries[kMaxHooks] = {};

Entry* Find(xghook::remote::Param* p) {
    for (Entry& e : g_entries) {
        if (e.param == p) return &e;
    }
    return nullptr;
}

Entry* FindFree() {
    for (Entry& e : g_entries) {
        if (!e.param) return &e;
    }
    return nullptr;
}

void Fail(xghook::remote::Param* p, int code, const char* what) {
    p->state = xghook::remote::kStateFailed;
    p->error = code;
    std::mbstowcs(p->message, what ? what : "unknown", 256);
    p->message[255] = 0;
}

#if defined(_M_X64) || defined(__x86_64__)
constexpr bool kX64 = true;
#else
constexpr bool kX64 = false;
#endif

// 生成 detour stub。count 模式要先等 flag 置位再放行（trampoline 地址在 Attach 之后才知道）。
//
// x64 计数：
//   cmp byte ptr [rip+flag], 0 ; je -8
//   pushfq; push rax; mov rax, counter; lock inc [rax]; pop rax; popfq
//   jmp [rip+0] -> trampoline
size_t BuildCountStub(uint8_t* code, uint64_t counter, uint64_t trampoline) {
    size_t off = 0;
    if (kX64) {
        code[off++] = 0x80; // cmp byte ptr [rip+disp32], 0
        code[off++] = 0x3D;
        const size_t dispPos = off;
        off += 4;
        code[off++] = 0x00;

        code[off++] = 0x74; // je 回跳到 offset 0（rel 从 je 末尾算：0 - 9 = -9）
        code[off++] = 0xF7;
        code[off++] = 0x9C; // pushfq
        code[off++] = 0x50; // push rax
        code[off++] = 0x48; // mov rax, imm64
        code[off++] = 0xB8;
        std::memcpy(code + off, &counter, 8);
        off += 8;
        code[off++] = 0xF0; // lock inc qword ptr [rax]
        code[off++] = 0x48;
        code[off++] = 0xFF;
        code[off++] = 0x00;
        code[off++] = 0x58; // pop rax
        code[off++] = 0x9D; // popfq

        code[off++] = 0xFF; // jmp qword ptr [rip+0]
        code[off++] = 0x25;
        code[off++] = 0;
        code[off++] = 0;
        code[off++] = 0;
        code[off++] = 0;
        std::memcpy(code + off, &trampoline, 8);
        off += 8;

        const size_t flagOff = off;
        code[off++] = 0x00;

        // cmp 指令长 7 字节（80 3D disp32 imm8），RIP 相对从指令末尾算
        int32_t disp = static_cast<int32_t>(flagOff) - 7;
        std::memcpy(code + dispPos, &disp, 4);
    } else {
        code[off++] = 0x80; // cmp byte ptr [disp32], 0
        code[off++] = 0x3D;
        const size_t dispPos = off;
        off += 4;
        code[off++] = 0x00;

        code[off++] = 0x74; // je 回跳到 offset 0（rel 从 je 末尾算：0 - 9 = -9）
        code[off++] = 0xF7;

        code[off++] = 0x9C; // pushfd
        code[off++] = 0x50; // push eax
        code[off++] = 0xB8; // mov eax, imm32
        uint32_t c32 = static_cast<uint32_t>(counter);
        std::memcpy(code + off, &c32, 4);
        off += 4;
        code[off++] = 0xF0; // lock inc dword ptr [eax]
        code[off++] = 0xFF;
        code[off++] = 0x00;
        code[off++] = 0x58; // pop eax
        code[off++] = 0x9D; // popfd

        code[off++] = 0xFF; // jmp dword ptr [imm32]
        code[off++] = 0x25;
        uint32_t t32 = static_cast<uint32_t>(trampoline);
        std::memcpy(code + off, &t32, 4);
        off += 4;

        const size_t flagOff = off;
        code[off++] = 0x00;

        uint32_t disp = static_cast<uint32_t>(flagOff) - 7;
        std::memcpy(code + dispPos, &disp, 4);
    }
    return off;
}

// 直接替换返回值；仍然计数，方便调用方知道被拦了多少次。
size_t BuildReturnStub(uint8_t* code, uint64_t counter, uint64_t value) {
    size_t off = 0;
    if (kX64) {
        code[off++] = 0x50; // push rax
        code[off++] = 0x48; // mov rax, counter
        code[off++] = 0xB8;
        std::memcpy(code + off, &counter, 8);
        off += 8;
        code[off++] = 0xF0; // lock inc qword ptr [rax]
        code[off++] = 0x48;
        code[off++] = 0xFF;
        code[off++] = 0x00;
        code[off++] = 0x58; // pop rax
        code[off++] = 0x48; // mov rax, value
        code[off++] = 0xB8;
        std::memcpy(code + off, &value, 8);
        off += 8;
        code[off++] = 0xC3; // ret
    } else {
        code[off++] = 0x50; // push eax
        code[off++] = 0xB8; // mov eax, counter
        uint32_t c32 = static_cast<uint32_t>(counter);
        std::memcpy(code + off, &c32, 4);
        off += 4;
        code[off++] = 0xF0; // lock inc dword ptr [eax]
        code[off++] = 0xFF;
        code[off++] = 0x00;
        code[off++] = 0x58; // pop eax
        code[off++] = 0xB8; // mov eax, value
        uint32_t v32 = static_cast<uint32_t>(value);
        std::memcpy(code + off, &v32, 4);
        off += 4;
        code[off++] = 0xC3; // ret
    }
    return off;
}

// count 模式下 trampoline 在 Attach 之后才有，先让 stub 在 flag 上自旋。
void PatchTrampolineAndOpen(uint8_t* stub, size_t used, uint64_t trampoline) {
    if (kX64) {
        std::memcpy(stub + used - 9, &trampoline, 8);
        stub[used - 1] = 0x01;
    } else {
        std::memcpy(stub + used - 5, &trampoline, 4);
        stub[used - 1] = 0x01;
    }
    FlushInstructionCache(GetCurrentProcess(), stub, used);
}

} // namespace

extern "C" __declspec(dllexport) DWORD WINAPI XghookRemoteInstall(LPVOID raw) {
    using namespace xghook::remote;
    Param* p = static_cast<Param*>(raw);
    if (!p || p->magic != kMagic || p->version != kVersion) return ERROR_INVALID_PARAMETER;

    AcquireSRWLockExclusive(&g_lock);
    Entry* e = FindFree();
    if (!e) {
        ReleaseSRWLockExclusive(&g_lock);
        Fail(p, ERROR_TOO_MANY_OPEN_FILES, "agent hook table is full");
        return ERROR_TOO_MANY_OPEN_FILES;
    }

    // 目标地址：要么调用方直接给，要么在目标进程里按模块 + 导出名找
    uint64_t target = p->targetAddr;
    if (!target) {
        HMODULE mod = GetModuleHandleW(p->module);
        if (!mod) mod = LoadLibraryW(p->module);
        if (!mod) {
            ReleaseSRWLockExclusive(&g_lock);
            Fail(p, static_cast<int>(GetLastError()), "target module is not loaded");
            return ERROR_MOD_NOT_FOUND;
        }
        FARPROC fn = GetProcAddress(mod, p->function);
        if (!fn) {
            ReleaseSRWLockExclusive(&g_lock);
            Fail(p, static_cast<int>(GetLastError()), "target export not found");
            return ERROR_PROC_NOT_FOUND;
        }
        target = reinterpret_cast<uint64_t>(fn);
    }
    p->targetAddr = target;

    uint64_t counter = p->counterAddr;
    void* ownCounter = nullptr;
    if (!counter) {
        ownCounter = VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!ownCounter) {
            ReleaseSRWLockExclusive(&g_lock);
            Fail(p, static_cast<int>(GetLastError()), "cannot allocate counter");
            return ERROR_NOT_ENOUGH_MEMORY;
        }
        counter = reinterpret_cast<uint64_t>(ownCounter);
        p->counterAddr = counter;
    }

    void* stub = VirtualAlloc(nullptr, kStubSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!stub) {
        if (ownCounter) VirtualFree(ownCounter, 0, MEM_RELEASE);
        ReleaseSRWLockExclusive(&g_lock);
        Fail(p, static_cast<int>(GetLastError()), "cannot allocate stub");
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    uint8_t* code = static_cast<uint8_t*>(stub);
    size_t used = (p->mode == kModeReturn) ? BuildReturnStub(code, counter, p->value)
                                           : BuildCountStub(code, counter, 0);
    FlushInstructionCache(GetCurrentProcess(), stub, used);

    xghook::InlineHook* hook = new xghook::InlineHook();
    void* tramp = nullptr;
    std::string err;
    if (!hook->Attach(reinterpret_cast<void*>(target), stub, &tramp, &err)) {
        delete hook;
        VirtualFree(stub, 0, MEM_RELEASE);
        if (ownCounter) VirtualFree(ownCounter, 0, MEM_RELEASE);
        ReleaseSRWLockExclusive(&g_lock);
        Fail(p, ERROR_INVALID_FUNCTION, err.empty() ? "inline hook failed" : err.c_str());
        return ERROR_INVALID_FUNCTION;
    }

    if (p->mode != kModeReturn) PatchTrampolineAndOpen(code, used, reinterpret_cast<uint64_t>(tramp));

    p->trampoline = reinterpret_cast<uint64_t>(tramp);
    p->stubAddr = reinterpret_cast<uint64_t>(stub);
    p->state = kStateInstalled;
    p->error = 0;

    e->param = p;
    e->hook = hook;
    e->stub = stub;
    e->counter = ownCounter;
    ReleaseSRWLockExclusive(&g_lock);
    return ERROR_SUCCESS;
}

extern "C" __declspec(dllexport) DWORD WINAPI XghookRemoteUninstall(LPVOID raw) {
    using namespace xghook::remote;
    Param* p = static_cast<Param*>(raw);
    if (!p || p->magic != kMagic || p->version != kVersion) return ERROR_INVALID_PARAMETER;

    AcquireSRWLockExclusive(&g_lock);
    Entry* e = Find(p);
    if (!e) {
        ReleaseSRWLockExclusive(&g_lock);
        Fail(p, ERROR_NOT_FOUND, "hook is not installed in this process");
        return ERROR_NOT_FOUND;
    }

    std::string err;
    // 先 Disable 恢复目标函数原始字节（trampoline 仍有效），等 stub 里的在途调用走完再析构。
    // 直接 Detach 会立刻 VirtualFree trampoline，此刻正跑在 stub 里的线程一跳就踩空。
    bool ok = e->hook->Disable(&err);
    Sleep(50);
    delete e->hook;
    if (e->stub) VirtualFree(e->stub, 0, MEM_RELEASE);
    if (e->counter) VirtualFree(e->counter, 0, MEM_RELEASE);
    e->param = nullptr;
    e->hook = nullptr;
    e->stub = nullptr;
    e->counter = nullptr;
    ReleaseSRWLockExclusive(&g_lock);

    if (!ok) {
        Fail(p, ERROR_INVALID_FUNCTION, err.empty() ? "detach failed" : err.c_str());
        return ERROR_INVALID_FUNCTION;
    }
    p->state = kStateDetached;
    p->error = 0;
    return ERROR_SUCCESS;
}
