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

// 跨进程 Hook 的端到端测试：启动 xgt_hook_target.exe，注入 agent，改它的 XgtAdd，
// 再通过共享内存观察目标进程的实际行为（返回值、累加和）。

#include "xghook/xghook.h"

#include "../test_util.h"

#include "remote_shared.h"

#include <windows.h>

#include <cstdio>
#include <string>

#ifndef XGT_REMOTE_DLL
#error "XGT_REMOTE_DLL must point at xghook_remote.dll"
#endif
#ifndef XGT_REMOTE_TARGET
#error "XGT_REMOTE_TARGET must point at xgt_hook_target.exe"
#endif

namespace {

constexpr int64_t kNormalReturn = 13; // XgtAdd(1, 2) 的原始结果

bool WaitFor(volatile uint64_t& field, uint64_t atLeast, int ms) {
    for (int i = 0; i < ms / 10; ++i) {
        if (field >= atLeast) return true;
        Sleep(10);
    }
    return field >= atLeast;
}

struct Target {
    PROCESS_INFORMATION pi{};
    HANDLE map = nullptr;
    XgtShared* sh = nullptr;

    bool Start() {
        std::wstring cmd = L"\"" XGT_REMOTE_TARGET L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                            &pi)) {
            return false;
        }

        wchar_t name[64] = {};
        std::swprintf(name, 64, L"Local\\xgt_hook_shm_%lu",
                      static_cast<unsigned long>(pi.dwProcessId));

        for (int i = 0; i < 200 && !sh; ++i) {
            HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
            if (m) {
                auto* v = static_cast<XgtShared*>(
                    MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(XgtShared)));
                if (v && v->magic == XGT_SHARED_MAGIC && v->pid == pi.dwProcessId) {
                    map = m;
                    sh = v;
                } else {
                    if (v) UnmapViewOfFile(v);
                    CloseHandle(m);
                }
            }
            if (!sh) Sleep(20);
        }
        return sh != nullptr;
    }

    void Stop() {
        wchar_t name[64] = {};
        std::swprintf(name, 64, L"Local\\xgt_hook_stop_%lu",
                      static_cast<unsigned long>(pi.dwProcessId));
        HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
        if (ev) {
            SetEvent(ev);
            CloseHandle(ev);
        }
        WaitForSingleObject(pi.hProcess, 5000);
        if (sh) UnmapViewOfFile(sh);
        if (map) CloseHandle(map);
        if (pi.hThread) CloseHandle(pi.hThread);
        if (pi.hProcess) CloseHandle(pi.hProcess);
    }
};

} // namespace

int main() {
    Target t;
    if (!t.Start()) {
        printf("cannot start target process\n");
        return 1;
    }
    XGT_CHECK(t.sh != nullptr);
    XGT_CHECK(WaitFor(t.sh->calls, 5, 3000));
    XGT_CHECK(t.sh->last == kNormalReturn);

    const std::wstring dll = L"" XGT_REMOTE_DLL;
    const DWORD pid = t.pi.dwProcessId;
    std::string err;

    // ---------- 失败路径 ----------
    {
        xghook::RemoteHook bad;
        XGT_CHECK(!bad.Attach(0, dll, "xgt_hook_target.exe", "XgtAdd",
                              xghook::RemoteMode::Count, 0, &err));
        err.clear();
        XGT_CHECK(!bad.Attach(pid, dll, "no_such_module_xyz.dll", "XgtAdd",
                              xghook::RemoteMode::Count, 0, &err));
        XGT_CHECK(err.find("module") != std::string::npos);
        err.clear();
        XGT_CHECK(!bad.Attach(pid, dll, "xgt_hook_target.exe", "NoSuchExport",
                              xghook::RemoteMode::Count, 0, &err));
        XGT_CHECK(err.find("export") != std::string::npos);
        err.clear();
        XGT_CHECK(!bad.AttachAddress(pid, dll, 0, xghook::RemoteMode::Count, 0, &err));
        XGT_CHECK(!bad.Attached());
    }

    // ---------- 计数模式：透传 ----------
    uint64_t targetAddr = 0;
    {
        xghook::RemoteHook hook;
        XGT_CHECK_MSG(hook.Attach(pid, dll, "xgt_hook_target.exe", "XgtAdd",
                                  xghook::RemoteMode::Count, 0, &err), err.c_str());
        XGT_CHECK(hook.Attached());
        XGT_CHECK(hook.ProcessId() == pid);
        targetAddr = hook.TargetAddress();
        XGT_CHECK(targetAddr != 0);

        Sleep(250);
        DWORD ec = 0;
        GetExitCodeProcess(t.pi.hProcess, &ec);
        // 目标进程必须还活着，异常现场（如果挂了）也算一条失败
        XGT_CHECK(ec == STILL_ACTIVE);
        XGT_CHECK(t.sh->excCode == 0);
        const uint64_t c1 = hook.Calls();
        Sleep(150);
        const uint64_t c2 = hook.Calls();
        XGT_CHECK(c1 > 0);
        XGT_CHECK(c2 > c1);

        // 透传：返回值没变
        XGT_CHECK(t.sh->last == kNormalReturn);

        err.clear();
        XGT_CHECK_MSG(hook.Detach(&err), err.c_str());
        XGT_CHECK(!hook.Attached());
        XGT_CHECK(hook.Calls() == 0);
    }

    // ---------- 按绝对地址重挂 ----------
    {
        xghook::RemoteHook hook;
        XGT_CHECK_MSG(hook.AttachAddress(pid, dll, targetAddr, xghook::RemoteMode::Count, 0, &err),
                      err.c_str());
        XGT_CHECK(hook.TargetAddress() == targetAddr);
        Sleep(200);
        XGT_CHECK(hook.Calls() > 0);
        err.clear();
        XGT_CHECK_MSG(hook.Detach(&err), err.c_str());
    }

    // ---------- 改返回值 ----------
    {
        xghook::RemoteHook hook;
        XGT_CHECK_MSG(hook.Attach(pid, dll, "xgt_hook_target.exe", "XgtAdd",
                                  xghook::RemoteMode::Return, 4242, &err), err.c_str());

        Sleep(250);
        XGT_CHECK(t.sh->last == 4242);
        const uint64_t calls0 = t.sh->calls;
        const int64_t sum0 = t.sh->sum;
        Sleep(150);
        const uint64_t dCalls = t.sh->calls - calls0;
        const int64_t dSum = t.sh->sum - sum0;
        XGT_CHECK(dCalls > 0);
        XGT_CHECK(dSum == static_cast<int64_t>(dCalls) * 4242);

        err.clear();
        XGT_CHECK_MSG(hook.Detach(&err), err.c_str());

        Sleep(250);
        XGT_CHECK(t.sh->last == kNormalReturn);
    }

    t.Stop();
    XGT_FINISH("hook_remote");
}
