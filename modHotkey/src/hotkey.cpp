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

#include "xghotkey/xghotkey.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

namespace xghotkey {
namespace {

std::wstring Lower(std::wstring s) {
    for (auto& c : s) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

std::wstring Trim(const std::wstring& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

struct NamedKey {
    const wchar_t* name;
    uint32_t vk;
};

const NamedKey kNamedKeys[] = {
    {L"space", VK_SPACE},        {L"tab", VK_TAB},          {L"enter", VK_RETURN},
    {L"return", VK_RETURN},      {L"esc", VK_ESCAPE},       {L"escape", VK_ESCAPE},
    {L"backspace", VK_BACK},     {L"del", VK_DELETE},       {L"delete", VK_DELETE},
    {L"ins", VK_INSERT},         {L"insert", VK_INSERT},    {L"home", VK_HOME},
    {L"end", VK_END},            {L"pageup", VK_PRIOR},     {L"pgup", VK_PRIOR},
    {L"pagedown", VK_NEXT},      {L"pgdn", VK_NEXT},        {L"up", VK_UP},
    {L"down", VK_DOWN},          {L"left", VK_LEFT},        {L"right", VK_RIGHT},
    {L"capslock", VK_CAPITAL},   {L"printscreen", VK_SNAPSHOT}, {L"prtsc", VK_SNAPSHOT},
    {L"pause", VK_PAUSE},        {L"numlock", VK_NUMLOCK},  {L"scrolllock", VK_SCROLL},
    {L"volumeup", VK_VOLUME_UP}, {L"volumedown", VK_VOLUME_DOWN}, {L"volumemute", VK_VOLUME_MUTE},
    {L"mediaplaypause", VK_MEDIA_PLAY_PAUSE}, {L"medianext", VK_MEDIA_NEXT_TRACK},
    {L"mediaprev", VK_MEDIA_PREV_TRACK},
};

bool ParseVk(const std::wstring& raw, uint32_t& vk) {
    const std::wstring s = Lower(Trim(raw));
    if (s.empty()) return false;
    if (s.size() == 1) {
        const wchar_t c = s[0];
        if (c >= L'a' && c <= L'z') {
            vk = static_cast<uint32_t>(towupper(c));
            return true;
        }
        if (c >= L'0' && c <= L'9') {
            vk = static_cast<uint32_t>(c);
            return true;
        }
    }
    if (s.size() >= 2 && s[0] == L'f') {
        wchar_t* end = nullptr;
        const long n = wcstol(s.c_str() + 1, &end, 10);
        if (end && *end == L'\0' && n >= 1 && n <= 24) {
            vk = static_cast<uint32_t>(VK_F1 + n - 1);
            return true;
        }
    }
    for (const auto& item : kNamedKeys) {
        if (s == item.name) {
            vk = item.vk;
            return true;
        }
    }
    // 直接写 VK_0xNN 也认
    if (s.rfind(L"vk_0x", 0) == 0) {
        wchar_t* end = nullptr;
        const unsigned long n = wcstoul(s.c_str() + 5, &end, 16);
        if (end && *end == L'\0' && n > 0 && n <= 0xFF) {
            vk = static_cast<uint32_t>(n);
            return true;
        }
    }
    return false;
}

std::wstring VkName(uint32_t vk) {
    if (vk >= 'A' && vk <= 'Z') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= '0' && vk <= '9') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) {
        wchar_t buf[8];
        swprintf(buf, 8, L"F%u", static_cast<unsigned>(vk - VK_F1 + 1));
        return buf;
    }
    for (const auto& item : kNamedKeys) {
        if (item.vk == vk) {
            std::wstring n = item.name;
            if (!n.empty() && n[0] >= L'a' && n[0] <= L'z') n[0] = static_cast<wchar_t>(n[0] - L'a' + L'A');
            return n;
        }
    }
    wchar_t buf[16];
    swprintf(buf, 16, L"VK_0x%02X", vk);
    return buf;
}

constexpr UINT kAddMessage = WM_APP + 0x7A;
constexpr UINT kRemoveMessage = WM_APP + 0x7B;
constexpr UINT kClearMessage = WM_APP + 0x7C;
constexpr UINT kStopMessage = WM_APP + 0x7D;
constexpr wchar_t kManagerClass[] = L"XGHotkey.Manager";
constexpr wchar_t kProbeClass[] = L"XGHotkey.Probe";

struct Entry {
    Hotkey hotkey;
    HotkeyManager::Callback callback;
};

struct AddRequest {
    Hotkey hotkey;
    HotkeyManager::Callback callback;
    bool ok = false;
    DWORD error = 0;
};

} // namespace

bool ParseHotkey(const std::wstring& text, Hotkey& out, std::string* err) {
    if (err) err->clear();
    out = Hotkey{};
    const std::wstring trimmed = Trim(text);
    if (trimmed.empty()) {
        if (err) *err = "empty hotkey";
        return false;
    }

    std::vector<std::wstring> tokens;
    size_t start = 0;
    for (size_t i = 0; i <= trimmed.size(); ++i) {
        if (i == trimmed.size() || trimmed[i] == L'+' || trimmed[i] == L'-') {
            tokens.push_back(Trim(trimmed.substr(start, i - start)));
            start = i + 1;
        }
    }

    bool hasKey = false;
    for (const auto& tok : tokens) {
        if (tok.empty()) {
            if (err) *err = "empty hotkey token";
            return false;
        }
        const std::wstring low = Lower(tok);
        if (low == L"ctrl" || low == L"control") {
            out.modifiers |= kModCtrl;
        } else if (low == L"alt") {
            out.modifiers |= kModAlt;
        } else if (low == L"shift") {
            out.modifiers |= kModShift;
        } else if (low == L"win" || low == L"windows" || low == L"super" || low == L"meta") {
            out.modifiers |= kModWin;
        } else if (low == L"norepeat") {
            out.modifiers |= kModNoRepeat;
        } else {
            if (hasKey) {
                if (err) *err = "multiple keys in hotkey";
                return false;
            }
            uint32_t vk = 0;
            if (!ParseVk(tok, vk)) {
                if (err) *err = "unknown key in hotkey";
                return false;
            }
            out.vk = vk;
            hasKey = true;
        }
    }
    if (!hasKey || out.vk == 0) {
        if (err) *err = "hotkey has no key";
        return false;
    }
    return true;
}

std::wstring FormatHotkey(const Hotkey& hk) {
    std::wstring out;
    auto add = [&out](const wchar_t* part) {
        if (!out.empty()) out += L'+';
        out += part;
    };
    if (hk.modifiers & kModCtrl) add(L"Ctrl");
    if (hk.modifiers & kModAlt) add(L"Alt");
    if (hk.modifiers & kModShift) add(L"Shift");
    if (hk.modifiers & kModWin) add(L"Win");
    if (hk.modifiers & kModNoRepeat) add(L"NoRepeat");
    const std::wstring key = VkName(hk.vk);
    if (!out.empty()) out += L'+';
    out += key;
    return out;
}

bool IsHotkeyAvailable(const Hotkey& hk, std::string* err) {
    if (err) err->clear();
    if (hk.vk == 0) {
        if (err) *err = "invalid hotkey";
        return false;
    }
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = &DefWindowProcW;
    wc.hInstance = instance;
    wc.lpszClassName = kProbeClass;
    RegisterClassExW(&wc);
    HWND w = CreateWindowExW(0, kProbeClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance,
                             nullptr);
    if (!w) {
        if (err) *err = "create probe window failed";
        return false;
    }
    constexpr int kProbeId = 0x7F01;
    bool ok = false;
    if (RegisterHotKey(w, kProbeId, hk.modifiers, hk.vk)) {
        UnregisterHotKey(w, kProbeId);
        ok = true;
    } else {
        const DWORD code = GetLastError();
        if (err) {
            *err = (code == ERROR_HOTKEY_ALREADY_REGISTERED ? "already registered ("
                                                             : "register hotkey failed (") +
                   std::to_string(static_cast<unsigned long>(code)) + ")";
        }
    }
    DestroyWindow(w);
    return ok;
}

struct HotkeyManager::Impl {
    std::thread thread;
    std::mutex mu;
    std::condition_variable cv;
    HWND hwnd = nullptr;
    bool ready = false;
    std::atomic<bool> running{false};
    std::unordered_map<int, Entry> entries;
    std::atomic<int> nextId{1};

    ~Impl() { Stop(); }

    void Stop() {
        if (thread.joinable()) {
            HWND w = nullptr;
            {
                std::lock_guard<std::mutex> lk(mu);
                w = hwnd;
            }
            if (w) PostMessageW(w, kStopMessage, 0, 0);
            thread.join();
        }
        running = false;
    }

    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case kAddMessage: {
            auto* req = reinterpret_cast<AddRequest*>(lp);
            const int id = static_cast<int>(wp);
            if (!req) return 0;
            if (RegisterHotKey(hwnd, id, req->hotkey.modifiers, req->hotkey.vk)) {
                req->ok = true;
                if (self) {
                    std::lock_guard<std::mutex> lk(self->mu);
                    Entry e;
                    e.hotkey = req->hotkey;
                    e.callback = std::move(req->callback);
                    self->entries[id] = std::move(e);
                }
            } else {
                req->ok = false;
                req->error = GetLastError();
            }
            return req->ok ? 1 : 0;
        }
        case kRemoveMessage: {
            const int id = static_cast<int>(wp);
            UnregisterHotKey(hwnd, id);
            if (self) {
                std::lock_guard<std::mutex> lk(self->mu);
                self->entries.erase(id);
            }
            return 1;
        }
        case kClearMessage: {
            if (self) {
                std::lock_guard<std::mutex> lk(self->mu);
                for (const auto& kv : self->entries) UnregisterHotKey(hwnd, kv.first);
                self->entries.clear();
            }
            return 1;
        }
        case kStopMessage: {
            if (self) {
                std::lock_guard<std::mutex> lk(self->mu);
                for (const auto& kv : self->entries) UnregisterHotKey(hwnd, kv.first);
                self->entries.clear();
            }
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_HOTKEY: {
            if (!self) return 0;
            const int id = static_cast<int>(wp);
            Hotkey hk;
            HotkeyManager::Callback cb;
            {
                std::lock_guard<std::mutex> lk(self->mu);
                auto it = self->entries.find(id);
                if (it == self->entries.end()) return 0;
                hk = it->second.hotkey;
                cb = it->second.callback;
            }
            if (cb) cb(id, hk);
            return 0;
        }
        case WM_DESTROY: {
            if (self) {
                std::lock_guard<std::mutex> lk(self->mu);
                self->hwnd = nullptr;
            }
            PostQuitMessage(0);
            return 0;
        }
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
    }

    void Run() {
        HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = &Impl::Proc;
        wc.hInstance = instance;
        wc.lpszClassName = kManagerClass;
        RegisterClassExW(&wc);

        HWND w = CreateWindowExW(0, kManagerClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                 instance, this);
        running = true;
        {
            std::lock_guard<std::mutex> lk(mu);
            hwnd = w;
            ready = true;
        }
        cv.notify_all();
        if (!w) {
            running = false;
            return;
        }

        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        running = false;
    }
};

HotkeyManager::HotkeyManager() noexcept : impl_(new Impl()) {}
HotkeyManager::~HotkeyManager() { Stop(); }

bool HotkeyManager::Start(std::string* err) {
    if (err) err->clear();
    Stop();
    impl_.reset(new Impl());
    impl_->thread = std::thread([this] { impl_->Run(); });

    std::unique_lock<std::mutex> lk(impl_->mu);
    impl_->cv.wait_for(lk, std::chrono::seconds(3), [this] { return impl_->ready; });
    if (!impl_->hwnd) {
        if (err) *err = "create hotkey message window failed";
        return false;
    }
    return true;
}

void HotkeyManager::Stop() {
    if (!impl_) return;
    impl_->Stop();
    impl_.reset();
}

bool HotkeyManager::Running() const { return impl_ && impl_->running.load(); }

int HotkeyManager::Register(const Hotkey& hk, Callback cb, std::string* err) {
    if (err) err->clear();
    if (!impl_ || !Running()) {
        if (err) *err = "hotkey manager not started";
        return 0;
    }
    if (hk.vk == 0) {
        if (err) *err = "invalid hotkey";
        return 0;
    }
    HWND w = nullptr;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        w = impl_->hwnd;
    }
    if (!w) {
        if (err) *err = "hotkey window unavailable";
        return 0;
    }

    int id = impl_->nextId.fetch_add(1);
    if (id <= 0 || id >= 0xBFFF) {
        impl_->nextId.store(2);
        id = 1;
    }

    AddRequest req;
    req.hotkey = hk;
    req.callback = std::move(cb);
    if (!SendMessageW(w, kAddMessage, static_cast<WPARAM>(id), reinterpret_cast<LPARAM>(&req))) {
        if (err) {
            *err = "register hotkey failed (" +
                   std::to_string(static_cast<unsigned long>(req.error ? req.error : GetLastError())) +
                   ")";
        }
        return 0;
    }
    return id;
}

bool HotkeyManager::Unregister(int id) {
    if (!impl_ || id <= 0) return false;
    HWND w = nullptr;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->entries.find(id) == impl_->entries.end()) return false;
        w = impl_->hwnd;
    }
    if (!w) return false;
    return SendMessageW(w, kRemoveMessage, static_cast<WPARAM>(id), 0) != 0;
}

void HotkeyManager::UnregisterAll() {
    if (!impl_) return;
    HWND w = nullptr;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        w = impl_->hwnd;
    }
    if (w) SendMessageW(w, kClearMessage, 0, 0);
}

bool HotkeyManager::IsRegistered(int id) const {
    if (!impl_) return false;
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->entries.find(id) != impl_->entries.end();
}

std::vector<int> HotkeyManager::RegisteredIds() const {
    std::vector<int> out;
    if (!impl_) return out;
    std::lock_guard<std::mutex> lk(impl_->mu);
    out.reserve(impl_->entries.size());
    for (const auto& kv : impl_->entries) out.push_back(kv.first);
    return out;
}

} // namespace xghotkey