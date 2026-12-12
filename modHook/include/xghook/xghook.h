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

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

// XGHOOK —— 进程内 API Hook（Windows / x86 / x64 / C++17 / 静态库）
//
// 两种粒度，各自独立：
//   * InlineHook  改函数头，跳到 detour；原函数通过 trampoline 继续可用。
//                  x64 用 14 字节 `jmp [rip+0]` + 绝对地址，x86 用 5 字节 `E9 rel32`；
//                  被覆盖的指令会搬到附近的 trampoline 里，RIP 相对寻址与 rel32 跳转会被重算。
//   * IatHook     只换本进程某个模块导入表里的一个槽位，不动代码，最安全。
//   * RemoteHook  跨进程：把 xghook_remote.dll 注入目标进程，在那边用同一套内联 Hook 改目标函数，
//                 事件通过参数块回传（调用次数由调用方 ReadProcessMemory 读）。只支持导出函数
//                 或已知绝对地址，detour 行为只有"计数放行"和"计数后改返回值"两种。
//
// 刻意不做：EAT/延迟导入表、远程任意 detour 代码（那需要用户提供 payload DLL）、
// 卸载 agent DLL 时自动清理、无符号的"扫特征"。
//
// 线程安全：改字节前会挂起本进程其余线程（并修正停在被改区域的指令指针），改完再恢复；
// 同一进程内的多次 Attach/Detach 用一把全局锁串行化。
//
// 限制：InlineHook 需要目标开头有足够可搬迁的指令（x64 ≥ 14 字节、x86 ≥ 5 字节）。
// 遇到不认识的指令、rel8 短跳、VEX/EVEX 编码会直接失败（err 里带偏移），不会硬改。

namespace xghook {

class InlineHook {
public:
    InlineHook() noexcept;
    ~InlineHook();

    InlineHook(const InlineHook&) = delete;
    InlineHook& operator=(const InlineHook&) = delete;
    InlineHook(InlineHook&&) = delete;
    InlineHook& operator=(InlineHook&&) = delete;

    // 首次调用即生效。*original 拿到 trampoline（可空）。重复 Attach 会先 Detach 旧的。
    bool Attach(void* target, void* detour, void** original = nullptr, std::string* err = nullptr);

    // 恢复原始字节并释放 trampoline；可重复调用。
    bool Detach(std::string* err = nullptr);

    // 临时停用/恢复（trampoline 保持有效）。
    bool Enable(std::string* err = nullptr);
    bool Disable(std::string* err = nullptr);

    bool Attached() const;
    bool Enabled() const;
    void* Target() const;
    void* Trampoline() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class IatHook {
public:
    IatHook() noexcept;
    ~IatHook();

    IatHook(const IatHook&) = delete;
    IatHook& operator=(const IatHook&) = delete;
    IatHook(IatHook&&) = delete;
    IatHook& operator=(IatHook&&) = delete;

    // module：被改导入表的模块（一般 GetModuleHandleW(nullptr)）。
    // importedModule：DLL 名，大小写不敏感，可带路径（按文件名比）。
    bool Attach(void* module, const char* importedModule, const char* functionName, void* detour,
                void** original = nullptr, std::string* err = nullptr);

    // 按序号挂钩（`#123` 这种只有序号的导入）。
    bool AttachOrdinal(void* module, const char* importedModule, unsigned ordinal, void* detour,
                       void** original = nullptr, std::string* err = nullptr);

    bool Detach(std::string* err = nullptr);
    bool Enable(std::string* err = nullptr);
    bool Disable(std::string* err = nullptr);

    bool Attached() const;
    bool Enabled() const;

    // 被改的那个槽位；未挂钩时为 nullptr。
    void** Slot() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 跨进程 Hook 的行为，只有两种：
//   Count   —— 计数后照常执行原函数（透传，适合观测调用次数/频率）
//   Return  —— 计数后直接把返回值改成 value（原函数不再执行）
enum class RemoteMode {
    Count,
    Return,
};

// 目标进程里的一个 Hook。构造/析构走 RAII，析构时会先 Detach。
//
// 约束：agentDll 必须是 xghook_remote.dll 的**绝对路径**，位数要和本进程一致（x64 只能挂 x64 进程）；
// 目标进程需与本进程同一用户、同一完整性级别；受保护进程（PPL）会被 OpenProcess 拒掉。
// module 是目标进程里已加载（或可被 LoadLibrary 载入）的模块名，function 必须是导出名。
class RemoteHook {
public:
    RemoteHook() noexcept;
    ~RemoteHook();

    RemoteHook(const RemoteHook&) = delete;
    RemoteHook& operator=(const RemoteHook&) = delete;
    RemoteHook(RemoteHook&&) = delete;
    RemoteHook& operator=(RemoteHook&&) = delete;

    // 按 模块 + 导出名 挂。重复 Attach 会先 Detach 旧的。
    bool Attach(uint32_t pid, const std::wstring& agentDll, const std::string& module,
                const std::string& function, RemoteMode mode, uint64_t value = 0,
                std::string* err = nullptr);

    // 直接给目标进程里的绝对地址（非导出函数、或调用方自己算好的偏移）。
    bool AttachAddress(uint32_t pid, const std::wstring& agentDll, uint64_t address,
                       RemoteMode mode, uint64_t value = 0, std::string* err = nullptr);

    bool Detach(std::string* err = nullptr);
    bool Attached() const;

    // 目标进程里那个计数器的当前值；读失败返回 0。
    uint64_t Calls() const;

    uint32_t ProcessId() const;
    uint64_t TargetAddress() const;

    // 目标进程里 detour stub 的地址（排查用）。
    uint64_t DetourAddress() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace xghook
