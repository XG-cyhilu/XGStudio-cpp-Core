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

// 调用方：开目标进程 -> 写参数块 -> LoadLibrary 注入 agent -> 远程线程跑 Install/Uninstall。

#include "xghook/xghook.h"
#include "proto.h"

#include <windows.h>
#include <tlhelp32.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace xghook {
namespace {

#if defined(_M_X64) || defined(__x86_64__)
constexpr bool kSelf64 = true;
#else
constexpr bool kSelf64 = false;
#endif

void SetErr(std::string* err, const char* what, DWORD code = 0) {
    if (!err) return;
    char buf[32];
    std::snprintf(buf, sizeof buf, " (0x%08lx)", static_cast<unsigned long>(code));
    *err = what ? what : "";
    if (code) *err += buf;
}

// 保留已有文案，只把错误码追加到末尾
void AddCode(std::string* err, DWORD code) {
    if (!err || !code) return;
    char buf[32];
    std::snprintf(buf, sizeof buf, " (0x%08lx)", static_cast<unsigned long>(code));
    *err += buf;
}

std::wstring BaseNameW(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? path : path.substr(p + 1);
}

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

// 目标进程里某个模块的基址（按文件名比，大小写不敏感）
uint64_t RemoteModuleBase(DWORD pid, const std::wstring& fileName) {
    const std::wstring want = Lower(BaseNameW(fileName));
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    uint64_t base = 0;
    MODULEENTRY32W me{};
    me.dwSize = sizeof me;
    if (Module32FirstW(snap, &me)) {
        do {
            if (Lower(me.szModule) == want) {
                base = reinterpret_cast<uint64_t>(me.modBaseAddr);
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return base;
}

bool ReadWholeFile(const wchar_t* path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    std::streamoff n = f.tellg();
    if (n <= 0 || n > (64 << 20)) return false;
    f.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(n));
    f.read(reinterpret_cast<char*>(out.data()), n);
    return f.good() || f.eof();
}

// 把 RVA 换成文件偏移（导出表在节里，必须过一遍节表）
uint32_t RvaToOffset(const IMAGE_NT_HEADERS* nt, uint32_t rva) {
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        uint32_t vsize = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (rva >= sec->VirtualAddress && rva < sec->VirtualAddress + vsize) {
            return sec->PointerToRawData + (rva - sec->VirtualAddress);
        }
    }
    return rva; // 落在头部或没节覆盖，按原值试
}

// 直接从本地 DLL 文件里取导出函数 RVA：不依赖 map 文件，也不加载 DLL。
bool ExportRva(const wchar_t* dllPath, const char* name, uint32_t* rva) {
    std::vector<uint8_t> file;
    if (!ReadWholeFile(dllPath, file) || file.size() < sizeof(IMAGE_DOS_HEADER)) return false;

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(file.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS) > file.size()) return false;

    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(file.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress || !dir.Size) return false;

    const uint32_t expOff = RvaToOffset(nt, dir.VirtualAddress);
    if (static_cast<size_t>(expOff) + sizeof(IMAGE_EXPORT_DIRECTORY) > file.size()) return false;

    const auto* exp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(file.data() + expOff);
    const uint32_t namesOff = RvaToOffset(nt, exp->AddressOfNames);
    const uint32_t ordsOff = RvaToOffset(nt, exp->AddressOfNameOrdinals);
    const uint32_t funcsOff = RvaToOffset(nt, exp->AddressOfFunctions);
    if (static_cast<size_t>(namesOff) + exp->NumberOfNames * 4 > file.size()) return false;
    if (static_cast<size_t>(ordsOff) + exp->NumberOfNames * 2 > file.size()) return false;
    if (static_cast<size_t>(funcsOff) + exp->NumberOfFunctions * 4 > file.size()) return false;

    const auto* names = reinterpret_cast<const uint32_t*>(file.data() + namesOff);
    const auto* ords = reinterpret_cast<const uint16_t*>(file.data() + ordsOff);
    const auto* funcs = reinterpret_cast<const uint32_t*>(file.data() + funcsOff);

    for (uint32_t i = 0; i < exp->NumberOfNames; ++i) {
        const uint32_t nameOff = RvaToOffset(nt, names[i]);
        if (nameOff >= file.size()) continue;
        const char* n = reinterpret_cast<const char*>(file.data() + nameOff);
        if (std::strcmp(n, name) != 0) continue;
        if (ords[i] >= exp->NumberOfFunctions) return false;
        *rva = funcs[ords[i]];
        return *rva != 0;
    }
    return false;
}

bool SameArch(HANDLE proc) {
    using PIsWow64Process2 = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    auto p2 = reinterpret_cast<PIsWow64Process2>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2"));
    if (p2) {
        USHORT processMachine = 0, nativeMachine = 0;
        if (p2(proc, &processMachine, &nativeMachine)) {
            if (!kSelf64) return processMachine == IMAGE_FILE_MACHINE_I386;
            return processMachine == IMAGE_FILE_MACHINE_UNKNOWN ||
                   processMachine == IMAGE_FILE_MACHINE_AMD64 ||
                   processMachine == IMAGE_FILE_MACHINE_ARM64;
        }
    }
    BOOL wow = FALSE;
    if (IsWow64Process(proc, &wow)) return kSelf64 ? !wow : wow != FALSE;
    return true;
}

bool RunRemote(HANDLE proc, uint64_t fn, void* arg, DWORD timeoutMs, DWORD* exitCode) {
    HANDLE th = CreateRemoteThread(proc, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(fn), arg,
                                   0, nullptr);
    if (!th) return false;
    const DWORD wait = WaitForSingleObject(th, timeoutMs);
    if (wait != WAIT_OBJECT_0) {
        CloseHandle(th);
        return false;
    }
    if (exitCode) GetExitCodeThread(th, exitCode);
    CloseHandle(th);
    return true;
}

} // namespace

struct RemoteHook::Impl {
    HANDLE proc = nullptr;
    DWORD pid = 0;
    uint64_t paramAddr = 0;
    uint64_t counterAddr = 0;
    uint64_t targetAddr = 0;
    uint64_t stubAddr = 0;
    uint64_t moduleBase = 0;
    std::wstring agentPath;

    ~Impl() { Close(); }

    void Close() {
        if (paramAddr && proc) VirtualFreeEx(proc, reinterpret_cast<void*>(paramAddr), 0, MEM_RELEASE);
        paramAddr = 0;
        if (proc) CloseHandle(proc);
        proc = nullptr;
        pid = 0;
        counterAddr = 0;
        targetAddr = 0;
        moduleBase = 0;
    }

    bool Install(const std::string& module, const std::string& function, uint64_t address,
                 RemoteMode mode, uint64_t value, std::string* err);
    bool Detach(std::string* err);
};

bool RemoteHook::Impl::Install(const std::string& module, const std::string& function,
                               uint64_t address, RemoteMode mode, uint64_t value,
                               std::string* err) {
    if (!proc) {
        SetErr(err, "process is not open");
        return false;
    }

    // 1) 参数块
    const SIZE_T blockSize = sizeof(remote::Param);
    void* remoteParam = VirtualAllocEx(proc, nullptr, blockSize, MEM_COMMIT | MEM_RESERVE,
                                       PAGE_READWRITE);
    if (!remoteParam) {
        SetErr(err, "VirtualAllocEx(param) failed", GetLastError());
        return false;
    }

    remote::Param p{};
    p.magic = remote::kMagic;
    p.version = remote::kVersion;
    p.mode = mode == RemoteMode::Return ? remote::kModeReturn : remote::kModeCount;
    p.state = remote::kStatePending;
    p.pid = pid;
    p.targetAddr = address;
    p.value = value;

    // 模块名走宽字符，函数名走 UTF-8；跨进程传字符串只能写在参数块里
    if (!module.empty()) {
        std::wstring w;
        const int need = MultiByteToWideChar(CP_UTF8, 0, module.c_str(), -1, nullptr, 0);
        if (need > 1) {
            w.resize(static_cast<size_t>(need));
            MultiByteToWideChar(CP_UTF8, 0, module.c_str(), -1, &w[0], need);
            w.resize(w.find(L'\0'));
        }
        if (w.size() >= 64) {
            VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
            SetErr(err, "module name is too long");
            return false;
        }
        std::memcpy(p.module, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
    }
    if (function.size() >= sizeof p.function) {
        VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
        SetErr(err, "function name is too long");
        return false;
    }
    std::memcpy(p.function, function.c_str(), function.size());

    if (!WriteProcessMemory(proc, remoteParam, &p, sizeof p, nullptr)) {
        const DWORD code = GetLastError();
        VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
        SetErr(err, "WriteProcessMemory(param) failed", code);
        return false;
    }

    // 2) 注入 agent DLL
    const size_t pathBytes = (agentPath.size() + 1) * sizeof(wchar_t);
    void* remotePath = VirtualAllocEx(proc, nullptr, pathBytes, MEM_COMMIT | MEM_RESERVE,
                                      PAGE_READWRITE);
    if (!remotePath || !WriteProcessMemory(proc, remotePath, agentPath.c_str(), pathBytes, nullptr)) {
        const DWORD code = GetLastError();
        if (remotePath) VirtualFreeEx(proc, remotePath, 0, MEM_RELEASE);
        VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
        SetErr(err, "cannot write agent path into target", code);
        return false;
    }

    auto loadLibrary = reinterpret_cast<uint64_t>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
    DWORD exitCode = 0;
    const bool ran = RunRemote(proc, loadLibrary, remotePath, 20000, &exitCode);
    VirtualFreeEx(proc, remotePath, 0, MEM_RELEASE);
    if (!ran) {
        VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
        SetErr(err, "remote LoadLibraryW did not finish (timeout?)");
        return false;
    }

    // 模块基址从快照里拿，不用 LoadLibrary 的返回值（x64 上会被截断成 32 位）
    uint64_t base = 0;
    for (int i = 0; i < 50 && !base; ++i) {
        base = RemoteModuleBase(pid, agentPath);
        if (!base) Sleep(20);
    }
    if (!base) {
        VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
        SetErr(err, "agent dll does not appear in target module list");
        return false;
    }
    moduleBase = base;

    uint32_t rva = 0;
    if (!ExportRva(agentPath.c_str(), "XghookRemoteInstall", &rva)) {
        VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
        SetErr(err, "cannot find XghookRemoteInstall in agent dll");
        return false;
    }

    // 3) 远程跑 Install
    if (!RunRemote(proc, base + rva, remoteParam, 20000, &exitCode)) {
        VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
        SetErr(err, "remote install did not finish (timeout?)");
        return false;
    }

    remote::Param out{};
    if (!ReadProcessMemory(proc, remoteParam, &out, sizeof out, nullptr)) {
        VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
        SetErr(err, "ReadProcessMemory(param) failed", GetLastError());
        return false;
    }
    if (out.state != remote::kStateInstalled) {
        char msg[300] = {};
        WideCharToMultiByte(CP_UTF8, 0, out.message, -1, msg, sizeof msg - 1, nullptr, nullptr);
        VirtualFreeEx(proc, remoteParam, 0, MEM_RELEASE);
        *err = msg[0] ? msg : "agent refused to install";
        AddCode(err, static_cast<DWORD>(out.error));
        return false;
    }

    paramAddr = reinterpret_cast<uint64_t>(remoteParam);
    counterAddr = out.counterAddr;
    targetAddr = out.targetAddr;
    stubAddr = out.stubAddr;
    return true;
}

bool RemoteHook::Impl::Detach(std::string* err) {
    if (!proc || !paramAddr) {
        SetErr(err, "not attached");
        return false;
    }

    uint32_t rva = 0;
    if (!ExportRva(agentPath.c_str(), "XghookRemoteUninstall", &rva)) {
        SetErr(err, "cannot find XghookRemoteUninstall in agent dll");
        return false;
    }

    DWORD exitCode = 0;
    if (!RunRemote(proc, moduleBase + rva, reinterpret_cast<void*>(paramAddr), 20000, &exitCode)) {
        SetErr(err, "remote uninstall did not finish (timeout?)");
        return false;
    }

    remote::Param out{};
    if (!ReadProcessMemory(proc, reinterpret_cast<void*>(paramAddr), &out, sizeof out, nullptr)) {
        SetErr(err, "ReadProcessMemory(param) failed", GetLastError());
        return false;
    }
    if (out.state != remote::kStateDetached) {
        char msg[300] = {};
        WideCharToMultiByte(CP_UTF8, 0, out.message, -1, msg, sizeof msg - 1, nullptr, nullptr);
        *err = msg[0] ? msg : "agent refused to detach";
        AddCode(err, static_cast<DWORD>(out.error));
        return false;
    }

    VirtualFreeEx(proc, reinterpret_cast<void*>(paramAddr), 0, MEM_RELEASE);
    paramAddr = 0;
    counterAddr = 0;
    return true;
}

RemoteHook::RemoteHook() noexcept = default;

RemoteHook::~RemoteHook() {
    if (impl_) Detach(nullptr);
}

bool RemoteHook::Attach(uint32_t pid, const std::wstring& agentDll, const std::string& module,
                        const std::string& function, RemoteMode mode, uint64_t value,
                        std::string* err) {
    if (impl_) Detach(nullptr);
    impl_.reset(new Impl());

    if (pid == 0 || pid == GetCurrentProcessId()) {
        SetErr(err, "pid must be another process");
        impl_.reset();
        return false;
    }
    if (agentDll.empty()) {
        SetErr(err, "agent dll path is empty");
        impl_.reset();
        return false;
    }

    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION | PROCESS_VM_WRITE |
                                  PROCESS_VM_READ | PROCESS_QUERY_INFORMATION | PROCESS_SUSPEND_RESUME,
                              FALSE, pid);
    if (!proc) {
        SetErr(err, "OpenProcess failed", GetLastError());
        impl_.reset();
        return false;
    }
    if (!SameArch(proc)) {
        CloseHandle(proc);
        SetErr(err, "target process architecture differs from this process");
        impl_.reset();
        return false;
    }

    impl_->proc = proc;
    impl_->pid = pid;
    impl_->agentPath = agentDll;

    if (!impl_->Install(module, function, 0, mode, value, err)) {
        impl_.reset();
        return false;
    }
    return true;
}

bool RemoteHook::AttachAddress(uint32_t pid, const std::wstring& agentDll, uint64_t address,
                               RemoteMode mode, uint64_t value, std::string* err) {
    if (impl_) Detach(nullptr);
    impl_.reset(new Impl());

    if (pid == 0 || pid == GetCurrentProcessId()) {
        SetErr(err, "pid must be another process");
        impl_.reset();
        return false;
    }
    if (!address) {
        SetErr(err, "address is zero");
        impl_.reset();
        return false;
    }

    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION | PROCESS_VM_WRITE |
                                  PROCESS_VM_READ | PROCESS_QUERY_INFORMATION | PROCESS_SUSPEND_RESUME,
                              FALSE, pid);
    if (!proc) {
        SetErr(err, "OpenProcess failed", GetLastError());
        impl_.reset();
        return false;
    }
    if (!SameArch(proc)) {
        CloseHandle(proc);
        SetErr(err, "target process architecture differs from this process");
        impl_.reset();
        return false;
    }

    impl_->proc = proc;
    impl_->pid = pid;
    impl_->agentPath = agentDll;

    if (!impl_->Install(std::string(), std::string(), address, mode, value, err)) {
        impl_.reset();
        return false;
    }
    return true;
}

bool RemoteHook::Detach(std::string* err) {
    if (!impl_) return true;
    const bool ok = impl_->Detach(err);
    if (ok) impl_.reset();
    return ok;
}

bool RemoteHook::Attached() const { return impl_ && impl_->paramAddr != 0; }

uint64_t RemoteHook::Calls() const {
    if (!impl_ || !impl_->proc || !impl_->counterAddr) return 0;
    uint64_t v = 0;
    if (!ReadProcessMemory(impl_->proc, reinterpret_cast<void*>(impl_->counterAddr), &v, sizeof v,
                           nullptr)) {
        return 0;
    }
    return v;
}

uint32_t RemoteHook::ProcessId() const { return impl_ ? impl_->pid : 0; }

uint64_t RemoteHook::TargetAddress() const { return impl_ ? impl_->targetAddr : 0; }

uint64_t RemoteHook::DetourAddress() const { return impl_ ? impl_->stubAddr : 0; }

} // namespace xghook
