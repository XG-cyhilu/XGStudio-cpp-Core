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

#include "xgipc/xgipc.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <utility>

namespace xgipc {
namespace {

constexpr DWORD kBufferSize = 64 * 1024;
constexpr DWORD kWaitSliceMs = 100;   // Accept 用切片轮询，才收得到 Stop
constexpr size_t kHeaderSize = 8;

std::wstring MakePath(const std::wstring& name) {
    if (name.size() >= 2 && name[0] == L'\\' && name[1] == L'\\') return name;
    return L"\\\\.\\pipe\\" + name;
}

void SetErr(std::string* err, const char* what, DWORD code = 0) {
    if (!err) return;
    char buf[32];
    std::snprintf(buf, sizeof buf, " (0x%08lx)", static_cast<unsigned long>(code));
    *err = what ? what : "";
    if (code) *err += buf;
}

bool IsClosedError(DWORD code) {
    return code == ERROR_BROKEN_PIPE || code == ERROR_PIPE_NOT_CONNECTED ||
           code == ERROR_NO_DATA || code == ERROR_OPERATION_ABORTED ||
           code == ERROR_INVALID_HANDLE;
}

void PutU32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}

uint32_t GetU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

using Clock = std::chrono::steady_clock;

struct Deadline {
    bool enabled = false;
    Clock::time_point at{};

    static Deadline After(uint32_t ms) {
        Deadline d;
        if (ms) {
            d.enabled = true;
            d.at = Clock::now() + std::chrono::milliseconds(ms);
        }
        return d;
    }

    // 剩余毫秒；已过期返回 0
    DWORD Left() const {
        if (!enabled) return INFINITE;
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(at - Clock::now()).count();
        return left <= 0 ? 0 : static_cast<DWORD>(left);
    }
};

// 带超时的一次读；*timedOut 区分"超时"和"出错/对端关闭"
bool ReadSome(HANDLE h, HANDLE event, void* buf, DWORD cap, DWORD* got, const Deadline& dl,
              bool* timedOut, std::string* err) {
    *got = 0;
    if (timedOut) *timedOut = false;

    OVERLAPPED ov{};
    ov.hEvent = event;
    ResetEvent(event);

    const BOOL ok = ReadFile(h, buf, cap, got, &ov);
    if (!ok) {
        const DWORD first = GetLastError();
        if (first != ERROR_IO_PENDING) {
            if (IsClosedError(first)) {
                SetErr(err, "peer closed", first);
            } else {
                SetErr(err, "ReadFile failed", first);
            }
            return false;
        }
        for (;;) {
            const DWORD slice = dl.enabled ? (dl.Left() < kWaitSliceMs ? dl.Left() : kWaitSliceMs)
                                           : INFINITE;
            if (dl.enabled && slice == 0) {
                CancelIoEx(h, &ov);
                DWORD drained = 0;
                GetOverlappedResult(h, &ov, &drained, TRUE);
                if (timedOut) *timedOut = true;
                SetErr(err, "timeout");
                return false;
            }
            const DWORD w = WaitForSingleObject(event, slice);
            if (w == WAIT_OBJECT_0) break;
            if (w != WAIT_TIMEOUT) {
                CancelIoEx(h, &ov);
                DWORD drained = 0;
                GetOverlappedResult(h, &ov, &drained, TRUE);
                SetErr(err, "WaitForSingleObject failed", GetLastError());
                return false;
            }
        }
        DWORD n = 0;
        if (!GetOverlappedResult(h, &ov, &n, FALSE)) {
            const DWORD code = GetLastError();
            if (IsClosedError(code)) {
                SetErr(err, "peer closed", code);
            } else {
                SetErr(err, "GetOverlappedResult failed", code);
            }
            return false;
        }
        *got = n;
    }

    if (*got == 0) {
        SetErr(err, "peer closed");
        return false;
    }
    return true;
}

} // namespace

// ---------------- Connection ----------------

struct Connection::Impl {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    HANDLE event = nullptr;
    uint32_t peerPid = 0;

    std::mutex writeMu;
    std::mutex readMu;
    std::vector<uint8_t> rx;   // 已读但还组成不了一条消息的字节

    ~Impl() { Close(); }

    void Close() {
        if (pipe != INVALID_HANDLE_VALUE) {
            ::CloseHandle(pipe);
            pipe = INVALID_HANDLE_VALUE;
        }
        if (event) {
            ::CloseHandle(event);
            event = nullptr;
        }
        rx.clear();
    }
};

Connection::Connection() noexcept = default;
Connection::~Connection() = default;

Connection::Connection(Connection&& other) noexcept : impl_(std::move(other.impl_)) {}

Connection& Connection::operator=(Connection&& other) noexcept {
    if (this != &other) impl_ = std::move(other.impl_);
    return *this;
}

bool Connection::Valid() const { return impl_ && impl_->pipe != INVALID_HANDLE_VALUE; }

void Connection::Close() {
    if (impl_) impl_->Close();
}

bool Connection::Send(const Message& message, std::string* err) {
    if (!Valid()) {
        SetErr(err, "connection is not open");
        return false;
    }
    if (message.data.size() > kMaxMessageSize) {
        SetErr(err, "message too large");
        return false;
    }

    uint8_t header[kHeaderSize];
    PutU32(header, static_cast<uint32_t>(message.data.size()));
    PutU32(header + 4, message.type);

    std::lock_guard<std::mutex> lk(impl_->writeMu);
    const uint8_t* chunks[2] = {header, message.data.data()};
    const size_t sizes[2] = {kHeaderSize, message.data.size()};
    for (int c = 0; c < 2; ++c) {
        size_t sent = 0;
        while (sent < sizes[c]) {
            DWORD wrote = 0;
            const DWORD want = static_cast<DWORD>(sizes[c] - sent);
            if (!WriteFile(impl_->pipe, chunks[c] + sent, want, &wrote, nullptr)) {
                SetErr(err, "WriteFile failed", GetLastError());
                return false;
            }
            if (wrote == 0) {
                SetErr(err, "peer closed");
                return false;
            }
            sent += wrote;
        }
    }
    return true;
}

bool Connection::Recv(Message& out, uint32_t timeoutMs, std::string* err) {
    if (!Valid()) {
        SetErr(err, "connection is not open");
        return false;
    }
    const Deadline dl = Deadline::After(timeoutMs);

    std::lock_guard<std::mutex> lk(impl_->readMu);
    out = Message{};

    for (;;) {
        if (impl_->rx.size() >= kHeaderSize) {
            const uint32_t len = GetU32(impl_->rx.data());
            const uint32_t type = GetU32(impl_->rx.data() + 4);
            if (len > kMaxMessageSize) {
                SetErr(err, "message too large");
                return false;
            }
            if (impl_->rx.size() >= kHeaderSize + len) {
                out.type = type;
                out.data.assign(impl_->rx.begin() + kHeaderSize,
                                impl_->rx.begin() + kHeaderSize + len);
                impl_->rx.erase(impl_->rx.begin(), impl_->rx.begin() + kHeaderSize + len);
                return true;
            }
        }

        // 还差多少：header 没好先读 header，好了就精确读剩下的 payload
        size_t want = kBufferSize;
        if (impl_->rx.size() < kHeaderSize) {
            want = kHeaderSize - impl_->rx.size();
        } else {
            const size_t total = kHeaderSize + GetU32(impl_->rx.data());
            const size_t missing = total - impl_->rx.size();
            if (missing < want) want = missing;
        }
        if (want == 0) want = 1;

        const size_t old = impl_->rx.size();
        impl_->rx.resize(old + want);
        DWORD got = 0;
        bool timedOut = false;
        const bool ok = ReadSome(impl_->pipe, impl_->event, impl_->rx.data() + old,
                                 static_cast<DWORD>(want), &got, dl, &timedOut, err);
        impl_->rx.resize(old + (ok ? got : 0));
        if (!ok) {
            // 超时：保留已读的半条消息，连接仍然可用
            return false;
        }
    }
}

uint32_t Connection::PeerProcessId() const { return impl_ ? impl_->peerPid : 0; }

// ---------------- Server ----------------

struct Server::Impl {
    std::wstring path;
    HANDLE pending = INVALID_HANDLE_VALUE;   // 已建好、还没人连的实例
    HANDLE event = nullptr;
    std::atomic<bool> running{false};
    std::atomic<bool> stop{false};
    std::mutex mu;
    bool firstInstance = true;

    ~Impl() { Shutdown(); }

    void Shutdown() {
        std::lock_guard<std::mutex> lk(mu);
        if (pending != INVALID_HANDLE_VALUE) {
            ::CloseHandle(pending);
            pending = INVALID_HANDLE_VALUE;
        }
        if (event) {
            ::CloseHandle(event);
            event = nullptr;
        }
    }

    HANDLE CreateInstance() {
        DWORD flags = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
        if (firstInstance) flags |= FILE_FLAG_FIRST_PIPE_INSTANCE;
        HANDLE h = CreateNamedPipeW(path.c_str(), flags, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                    PIPE_UNLIMITED_INSTANCES, kBufferSize, kBufferSize, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE && firstInstance) firstInstance = false;
        return h;
    }
};

Server::Server() noexcept : impl_(new Impl()) {}
Server::~Server() { Stop(); }

bool Server::Start(const std::wstring& name, std::string* err) {
    Stop();
    if (name.empty()) {
        SetErr(err, "pipe name is empty");
        return false;
    }

    impl_->path = MakePath(name);
    impl_->stop = false;
    impl_->firstInstance = true;
    impl_->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!impl_->event) {
        SetErr(err, "CreateEvent failed", GetLastError());
        return false;
    }

    impl_->pending = impl_->CreateInstance();
    if (impl_->pending == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        SetErr(err, code == ERROR_ACCESS_DENIED ? "pipe name is already in use"
                                                : "CreateNamedPipe failed",
               code);
        impl_->Shutdown();
        return false;
    }
    impl_->running = true;
    return true;
}

void Server::Stop() {
    if (!impl_) return;
    impl_->stop = true;
    impl_->running = false;
    impl_->Shutdown();
}

bool Server::Running() const { return impl_ && impl_->running.load(); }

std::wstring Server::PipePath() const { return impl_ ? impl_->path : std::wstring(); }

bool Server::Accept(Connection& out, uint32_t timeoutMs, std::string* err) {
    if (!impl_ || !impl_->running) {
        SetErr(err, "server is not running");
        return false;
    }
    const Deadline dl = Deadline::After(timeoutMs);
    std::lock_guard<std::mutex> lk(impl_->mu);

    if (impl_->pending == INVALID_HANDLE_VALUE) {
        impl_->pending = impl_->CreateInstance();
        if (impl_->pending == INVALID_HANDLE_VALUE) {
            SetErr(err, "CreateNamedPipe failed", GetLastError());
            return false;
        }
    }

    OVERLAPPED ov{};
    ov.hEvent = impl_->event;
    ResetEvent(impl_->event);

    bool connected = false;
    const BOOL ok = ConnectNamedPipe(impl_->pending, &ov);
    if (ok) {
        connected = true;
    } else {
        const DWORD code = GetLastError();
        if (code == ERROR_PIPE_CONNECTED) {
            connected = true;
        } else if (code != ERROR_IO_PENDING) {
            SetErr(err, "ConnectNamedPipe failed", code);
            ::CloseHandle(impl_->pending);
            impl_->pending = INVALID_HANDLE_VALUE;
            return false;
        }
    }

    if (!connected) {
        for (;;) {
            if (impl_->stop) {
                CancelIoEx(impl_->pending, &ov);
                DWORD drained = 0;
                GetOverlappedResult(impl_->pending, &ov, &drained, TRUE);
                DisconnectNamedPipe(impl_->pending);   // 实例留着，下次重新 Connect
                SetErr(err, "stopped");
                return false;
            }
            const DWORD slice = dl.enabled ? (dl.Left() < kWaitSliceMs ? dl.Left() : kWaitSliceMs)
                                           : kWaitSliceMs;
            if (dl.enabled && slice == 0) {
                CancelIoEx(impl_->pending, &ov);
                DWORD drained = 0;
                GetOverlappedResult(impl_->pending, &ov, &drained, TRUE);
                DisconnectNamedPipe(impl_->pending);
                SetErr(err, "timeout");
                return false;
            }
            const DWORD w = WaitForSingleObject(impl_->event, slice);
            if (w == WAIT_OBJECT_0) break;
            if (w != WAIT_TIMEOUT) {
                SetErr(err, "WaitForSingleObject failed", GetLastError());
                return false;
            }
        }
        DWORD dummy = 0;
        if (!GetOverlappedResult(impl_->pending, &ov, &dummy, FALSE)) {
            const DWORD code = GetLastError();
            SetErr(err, "ConnectNamedPipe failed", code);
            ::CloseHandle(impl_->pending);
            impl_->pending = INVALID_HANDLE_VALUE;
            return false;
        }
    }

    HANDLE pipe = impl_->pending;
    impl_->pending = INVALID_HANDLE_VALUE;   // 交出去了，下次 Accept 再建

    Connection conn;
    conn.impl_.reset(new Connection::Impl());
    conn.impl_->pipe = pipe;
    conn.impl_->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!conn.impl_->event) {
        SetErr(err, "CreateEvent failed", GetLastError());
        ::CloseHandle(pipe);
        return false;
    }
    DWORD pid = 0;
    if (GetNamedPipeClientProcessId(pipe, &pid)) conn.impl_->peerPid = pid;

    out = std::move(conn);
    return true;
}

// ---------------- 客户端 ----------------

bool Connect(const std::wstring& name, Connection& out, uint32_t timeoutMs, std::string* err) {
    if (name.empty()) {
        SetErr(err, "pipe name is empty");
        return false;
    }
    const std::wstring path = MakePath(name);
    const Deadline dl = Deadline::After(timeoutMs);

    for (;;) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            Connection conn;
            conn.impl_.reset(new Connection::Impl());
            conn.impl_->pipe = h;
            conn.impl_->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!conn.impl_->event) {
                SetErr(err, "CreateEvent failed", GetLastError());
                ::CloseHandle(h);
                return false;
            }
            DWORD pid = 0;
            if (GetNamedPipeServerProcessId(h, &pid)) conn.impl_->peerPid = pid;
            out = std::move(conn);
            return true;
        }

        const DWORD code = GetLastError();
        if (code != ERROR_PIPE_BUSY && code != ERROR_FILE_NOT_FOUND) {
            SetErr(err, code == ERROR_ACCESS_DENIED ? "access denied" : "CreateFile(pipe) failed", code);
            return false;
        }
        const DWORD left = dl.Left();
        if (dl.enabled && left == 0) {
            SetErr(err, code == ERROR_PIPE_BUSY ? "server is busy" : "server is not listening", code);
            return false;
        }
        // 服务端还没建实例 / 实例被别人占着，等一小会儿再试
        DWORD wait = dl.enabled ? (left < kWaitSliceMs ? left : kWaitSliceMs) : kWaitSliceMs;
        if (wait == 0) wait = 1;
        WaitNamedPipeW(path.c_str(), wait);
    }
}

} // namespace xgipc
