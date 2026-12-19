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
constexpr UINT kFireMessage = WM_APP + 0x7E;
constexpr UINT_PTR kHoldTimer = 0x7F10;
constexpr wchar_t kManagerClass[] = L"XGHotkey.Manager";
constexpr wchar_t kProbeClass[] = L"XGHotkey.Probe";

enum class EntryKind { Normal, Hold, Sequence };

struct Entry {
    Hotkey hotkey;
    HotkeyManager::Callback callback;
    EntryKind kind = EntryKind::Normal;
    uint32_t holdMs = 0;
    bool holdActive = false;
    ULONGLONG holdStart = 0;
    std::vector<Hotkey> sequence;
    size_t seqIndex = 0;
    ULONGLONG seqDeadline = 0;
    uint32_t seqTimeoutMs = 2000;
};

struct AddRequest {
    Hotkey hotkey;
    HotkeyManager::Callback callback;
    EntryKind kind = EntryKind::Normal;
    uint32_t holdMs = 0;
    std::vector<Hotkey> sequence;
    uint32_t timeoutMs = 2000;
    bool ok = false;
    DWORD error = 0;
};

thread_local void* g_hookImpl = nullptr;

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

bool ParseHotkeySequence(const std::wstring& text, std::vector<Hotkey>& out, std::string* err) {
    if (err) err->clear();
    out.clear();
    std::vector<std::wstring> parts;
    std::wstring cur;
    const std::wstring trimmed = Trim(text);
    if (trimmed.empty()) {
        if (err) *err = "empty hotkey sequence";
        return false;
    }
    for (size_t i = 0; i < trimmed.size(); ++i) {
        const wchar_t c = trimmed[i];
        if (c == L',' || (c == L'-' && i + 1 < trimmed.size() && trimmed[i + 1] == L'>')) {
            if (c == L'-') ++i;
            parts.push_back(Trim(cur));
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    parts.push_back(Trim(cur));
    for (const auto& part : parts) {
        if (part.empty()) {
            if (err) *err = "empty step in hotkey sequence";
            out.clear();
            return false;
        }
        Hotkey hk;
        std::string stepErr;
        if (!ParseHotkey(part, hk, &stepErr)) {
            if (err) *err = "bad step in hotkey sequence: " + stepErr;
            out.clear();
            return false;
        }
        out.push_back(hk);
    }
    if (out.size() < 2) {
        if (err) *err = "hotkey sequence needs at least two steps";
        out.clear();
        return false;
    }
    return true;
}

std::wstring FormatHotkeySequence(const std::vector<Hotkey>& sequence) {
    std::wstring out;
    for (size_t i = 0; i < sequence.size(); ++i) {
        if (i) out += L", ";
        out += FormatHotkey(sequence[i]);
    }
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
    HHOOK hook = nullptr;
    uint32_t modState = 0;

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

    void InstallHook() {
        modState = 0;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) modState |= kModCtrl;
        if (GetAsyncKeyState(VK_MENU) & 0x8000) modState |= kModAlt;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) modState |= kModShift;
        if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) {
            modState |= kModWin;
        }
        g_hookImpl = this;
        hook = SetWindowsHookExW(WH_KEYBOARD_LL, &Impl::HookProc, GetModuleHandleW(nullptr), 0);
        if (!hook) g_hookImpl = nullptr;
    }

    void HandleSequenceKey(uint32_t vk, uint32_t mods) {
        const ULONGLONG now = GetTickCount64();
        std::vector<int> fire;
        HWND w = nullptr;
        {
            std::lock_guard<std::mutex> lk(mu);
            w = hwnd;
            const uint32_t curMods = mods & 0x000F;
            for (auto& kv : entries) {
                Entry& e = kv.second;
                if (e.kind != EntryKind::Sequence || e.sequence.empty() || !e.callback) continue;
                if (e.seqIndex > 0 && now > e.seqDeadline) e.seqIndex = 0;
                if (e.seqIndex >= e.sequence.size()) e.seqIndex = 0;
                auto matches = [&](const Hotkey& x) {
                    return (x.modifiers & 0x000F) == curMods && x.vk == vk;
                };
                if (matches(e.sequence[e.seqIndex])) {
                    ++e.seqIndex;
                    if (e.seqIndex >= e.sequence.size()) {
                        e.seqIndex = 0;
                        e.seqDeadline = 0;
                        e.hotkey = e.sequence.back();
                        fire.push_back(kv.first);
                    } else {
                        e.seqDeadline = now + e.seqTimeoutMs;
                    }
                } else if (e.seqIndex > 0) {
                    if (matches(e.sequence[0])) {
                        e.seqIndex = 1;
                        e.seqDeadline = now + e.seqTimeoutMs;
                    } else {
                        e.seqIndex = 0;
                        e.seqDeadline = 0;
                    }
                }
            }
        }
        if (w) {
            for (int id : fire) PostMessageW(w, kFireMessage, static_cast<WPARAM>(id), 0);
        }
    }

    void OnKey(WPARAM wp, const KBDLLHOOKSTRUCT* kb) {
        if (!kb) return;
        const bool down = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);
        const bool up = (wp == WM_KEYUP || wp == WM_SYSKEYUP);
        if (!down && !up) return;
        const uint32_t vk = kb->vkCode;
        uint32_t bit = 0;
        switch (vk) {
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL:
            bit = kModCtrl;
            break;
        case VK_MENU:
        case VK_LMENU:
        case VK_RMENU:
            bit = kModAlt;
            break;
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT:
            bit = kModShift;
            break;
        case VK_LWIN:
        case VK_RWIN:
            bit = kModWin;
            break;
        default:
            break;
        }
        if (bit) {
            if (down) modState |= bit;
            else modState &= ~bit;
            return;
        }
        if (down) HandleSequenceKey(vk, modState);
    }

    static LRESULT CALLBACK HookProc(int code, WPARAM wp, LPARAM lp) {
        if (code == HC_ACTION && g_hookImpl) {
            auto* self = static_cast<Impl*>(g_hookImpl);
            self->OnKey(wp, reinterpret_cast<KBDLLHOOKSTRUCT*>(lp));
        }
        return CallNextHookEx(nullptr, code, wp, lp);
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
            if (req->kind == EntryKind::Sequence) {
                if (!self || !self->hook) {
                    req->ok = false;
                    req->error = ERROR_INVALID_FUNCTION;
                    return 0;
                }
                Entry e;
                e.kind = EntryKind::Sequence;
                e.callback = std::move(req->callback);
                e.sequence = std::move(req->sequence);
                e.seqTimeoutMs = req->timeoutMs ? req->timeoutMs : 2000;
                e.hotkey = e.sequence.empty() ? req->hotkey : e.sequence.back();
                {
                    std::lock_guard<std::mutex> lk(self->mu);
                    self->entries[id] = std::move(e);
                }
                req->ok = true;
                return 1;
            }
            const UINT mods = req->hotkey.modifiers |
                              (req->kind == EntryKind::Hold ? static_cast<UINT>(kModNoRepeat) : 0);
            if (RegisterHotKey(hwnd, id, mods, req->hotkey.vk)) {
                req->ok = true;
                if (self) {
                    std::lock_guard<std::mutex> lk(self->mu);
                    Entry e;
                    e.hotkey = req->hotkey;
                    e.callback = std::move(req->callback);
                    e.kind = req->kind;
                    e.holdMs = req->holdMs;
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
            if (self) {
                std::lock_guard<std::mutex> lk(self->mu);
                auto it = self->entries.find(id);
                if (it == self->entries.end()) return 0;
                const EntryKind kind = it->second.kind;
                self->entries.erase(it);
                if (kind != EntryKind::Sequence) UnregisterHotKey(hwnd, id);
            } else {
                UnregisterHotKey(hwnd, id);
            }
            return 1;
        }
        case kClearMessage: {
            if (self) {
                std::lock_guard<std::mutex> lk(self->mu);
                for (const auto& kv : self->entries) {
                    if (kv.second.kind != EntryKind::Sequence) UnregisterHotKey(hwnd, kv.first);
                }
                self->entries.clear();
            }
            KillTimer(hwnd, kHoldTimer);
            return 1;
        }
        case kStopMessage: {
            if (self) {
                std::lock_guard<std::mutex> lk(self->mu);
                for (const auto& kv : self->entries) {
                    if (kv.second.kind != EntryKind::Sequence) UnregisterHotKey(hwnd, kv.first);
                }
                self->entries.clear();
            }
            KillTimer(hwnd, kHoldTimer);
            DestroyWindow(hwnd);
            return 0;
        }
        case kFireMessage:
        case WM_HOTKEY: {
            if (!self) return 0;
            const int id = static_cast<int>(wp);
            Hotkey hk;
            HotkeyManager::Callback cb;
            {
                std::lock_guard<std::mutex> lk(self->mu);
                auto it = self->entries.find(id);
                if (it == self->entries.end()) return 0;
                if (msg == WM_HOTKEY && it->second.kind == EntryKind::Hold) {
                    it->second.holdActive = true;
                    it->second.holdStart = GetTickCount64();
                    SetTimer(hwnd, kHoldTimer, 10, nullptr);
                    return 0;
                }
                hk = it->second.hotkey;
                cb = it->second.callback;
            }
            if (cb) cb(id, hk);
            return 0;
        }
        case WM_TIMER: {
            if (wp != kHoldTimer || !self) break;
            struct FireItem {
                int id;
                Hotkey hk;
                HotkeyManager::Callback cb;
            };
            std::vector<FireItem> fires;
            {
                std::lock_guard<std::mutex> lk(self->mu);
                bool anyPending = false;
                const ULONGLONG now = GetTickCount64();
                for (auto& kv : self->entries) {
                    Entry& e = kv.second;
                    if (e.kind != EntryKind::Hold || !e.holdActive) continue;
                    const bool down = (GetAsyncKeyState(static_cast<int>(e.hotkey.vk)) & 0x8000) != 0;
                    if (!down) {
                        e.holdActive = false;
                        continue;
                    }
                    if (now - e.holdStart >= e.holdMs) {
                        e.holdActive = false;
                        if (e.callback) fires.push_back({kv.first, e.hotkey, e.callback});
                    } else {
                        anyPending = true;
                    }
                }
                if (!anyPending) KillTimer(hwnd, kHoldTimer);
            }
            for (auto& f : fires) {
                if (f.cb) f.cb(f.id, f.hk);
            }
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
        return 0;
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
        InstallHook();

        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (hook) {
            UnhookWindowsHookEx(hook);
            hook = nullptr;
        }
        if (g_hookImpl == this) g_hookImpl = nullptr;
        running = false;
    }
};

namespace {
int DispatchAdd(HWND w, std::atomic<int>& nextId, AddRequest& req, std::string* err) {
    if (!w) {
        if (err) *err = "hotkey window unavailable";
        return 0;
    }
    int id = nextId.fetch_add(1);
    if (id <= 0 || id >= 0xBFFF) {
        nextId.store(2);
        id = 1;
    }
    if (!SendMessageW(w, kAddMessage, static_cast<WPARAM>(id), reinterpret_cast<LPARAM>(&req))) {
        if (err) {
            *err = (req.kind == EntryKind::Sequence ? "register hotkey sequence failed ("
                                                    : "register hotkey failed (") +
                   std::to_string(static_cast<unsigned long>(req.error ? req.error : GetLastError())) +
                   ")";
        }
        return 0;
    }
    return id;
}
} // namespace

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
    AddRequest req;
    req.hotkey = hk;
    req.callback = std::move(cb);
    req.kind = EntryKind::Normal;
    return DispatchAdd(w, impl_->nextId, req, err);
}

int HotkeyManager::RegisterHold(const Hotkey& hk, uint32_t holdMs, Callback cb, std::string* err) {
    if (err) err->clear();
    if (!impl_ || !Running()) {
        if (err) *err = "hotkey manager not started";
        return 0;
    }
    if (hk.vk == 0) {
        if (err) *err = "invalid hotkey";
        return 0;
    }
    if (holdMs == 0) {
        if (err) *err = "hold time must be greater than zero";
        return 0;
    }
    HWND w = nullptr;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        w = impl_->hwnd;
    }
    AddRequest req;
    req.hotkey = hk;
    req.callback = std::move(cb);
    req.kind = EntryKind::Hold;
    req.holdMs = holdMs;
    return DispatchAdd(w, impl_->nextId, req, err);
}

int HotkeyManager::RegisterSequence(const std::wstring& text, Callback cb, uint32_t timeoutMs,
                                    std::string* err) {
    if (err) err->clear();
    if (!impl_ || !Running()) {
        if (err) *err = "hotkey manager not started";
        return 0;
    }
    std::vector<Hotkey> steps;
    if (!ParseHotkeySequence(text, steps, err)) return 0;
    HWND w = nullptr;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        w = impl_->hwnd;
    }
    AddRequest req;
    req.kind = EntryKind::Sequence;
    req.callback = std::move(cb);
    req.sequence = std::move(steps);
    req.hotkey = req.sequence.back();
    req.timeoutMs = timeoutMs;
    return DispatchAdd(w, impl_->nextId, req, err);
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

int HotkeyManager::FindRegistered(const Hotkey& hk) const {
    if (!impl_ || hk.vk == 0) return 0;
    std::lock_guard<std::mutex> lk(impl_->mu);
    const uint32_t wantMods = hk.modifiers & ~static_cast<uint32_t>(kModNoRepeat);
    for (const auto& kv : impl_->entries) {
        const Entry& e = kv.second;
        if (e.kind == EntryKind::Sequence) continue;
        if (e.hotkey.vk == hk.vk &&
            (e.hotkey.modifiers & ~static_cast<uint32_t>(kModNoRepeat)) == wantMods) {
            return kv.first;
        }
    }
    return 0;
}

HotkeyOccupant QueryHotkeyOccupant(const Hotkey& hk, const HotkeyManager* manager) {
    HotkeyOccupant out;
    if (hk.vk == 0) {
        out.error = ERROR_INVALID_PARAMETER;
        return out;
    }
    if (manager) {
        const int id = manager->FindRegistered(hk);
        if (id > 0) {
            out.busy = true;
            out.ownedByCurrentProcess = true;
            out.processId = GetCurrentProcessId();
            out.hotkeyId = id;
            out.error = ERROR_HOTKEY_ALREADY_REGISTERED;
            return out;
        }
    }
    std::string err;
    if (IsHotkeyAvailable(hk, &err)) {
        out.available = true;
        return out;
    }
    out.busy = true;
    if (err.find("1409") != std::string::npos) {
        out.error = ERROR_HOTKEY_ALREADY_REGISTERED;
    } else {
        out.error = ERROR_INVALID_PARAMETER;
    }
    return out;
}

} // namespace xghotkey