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

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <vector>

namespace xghook {
namespace {

std::recursive_mutex g_lock;

constexpr bool kX64 = sizeof(void*) == 8;
constexpr size_t kPatchLen = kX64 ? 14 : 5;   // FF 25 + imm64 / E9 rel32

void SetErr(std::string* err, const char* what) {
    if (!err) return;
    *err = what;
    DWORD e = GetLastError();
    if (e) {
        char buf[48];
        std::snprintf(buf, sizeof buf, " (win32=%lu)", static_cast<unsigned long>(e));
        *err += buf;
    }
}

// ---------- 指令长度解码（只覆盖函数开头常见的子集） ----------
//
// 不做反汇编，只回答"这条指令多长、里面有没有需要重算的 disp/rel"。
// 认不出来就返回 0，Attach 会带着偏移失败，而不是硬搬半条指令。

struct Insn {
    size_t len = 0;
    size_t dispOff = 0;              // disp 在指令内的偏移
    bool ripRel = false;             // x64 的 [rip+disp32]
    size_t relOff = std::numeric_limits<size_t>::max();   // rel32 分支的偏移
};

size_t ModRmSize(const uint8_t* p, size_t avail, size_t off, bool addr32, bool* ripRel, size_t* dispOff) {
    if (off >= avail) return 0;
    uint8_t m = p[off];
    unsigned mod = m >> 6, rm = m & 7;
    size_t len = 1;
    if (mod == 3) return len;

    if (rm == 4) {
        if (off + len >= avail) return 0;
        uint8_t sib = p[off + len];
        ++len;
        unsigned base = sib & 7;
        if (mod == 0 && base == 5) {
            *dispOff = off + len;
            len += 4;
        } else if (mod == 1) {
            *dispOff = off + len;
            len += 1;
        } else if (mod == 2) {
            *dispOff = off + len;
            len += 4;
        }
    } else if (mod == 0 && rm == 5) {
        *dispOff = off + len;
        *ripRel = !addr32;
        len += 4;
    } else if (mod == 1) {
        *dispOff = off + len;
        len += 1;
    } else if (mod == 2) {
        *dispOff = off + len;
        len += 4;
    }
    return len;
}

size_t Decode(const uint8_t* p, size_t avail, Insn& out) {
    size_t i = 0;
    bool p66 = false, addr32 = false, rexW = false;

    for (;;) {
        if (i >= avail) return 0;
        uint8_t b = p[i];
        if (b == 0x66) {
            p66 = true;
            ++i;
            continue;
        }
        if (b == 0x67) {
            addr32 = true;
            ++i;
            continue;
        }
        if (b == 0xF0 || b == 0xF2 || b == 0xF3 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x26 ||
            b == 0x64 || b == 0x65) {
            ++i;
            continue;
        }
        if (kX64 && (b & 0xF0) == 0x40) {
            rexW = (b & 0x08) != 0;
            ++i;
            continue;
        }
        break;
    }

    const size_t op = i;
    uint8_t b = p[op];
    size_t end = op + 1;
    bool ripRel = false;
    size_t dispOff = 0;
    size_t relOff = std::numeric_limits<size_t>::max();

    auto modrm = [&]() -> bool {
        size_t n = ModRmSize(p, avail, end, addr32, &ripRel, &dispOff);
        if (!n) return false;
        end += n;
        return true;
    };
    auto imm = [&](size_t n) -> bool {
        if (end + n > avail) return false;
        end += n;
        return true;
    };

    if (b == 0x0F) {
        if (end >= avail) return 0;
        uint8_t b2 = p[end];
        ++end;
        if (b2 == 0x0F) return 0;   // 3DNow!：modrm + imm8，少见，不碰
        if (b2 == 0x38 || b2 == 0x3A) {
            if (end >= avail) return 0;
            ++end;                  // 第三个操作码字节
            if (!modrm()) return 0;
            if (b2 == 0x3A && !imm(1)) return 0;
        } else if (b2 >= 0x80 && b2 <= 0x8F) {
            relOff = end;
            if (!imm(4)) return 0;
        } else {
            const bool noModrm = b2 == 0x05 || b2 == 0x06 || b2 == 0x07 || b2 == 0x08 || b2 == 0x09 ||
                                 b2 == 0x0B || b2 == 0x0E || b2 == 0x30 || b2 == 0x31 || b2 == 0x32 ||
                                 b2 == 0x33 || b2 == 0x34 || b2 == 0x35 || b2 == 0x37 || b2 == 0x77 ||
                                 b2 == 0xA0 || b2 == 0xA1 || b2 == 0xA2 || b2 == 0xA8 || b2 == 0xA9 ||
                                 b2 == 0xAA || (b2 >= 0xC8 && b2 <= 0xCF);
            if (!noModrm && !modrm()) return 0;
            if ((b2 == 0xA4) || (b2 == 0xAC) || (b2 == 0xBA) || (b2 >= 0x70 && b2 <= 0x73) ||
                b2 == 0xC2 || b2 == 0xC4 || b2 == 0xC5 || b2 == 0xC6) {
                if (!imm(1)) return 0;
            }
        }
    } else if (b <= 0x3D) {
        const bool oneByte = b == 0x06 || b == 0x07 || b == 0x0E || b == 0x16 || b == 0x17 || b == 0x1E ||
                             b == 0x1F || b == 0x27 || b == 0x2F || b == 0x37 || b == 0x3F;
        if (!oneByte && !modrm()) return 0;
    } else if (b >= 0x40 && b <= 0x5F) {
        // inc/dec（x86）与 push/pop
    } else if (b == 0x60 || b == 0x61) {
    } else if (b == 0x62) {
        if (kX64) return 0;   // EVEX
        if (!modrm()) return 0;
    } else if (b == 0x63) {
        if (!modrm()) return 0;
    } else if (b == 0x68) {
        if (!imm(p66 ? 2 : 4)) return 0;
    } else if (b == 0x69) {
        if (!modrm() || !imm(p66 ? 2 : 4)) return 0;
    } else if (b == 0x6A) {
    } else if (b == 0x6B) {
        if (!modrm() || !imm(1)) return 0;
    } else if (b >= 0x6C && b <= 0x6F) {
    } else if (b >= 0x70 && b <= 0x7F) {
        return 0;             // rel8 短跳：搬走后可能够不着，直接拒绝
    } else if (b == 0x80) {
        if (!modrm() || !imm(1)) return 0;
    } else if (b == 0x81) {
        if (!modrm() || !imm(p66 ? 2 : 4)) return 0;
    } else if (b == 0x82) {
        if (kX64) return 0;
        if (!modrm() || !imm(1)) return 0;
    } else if (b == 0x83) {
        if (!modrm() || !imm(1)) return 0;
    } else if (b >= 0x84 && b <= 0x8F) {
        if (!modrm()) return 0;
    } else if (b >= 0x90 && b <= 0x9F) {
    } else if (b >= 0xA0 && b <= 0xA3) {
        size_t n = kX64 ? (addr32 ? 4 : 8) : (p66 ? 2 : 4);
        if (!imm(n)) return 0;
    } else if (b >= 0xA4 && b <= 0xA7) {
    } else if (b == 0xA8) {
        if (!imm(1)) return 0;
    } else if (b == 0xA9) {
        if (!imm(p66 ? 2 : 4)) return 0;
    } else if (b >= 0xAA && b <= 0xAF) {
    } else if (b >= 0xB0 && b <= 0xB7) {
        if (!imm(1)) return 0;
    } else if (b >= 0xB8 && b <= 0xBF) {
        size_t n = (kX64 && rexW) ? 8 : (p66 ? 2 : 4);
        if (!imm(n)) return 0;
    } else if (b == 0xC0 || b == 0xC1) {
        if (!modrm() || !imm(1)) return 0;
    } else if (b == 0xC2) {
        if (!imm(2)) return 0;
    } else if (b == 0xC3) {
    } else if (b == 0xC4 || b == 0xC5) {
        if (kX64) return 0;   // VEX
        if (!modrm()) return 0;
    } else if (b == 0xC6) {
        if (!modrm() || !imm(1)) return 0;
    } else if (b == 0xC7) {
        if (!modrm() || !imm(p66 ? 2 : 4)) return 0;
    } else if (b == 0xC8) {
        if (!imm(3)) return 0;
    } else if (b == 0xC9) {
    } else if (b == 0xCA) {
        if (!imm(2)) return 0;
    } else if (b == 0xCB || b == 0xCC) {
    } else if (b == 0xCD) {
        if (!imm(1)) return 0;
    } else if (b == 0xCE) {
        if (kX64) return 0;
    } else if (b == 0xCF) {
    } else if (b >= 0xD0 && b <= 0xD3) {
        if (!modrm()) return 0;
    } else if (b == 0xD4 || b == 0xD5) {
        if (kX64) return 0;
        if (!imm(1)) return 0;
    } else if (b == 0xD7) {
    } else if (b >= 0xD8 && b <= 0xDF) {
        if (!modrm()) return 0;   // x87
    } else if (b >= 0xE0 && b <= 0xE3) {
        return 0;                 // loop/jcxz：rel8
    } else if (b >= 0xE4 && b <= 0xE7) {
        if (!imm(1)) return 0;
    } else if (b == 0xE8 || b == 0xE9) {
        relOff = end;
        if (!imm(4)) return 0;
    } else if (b == 0xEA || b == 0xEB) {
        return 0;                 // far jmp / rel8
    } else if (b >= 0xEC && b <= 0xEF) {
    } else if (b == 0xF1 || b == 0xF4 || b == 0xF5) {
    } else if (b == 0xF6 || b == 0xF7) {
        size_t mo = end;
        if (!modrm()) return 0;
        unsigned reg = (p[mo] >> 3) & 7;
        if (reg <= 1 && !imm(b == 0xF7 ? (p66 ? 2 : 4) : 1)) return 0;
    } else if (b >= 0xF8 && b <= 0xFD) {
    } else if (b == 0xFE || b == 0xFF) {
        if (!modrm()) return 0;
    } else {
        return 0;
    }

    out.len = end;
    out.dispOff = dispOff;
    out.ripRel = ripRel;
    out.relOff = relOff;
    return end;
}

// ---------- 内存 ----------

size_t ReadableRun(const void* addr, size_t want) {
    size_t got = 0;
    uintptr_t a = reinterpret_cast<uintptr_t>(addr);
    while (got < want) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof mbi)) break;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) break;
        size_t avail = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize - a;
        size_t take = std::min(avail, want - got);
        got += take;
        a += take;
    }
    return got;
}

void* AllocNear(void* target, size_t size) {
    if (!kX64) return VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const uintptr_t base = reinterpret_cast<uintptr_t>(target) & ~(gran - 1);

    for (uintptr_t d = gran; d < 0x70000000ull;) {
        if (base + d > base) {
            void* p = VirtualAlloc(reinterpret_cast<void*>(base + d), size, MEM_COMMIT | MEM_RESERVE,
                                   PAGE_EXECUTE_READWRITE);
            if (p) return p;
        }
        if (base > d) {
            void* p = VirtualAlloc(reinterpret_cast<void*>(base - d), size, MEM_COMMIT | MEM_RESERVE,
                                   PAGE_EXECUTE_READWRITE);
            if (p) return p;
        }
        d += (d < 0x4000000ull) ? gran : 0x100000;
    }
    return nullptr;
}

bool WriteBytes(void* addr, const void* data, size_t len, std::string* err) {
    DWORD old = 0;
    if (!VirtualProtect(addr, len, PAGE_EXECUTE_READWRITE, &old)) {
        SetErr(err, "VirtualProtect failed");
        return false;
    }
    std::memcpy(addr, data, len);
    FlushInstructionCache(GetCurrentProcess(), addr, len);
    DWORD tmp = 0;
    VirtualProtect(addr, len, old, &tmp);
    return true;
}

void Freeze(std::vector<HANDLE>& out) {
    const DWORD pid = GetCurrentProcessId();
    const DWORD self = GetCurrentThreadId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    THREADENTRY32 te{};
    te.dwSize = sizeof te;
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
            HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT |
                                      THREAD_QUERY_INFORMATION,
                                  FALSE, te.th32ThreadID);
            if (!h) continue;
            if (SuspendThread(h) == static_cast<DWORD>(-1)) {
                CloseHandle(h);
                continue;
            }
            out.push_back(h);
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
}

void Thaw(std::vector<HANDLE>& hs) {
    for (HANDLE h : hs) {
        ResumeThread(h);
        CloseHandle(h);
    }
    hs.clear();
}

void RedirectThreads(const std::vector<HANDLE>& hs, uintptr_t from, size_t len, uintptr_t to,
                     size_t limit) {
    for (HANDLE h : hs) {
        CONTEXT c{};
        c.ContextFlags = CONTEXT_CONTROL;
        if (!GetThreadContext(h, &c)) continue;
#if defined(_M_X64) || defined(__x86_64__)
        uintptr_t ip = static_cast<uintptr_t>(c.Rip);
#else
        uintptr_t ip = static_cast<uintptr_t>(c.Eip);
#endif
        if (ip < from || ip >= from + len) continue;
        size_t off = ip - from;
        if (off > limit) off = limit;
#if defined(_M_X64) || defined(__x86_64__)
        c.Rip = to + off;
#else
        c.Eip = static_cast<DWORD>(to + off);
#endif
        SetThreadContext(h, &c);
    }
}

bool Relocate(const uint8_t* src, size_t srcLen, uint8_t* dst, uintptr_t srcAddr, uintptr_t dstAddr,
              std::string* err) {
    size_t in = 0, out = 0;
    while (in < srcLen) {
        Insn ins;
        if (!Decode(src + in, srcLen - in, ins) || in + ins.len > srcLen) {
            SetErr(err, "cannot relocate instruction");
            return false;
        }
        std::memcpy(dst + out, src + in, ins.len);

        if (ins.ripRel) {
            int32_t old = 0;
            std::memcpy(&old, src + in + ins.dispOff, 4);
            uintptr_t abs = srcAddr + in + ins.len + static_cast<int64_t>(old);
            int64_t nd = static_cast<int64_t>(abs) - static_cast<int64_t>(dstAddr + out + ins.len);
            if (nd < INT32_MIN || nd > INT32_MAX) {
                SetErr(err, "rip-relative target out of range");
                return false;
            }
            int32_t nd32 = static_cast<int32_t>(nd);
            std::memcpy(dst + out + ins.dispOff, &nd32, 4);
        }

        if (ins.relOff != std::numeric_limits<size_t>::max()) {
            int32_t old = 0;
            std::memcpy(&old, src + in + ins.relOff, 4);
            uintptr_t abs = srcAddr + in + ins.len + static_cast<int64_t>(old);
            if (abs >= srcAddr && abs < srcAddr + srcLen) abs = dstAddr + (abs - srcAddr);
            int64_t nd = static_cast<int64_t>(abs) - static_cast<int64_t>(dstAddr + out + ins.len);
            if (nd < INT32_MIN || nd > INT32_MAX) {
                SetErr(err, "branch target out of range");
                return false;
            }
            int32_t nd32 = static_cast<int32_t>(nd);
            std::memcpy(dst + out + ins.relOff, &nd32, 4);
        }

        in += ins.len;
        out += ins.len;
    }
    return true;
}

std::vector<uint8_t> MakeJump(uintptr_t from, uintptr_t to) {
    std::vector<uint8_t> b;
    if (kX64) {
        b.resize(14);
        b[0] = 0xFF;
        b[1] = 0x25;
        b[2] = b[3] = b[4] = b[5] = 0;
        std::memcpy(b.data() + 6, &to, 8);
    } else {
        b.resize(5);
        b[0] = 0xE9;
        int32_t rel = static_cast<int32_t>(to - (from + 5));
        std::memcpy(b.data() + 1, &rel, 4);
    }
    return b;
}

// ---------- IAT ----------

std::string BaseName(const char* path) {
    std::string s = path ? path : "";
    size_t p = s.find_last_of("\\/");
    if (p != std::string::npos) s = s.substr(p + 1);
    return s;
}

bool EqualsIgnoreCase(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x + 32);
        if (y >= 'A' && y <= 'Z') y = static_cast<char>(y + 32);
        if (x != y) return false;
    }
    return true;
}

bool WriteSlot(void** slot, void* value, std::string* err) {
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
        SetErr(err, "VirtualProtect(IAT) failed");
        return false;
    }
    *slot = value;
    DWORD tmp = 0;
    VirtualProtect(slot, sizeof(void*), old, &tmp);
    return true;
}

struct IatFound {
    void** slot = nullptr;
    void* original = nullptr;
};

bool FindIat(void* module, const char* dllName, const char* funcName, unsigned ordinal, bool byOrdinal,
             IatFound& out, std::string* err) {
    if (!module) {
        SetErr(err, "module is null");
        return false;
    }
    auto* base = static_cast<uint8_t*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        SetErr(err, "not a PE image");
        return false;
    }
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        SetErr(err, "bad NT signature");
        return false;
    }
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size) {
        SetErr(err, "image has no import table");
        return false;
    }

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    const std::string want = BaseName(dllName);
    for (; desc->Name; ++desc) {
        const char* mod = reinterpret_cast<const char*>(base + desc->Name);
        if (!EqualsIgnoreCase(BaseName(mod), want)) continue;
        if (!desc->OriginalFirstThunk) {
            SetErr(err, "import descriptor has no name table");
            return false;
        }

        auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
        for (size_t i = 0; slots[i].u1.Function; ++i) {
            const bool isOrd = (names[i].u1.Ordinal & IMAGE_ORDINAL_FLAG) != 0;
            if (byOrdinal) {
                if (!isOrd || IMAGE_ORDINAL(names[i].u1.Ordinal) != ordinal) continue;
            } else {
                if (isOrd || !funcName || !*funcName) continue;
                auto* hint = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names[i].u1.AddressOfData);
                if (std::strcmp(reinterpret_cast<const char*>(hint->Name), funcName) != 0) continue;
            }
            out.slot = reinterpret_cast<void**>(&slots[i].u1.Function);
            out.original = *out.slot;
            return true;
        }
        SetErr(err, byOrdinal ? "import ordinal not found" : "imported function not found");
        return false;
    }
    SetErr(err, "imported module not found");
    return false;
}

} // namespace

// ---------- InlineHook ----------

struct InlineHook::Impl {
    void* target = nullptr;
    void* detour = nullptr;
    void* tramp = nullptr;
    size_t stolen = 0;
    size_t trampSize = 0;
    std::vector<uint8_t> original;
    std::vector<uint8_t> patch;
    bool enabled = false;

    bool ApplyPatch(bool on, std::string* err) {
        if (!target) return false;
        if (on == enabled) return true;
        std::vector<HANDLE> frozen;
        Freeze(frozen);
        if (on) RedirectThreads(frozen, reinterpret_cast<uintptr_t>(target), stolen,
                                reinterpret_cast<uintptr_t>(tramp), stolen);
        void* src = on ? static_cast<void*>(patch.data()) : static_cast<void*>(original.data());
        bool ok = WriteBytes(target, src, original.size(), err);
        if (ok) enabled = on;
        Thaw(frozen);
        return ok;
    }

    // 恢复原字节，并把仍停在 trampoline 里的线程送回目标函数，最后才释放它。
    void Reset() {
        if (!target) return;
        std::vector<HANDLE> frozen;
        Freeze(frozen);
        if (enabled) {
            std::string ignored;
            WriteBytes(target, original.data(), original.size(), &ignored);
            enabled = false;
        }
        if (tramp) RedirectThreads(frozen, reinterpret_cast<uintptr_t>(tramp), trampSize,
                                   reinterpret_cast<uintptr_t>(target), stolen);
        Thaw(frozen);
        if (tramp) VirtualFree(tramp, 0, MEM_RELEASE);
        target = nullptr;
        detour = nullptr;
        tramp = nullptr;
        stolen = 0;
        trampSize = 0;
        original.clear();
        patch.clear();
    }
};

InlineHook::InlineHook() noexcept : impl_(new Impl()) {}
InlineHook::~InlineHook() {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    impl_->Reset();
}

bool InlineHook::Attach(void* target, void* detour, void** original, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    if (!target || !detour) {
        SetErr(err, "target/detour is null");
        return false;
    }
    impl_->Reset();

    uint8_t head[32] = {};
    const size_t readable = ReadableRun(target, sizeof head);
    if (readable < kPatchLen) {
        SetErr(err, "target prologue is not readable");
        return false;
    }
    std::memcpy(head, target, readable);

    size_t stolen = 0;
    while (stolen < kPatchLen) {
        Insn ins;
        if (!Decode(head + stolen, readable - stolen, ins) || stolen + ins.len > readable) {
            char buf[80];
            std::snprintf(buf, sizeof buf, "unsupported instruction at +%zu", stolen);
            SetErr(err, buf);
            return false;
        }
        stolen += ins.len;
        if (stolen > 32) {
            SetErr(err, "prologue too long to relocate");
            return false;
        }
    }

    void* tramp = AllocNear(target, stolen + 16);
    if (!tramp) {
        SetErr(err, "VirtualAlloc(trampoline) failed");
        return false;
    }

    auto* dst = static_cast<uint8_t*>(tramp);
    if (!Relocate(head, stolen, dst, reinterpret_cast<uintptr_t>(target),
                  reinterpret_cast<uintptr_t>(tramp), err)) {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }

    // trampoline 末尾跳回 target+stolen
    std::vector<uint8_t> back =
        MakeJump(reinterpret_cast<uintptr_t>(tramp) + stolen,
                 reinterpret_cast<uintptr_t>(target) + stolen);
    std::memcpy(dst + stolen, back.data(), back.size());

    // 目标处：跳 detour，余下用 NOP 填满被搬走的长度
    std::vector<uint8_t> patch = MakeJump(reinterpret_cast<uintptr_t>(target),
                                          reinterpret_cast<uintptr_t>(detour));
    patch.resize(stolen, 0x90);

    std::vector<uint8_t> saved(head, head + stolen);
    std::vector<HANDLE> frozen;
    Freeze(frozen);
    // 已经停在目标开头的线程先挪进 trampoline，否则会撞上写了一半的跳转
    RedirectThreads(frozen, reinterpret_cast<uintptr_t>(target), stolen,
                    reinterpret_cast<uintptr_t>(tramp), stolen);
    if (!WriteBytes(target, patch.data(), patch.size(), err)) {
        Thaw(frozen);
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }
    Thaw(frozen);

    impl_->target = target;
    impl_->detour = detour;
    impl_->tramp = tramp;
    impl_->stolen = stolen;
    impl_->trampSize = stolen + back.size();
    impl_->original = std::move(saved);
    impl_->patch = std::move(patch);
    impl_->enabled = true;

    if (original) *original = tramp;
    return true;
}

bool InlineHook::Detach(std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    if (!impl_->target) return true;
    bool ok = true;
    if (impl_->enabled) {
        ok = impl_->ApplyPatch(false, err);
    }
    impl_->Reset();
    return ok;
}

bool InlineHook::Enable(std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    return impl_->target && impl_->ApplyPatch(true, err);
}

bool InlineHook::Disable(std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    return impl_->target && impl_->ApplyPatch(false, err);
}

bool InlineHook::Attached() const { return impl_->target != nullptr; }
bool InlineHook::Enabled() const { return impl_->enabled; }
void* InlineHook::Target() const { return impl_->target; }
void* InlineHook::Trampoline() const { return impl_->tramp; }

// ---------- IatHook ----------

struct IatHook::Impl {
    void** slot = nullptr;
    void* original = nullptr;
    void* detour = nullptr;
    bool enabled = false;

    void Reset() {
        if (slot && enabled) {
            std::string ignored;
            Set(false, &ignored);
        }
        slot = nullptr;
        original = nullptr;
        detour = nullptr;
        enabled = false;
    }

    bool Set(bool on, std::string* err) {
        if (!slot) return false;
        if (on == enabled) return true;
        if (!WriteSlot(slot, on ? detour : original, err)) return false;
        enabled = on;
        return true;
    }
};

IatHook::IatHook() noexcept : impl_(new Impl()) {}
IatHook::~IatHook() {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    impl_->Reset();
}

bool IatHook::Attach(void* module, const char* importedModule, const char* functionName, void* detour,
                     void** original, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    if (!detour) {
        SetErr(err, "detour is null");
        return false;
    }
    impl_->Reset();
    IatFound found;
    if (!FindIat(module, importedModule, functionName, 0, false, found, err)) return false;
    if (!WriteSlot(found.slot, detour, err)) return false;
    impl_->slot = found.slot;
    impl_->original = found.original;
    impl_->detour = detour;
    impl_->enabled = true;
    if (original) *original = found.original;
    return true;
}

bool IatHook::AttachOrdinal(void* module, const char* importedModule, unsigned ordinal, void* detour,
                            void** original, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    if (!detour) {
        SetErr(err, "detour is null");
        return false;
    }
    impl_->Reset();
    IatFound found;
    if (!FindIat(module, importedModule, nullptr, ordinal, true, found, err)) return false;
    if (!WriteSlot(found.slot, detour, err)) return false;
    impl_->slot = found.slot;
    impl_->original = found.original;
    impl_->detour = detour;
    impl_->enabled = true;
    if (original) *original = found.original;
    return true;
}

bool IatHook::Detach(std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    if (!impl_->slot) return true;
    bool ok = impl_->Set(false, err);
    impl_->slot = nullptr;
    impl_->original = nullptr;
    impl_->detour = nullptr;
    impl_->enabled = false;
    return ok;
}

bool IatHook::Enable(std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    return impl_->slot && impl_->Set(true, err);
}

bool IatHook::Disable(std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(g_lock);
    return impl_->slot && impl_->Set(false, err);
}

bool IatHook::Attached() const { return impl_->slot != nullptr; }
bool IatHook::Enabled() const { return impl_->enabled; }
void** IatHook::Slot() const { return impl_->slot; }

} // namespace xghook
