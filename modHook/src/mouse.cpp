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

#include "xghook/mouse.h"

#include "mouse_filter.h"
#include "mouse_proto.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>

namespace xghook {
namespace {

constexpr UINT kStopMessage = WM_APP + 0x2C;
constexpr int kReadyTimeoutMs = 3000;

void SetErr(std::string* err, const char* what, DWORD code = 0) {
    if (!err) return;
    char buf[32];
    std::snprintf(buf, sizeof buf, " (0x%08lx)", static_cast<unsigned long>(code));
    *err = what ? what : "";
    if (code) *err += buf;
}

HOOKPROC AsHookProc(FARPROC p) {
    return reinterpret_cast<HOOKPROC>(reinterpret_cast<void*>(p));
}

// ---------- 低级钩子 ----------

detail::MouseFilter g_llFilter;
std::atomic<uint64_t> g_llBlocked{0};

LRESULT CALLBACK LlProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        const unsigned msg = static_cast<unsigned>(wp);
        const int b = detail::MouseFilter::ButtonFromMessage(msg, HIWORD(ms->mouseData));
        if (b >= 0 && !(ms->flags & LLMHF_INJECTED)) {
            detail::MouseDecision d;
            if (detail::MouseFilter::IsDownMessage(msg)) {
                d = g_llFilter.OnDown(b, detail::MouseFilter::ModifiersDown());
            } else {
                d = g_llFilter.OnUp(b);
            }
            if (d.swallow) {
                ++g_llBlocked;
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

} // namespace

struct MouseHook::Impl {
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
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);   // 先建消息队列，钩子才有地方投递

        HHOOK h = SetWindowsHookExW(WH_MOUSE_LL, LlProc, nullptr, 0);
        const DWORD code = h ? 0 : GetLastError();
        running = true;
        {
            std::lock_guard<std::mutex> lk(mu);
            tid = GetCurrentThreadId();
            hook = h;
            errCode = code;
            ok = h != nullptr;
            ready = true;
        }
        cv.notify_all();
        if (!h) {
            running = false;
            return;
        }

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

MouseHook::MouseHook() noexcept : impl_(new Impl()) {}

MouseHook::~MouseHook() { Stop(); }

bool MouseHook::Start(const std::vector<MouseButton>& buttons, std::string* err) {
    Stop();
    impl_.reset(new Impl());

    g_llFilter.Reset();
    std::vector<int> raw;
    raw.reserve(buttons.size());
    for (MouseButton b : buttons) raw.push_back(static_cast<int>(b));
    g_llFilter.SetBlocked(raw.data(), raw.size());
    g_llBlocked = 0;

    impl_->th = std::thread([this] { impl_->Run(); });

    std::unique_lock<std::mutex> lk(impl_->mu);
    if (!impl_->cv.wait_for(lk, std::chrono::milliseconds(kReadyTimeoutMs),
                            [this] { return impl_->ready; })) {
        lk.unlock();
        Stop();
        SetErr(err, "mouse hook thread did not start");
        return false;
    }
    if (!impl_->ok) {
        const DWORD code = impl_->errCode;
        lk.unlock();
        Stop();
        SetErr(err, "SetWindowsHookEx(WH_MOUSE_LL) failed", code);
        return false;
    }
    return true;
}

void MouseHook::Stop() {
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

bool MouseHook::Running() const { return impl_ && impl_->running.load(); }

uint64_t MouseHook::Blocked() const { return g_llBlocked.load(); }

// ---------- 高级钩子 ----------

struct MouseHookGlobal::Impl {
    std::thread th;
    std::mutex mu;
    std::condition_variable cv;
    bool ready = false;
    bool ok = false;
    DWORD tid = 0;
    DWORD errCode = 0;
    std::atomic<bool> running{false};

    HANDLE map = nullptr;
    mouse::Config* cfg = nullptr;
    HMODULE dll = nullptr;
    HOOKPROC proc = nullptr;

    void Run() {
        MSG msg;
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);

        HHOOK h = SetWindowsHookExW(WH_MOUSE, proc, dll, 0);
        const DWORD code = h ? 0 : GetLastError();
        running = true;
        {
            std::lock_guard<std::mutex> lk(mu);
            tid = GetCurrentThreadId();
            errCode = code;
            ok = h != nullptr;
            ready = true;
        }
        cv.notify_all();
        if (!h) {
            running = false;
            return;
        }

        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == kStopMessage) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        running = false;
        UnhookWindowsHookEx(h);
    }
};

MouseHookGlobal::MouseHookGlobal() noexcept : impl_(new Impl()) {}

MouseHookGlobal::~MouseHookGlobal() { Stop(); }

bool MouseHookGlobal::Start(const std::wstring& dllPath, const std::vector<MouseButton>& buttons,
                            std::string* err) {
    Stop();
    impl_.reset(new Impl());

    if (dllPath.empty()) {
        SetErr(err, "mouse dll path is empty");
        return false;
    }
    if (buttons.size() > mouse::kMaxButtons) {
        SetErr(err, "too many mouse buttons (max 8)");
        return false;
    }

    if (!LoadLibraryW(dllPath.c_str())) {
        SetErr(err, "LoadLibrary(mouse dll) failed", GetLastError());
        Stop();
        return false;
    }
    impl_->dll = GetModuleHandleW(dllPath.c_str());
    if (!impl_->dll) {
        SetErr(err, "mouse dll handle is null", GetLastError());
        Stop();
        return false;
    }
    impl_->proc = AsHookProc(GetProcAddress(impl_->dll, mouse::kProcName));
    if (!impl_->proc) {
        SetErr(err, "mouse dll does not export XghookMouseProc", GetLastError());
        Stop();
        return false;
    }

    impl_->map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                    sizeof(mouse::Config), mouse::kMappingName);
    if (!impl_->map) {
        SetErr(err, "CreateFileMapping(mouse cfg) failed", GetLastError());
        Stop();
        return false;
    }
    impl_->cfg = static_cast<mouse::Config*>(
        MapViewOfFile(impl_->map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(mouse::Config)));
    if (!impl_->cfg) {
        SetErr(err, "MapViewOfFile(mouse cfg) failed", GetLastError());
        Stop();
        return false;
    }

    mouse::Config* cfg = impl_->cfg;
    cfg->magic = mouse::kMagic;
    cfg->version = static_cast<uint32_t>(GetTickCount());
    cfg->ownerPid = GetCurrentProcessId();
    cfg->enabled = 1;
    cfg->buttonCount = static_cast<uint32_t>(buttons.size());
    for (size_t i = 0; i < buttons.size(); ++i) cfg->buttons[i] = static_cast<int32_t>(buttons[i]);

    impl_->th = std::thread([this] { impl_->Run(); });

    std::unique_lock<std::mutex> lk(impl_->mu);
    if (!impl_->cv.wait_for(lk, std::chrono::milliseconds(kReadyTimeoutMs),
                            [this] { return impl_->ready; })) {
        lk.unlock();
        Stop();
        SetErr(err, "mouse hook thread did not start");
        return false;
    }
    if (!impl_->ok) {
        const DWORD code = impl_->errCode;
        lk.unlock();
        Stop();
        SetErr(err, "SetWindowsHookEx(WH_MOUSE) failed", code);
        return false;
    }
    return true;
}

void MouseHookGlobal::Stop() {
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

bool MouseHookGlobal::Running() const { return impl_ && impl_->running.load(); }

} // namespace xghook