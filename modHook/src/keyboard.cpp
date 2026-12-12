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

#include "xghook/keyboard.h"

#include "keyboard_filter.h"
#include "kbd_proto.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>

namespace xghook {
namespace {

constexpr UINT kStopMessage = WM_APP + 0x2B;
constexpr int kReadyTimeoutMs = 3000;

void SetErr(std::string* err, const char* what, DWORD code = 0) {
    if (!err) return;
    char buf[32];
    std::snprintf(buf, sizeof buf, " (0x%08lx)", static_cast<unsigned long>(code));
    *err = what ? what : "";
    if (code) *err += buf;
}

// ---------- 低级钩子 ----------

namespace {
// GetProcAddress 拿到的是 FARPROC，直接转函数指针 GCC 会给 -Wcast-function-type 警告，
// 过一层 void* 是两边都认的写法。
HOOKPROC AsHookProc(FARPROC p) {
    return reinterpret_cast<HOOKPROC>(reinterpret_cast<void*>(p));
}
} // namespace

detail::KeyFilter g_llFilter;
std::atomic<uint64_t> g_llBlocked{0};
std::atomic<uint64_t> g_llInjected{0};

void SendKey(int vk, bool up) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = static_cast<WORD>(vk);
    in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC));
    in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    SendInput(1, &in, sizeof in);
}

LRESULT CALLBACK LlProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        const bool down = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);
        const int vk = static_cast<int>(kb->vkCode);

        if (kb->flags & LLKHF_INJECTED) {
            // 自己补发出去的事件又回来了，只同步按键状态
            if (down) {
                g_llFilter.NoteDown(vk);
            } else {
                g_llFilter.NoteUp(vk);
            }
            return CallNextHookEx(nullptr, code, wp, lp);
        }

        const detail::KeyDecision d = down ? g_llFilter.OnDown(vk) : g_llFilter.OnUp(vk);
        if (d.injectDown) {
            SendKey(d.injectDown, false);
            ++g_llInjected;
        }
        if (d.injectUp) SendKey(d.injectUp, true);
        if (d.swallow) {
            ++g_llBlocked;
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

} // namespace

struct KeyboardHook::Impl {
    std::thread th;
    std::mutex mu;
    std::condition_variable cv;
    bool ready = false;
    bool ok = false;
    DWORD tid = 0;
    DWORD errCode = 0;
    HHOOK hook = nullptr;
    std::atomic<bool> running{false};

    void Run() {
        MSG msg;
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE); // 先建消息队列，钩子才有地方投递

        HHOOK h = SetWindowsHookExW(WH_KEYBOARD_LL, LlProc, nullptr, 0);
        const DWORD code = h ? 0 : GetLastError();
        {
            std::lock_guard<std::mutex> lk(mu);
            tid = GetCurrentThreadId();
            hook = h;
            errCode = code;
            ok = h != nullptr;
            ready = true;
        }
        cv.notify_all();
        if (!h) return;

        running = true;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == kStopMessage) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        running = false;
        UnhookWindowsHookEx(h);
        {
            std::lock_guard<std::mutex> lk(mu);
            hook = nullptr;
        }
    }
};

KeyboardHook::KeyboardHook() noexcept : impl_(new Impl()) {}

KeyboardHook::~KeyboardHook() { Stop(); }

bool KeyboardHook::Start(const std::vector<int>& keys, std::string* err) {
    Stop();
    impl_.reset(new Impl());

    g_llFilter.Reset();
    g_llFilter.SetDeferModifiers(true);
    g_llFilter.SetBlocked(keys.data(), keys.size());
    g_llBlocked = 0;
    g_llInjected = 0;

    impl_->th = std::thread([this] { impl_->Run(); });

    std::unique_lock<std::mutex> lk(impl_->mu);
    if (!impl_->cv.wait_for(lk, std::chrono::milliseconds(kReadyTimeoutMs),
                            [this] { return impl_->ready; })) {
        lk.unlock();
        Stop();
        SetErr(err, "mouse/keyboard hook thread did not start");
        return false;
    }
    if (!impl_->ok) {
        const DWORD code = impl_->errCode;
        lk.unlock();
        Stop();
        SetErr(err, "SetWindowsHookEx(WH_KEYBOARD_LL) failed", code);
        return false;
    }
    return true;
}

void KeyboardHook::Stop() {
    if (!impl_) return;
    if (impl_->th.joinable()) {
        DWORD tid = 0;
        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            tid = impl_->tid;
        }
        if (tid) PostThreadMessageW(tid, kStopMessage, 0, 0);
        impl_->th.join();
    }
    impl_.reset();
}

bool KeyboardHook::Running() const {
    return impl_ && impl_->running.load();
}

uint64_t KeyboardHook::Blocked() const { return g_llBlocked.load(); }

uint64_t KeyboardHook::Injected() const { return g_llInjected.load(); }

// ---------- 高级钩子 ----------

struct KeyboardHookGlobal::Impl {
    std::thread th;
    std::mutex mu;
    std::condition_variable cv;
    bool ready = false;
    bool ok = false;
    DWORD tid = 0;
    DWORD errCode = 0;
    std::atomic<bool> running{false};

    HANDLE map = nullptr;
    kbd::Config* cfg = nullptr;
    HMODULE dll = nullptr;
    HOOKPROC proc = nullptr;

    void Run() {
        MSG msg;
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);

        HHOOK h = SetWindowsHookExW(WH_KEYBOARD, proc, dll, 0);
        const DWORD code = h ? 0 : GetLastError();
        {
            std::lock_guard<std::mutex> lk(mu);
            tid = GetCurrentThreadId();
            errCode = code;
            ok = h != nullptr;
            ready = true;
        }
        cv.notify_all();
        if (!h) return;

        running = true;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == kStopMessage) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        running = false;
        UnhookWindowsHookEx(h);
    }
};

KeyboardHookGlobal::KeyboardHookGlobal() noexcept : impl_(new Impl()) {}

KeyboardHookGlobal::~KeyboardHookGlobal() { Stop(); }

bool KeyboardHookGlobal::Start(const std::wstring& dllPath, const std::vector<int>& keys,
                               std::string* err) {
    Stop();
    impl_.reset(new Impl());

    if (dllPath.empty()) {
        SetErr(err, "kbd dll path is empty");
        return false;
    }
    if (keys.size() > kbd::kMaxKeys) {
        SetErr(err, "too many keys (max 16)");
        return false;
    }

    if (!LoadLibraryW(dllPath.c_str())) {
        SetErr(err, "LoadLibrary(kbd dll) failed", GetLastError());
        Stop();
        return false;
    }
    impl_->dll = GetModuleHandleW(dllPath.c_str());
    if (!impl_->dll) {
        SetErr(err, "kbd dll handle is null", GetLastError());
        Stop();
        return false;
    }
    impl_->proc = AsHookProc(GetProcAddress(impl_->dll, kbd::kProcName));
    if (!impl_->proc) {
        SetErr(err, "kbd dll does not export XghookKbdProc", GetLastError());
        Stop();
        return false;
    }

    impl_->map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                    sizeof(kbd::Config), kbd::kMappingName);
    if (!impl_->map) {
        SetErr(err, "CreateFileMapping(kbd cfg) failed", GetLastError());
        Stop();
        return false;
    }
    impl_->cfg = static_cast<kbd::Config*>(MapViewOfFile(impl_->map, FILE_MAP_ALL_ACCESS, 0, 0,
                                                         sizeof(kbd::Config)));
    if (!impl_->cfg) {
        SetErr(err, "MapViewOfFile(kbd cfg) failed", GetLastError());
        Stop();
        return false;
    }

    kbd::Config* cfg = impl_->cfg;
    cfg->magic = kbd::kMagic;
    cfg->version = static_cast<uint32_t>(GetTickCount());
    cfg->ownerPid = GetCurrentProcessId();
    cfg->enabled = 1;
    cfg->keyCount = static_cast<uint32_t>(keys.size());
    for (size_t i = 0; i < keys.size(); ++i) cfg->keys[i] = keys[i];

    impl_->th = std::thread([this] { impl_->Run(); });

    std::unique_lock<std::mutex> lk(impl_->mu);
    if (!impl_->cv.wait_for(lk, std::chrono::milliseconds(kReadyTimeoutMs),
                            [this] { return impl_->ready; })) {
        lk.unlock();
        Stop();
        SetErr(err, "keyboard hook thread did not start");
        return false;
    }
    if (!impl_->ok) {
        const DWORD code = impl_->errCode;
        lk.unlock();
        Stop();
        SetErr(err, "SetWindowsHookEx(WH_KEYBOARD) failed", code);
        return false;
    }
    return true;
}

void KeyboardHookGlobal::Stop() {
    if (!impl_) return;

    if (impl_->cfg) {
        impl_->cfg->enabled = 0;
        ++impl_->cfg->version;
    }
    if (impl_->th.joinable()) {
        DWORD tid = 0;
        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            tid = impl_->tid;
        }
        if (tid) PostThreadMessageW(tid, kStopMessage, 0, 0);
        impl_->th.join();
    }
    if (impl_->cfg) {
        UnmapViewOfFile(impl_->cfg);
        impl_->cfg = nullptr;
    }
    if (impl_->map) {
        CloseHandle(impl_->map);
        impl_->map = nullptr;
    }
    if (impl_->dll) {
        FreeLibrary(impl_->dll);
        impl_->dll = nullptr;
    }
    impl_.reset();
}

bool KeyboardHookGlobal::Running() const { return impl_ && impl_->running.load(); }

} // namespace xghook
