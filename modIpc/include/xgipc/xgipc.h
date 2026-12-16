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

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// XGIPC —— 本机进程间通信，基于命名管道（\\.\pipe\...）。
//
// 一条连接是双向的字节流，但库负责成帧：每条消息带类型和长度，收的时候不会读到半条。
// 不经过网络、不需要端口、不需要管理员权限；同一个名字只能有一个服务端。
//
// 服务端维护连接池，天生支持"一个服务端 + 多个消费者"：桌面、托盘、设置各连一条，
// 服务端一条 Broadcast 就全推出去，不用调用方自己维护连接列表、自己循环 Accept。
//
//   xgipc::Server server;
//   server.Start(L"myapp.ipc");
//   server.Broadcast({1, payload});          // 所有在线客户端都收到
//
//   xgipc::Message msg;
//   xgipc::ClientInfo from;
//   if (server.Recv(msg, &from, 1000)) {      // 谁发的、发了什么
//       server.Send(from.id, {2, reply});     // 只回给那一个
//   }
//
// 客户端：
//
//   xgipc::Connection conn;
//   xgipc::Connect(L"myapp.ipc", conn, 5000);
//   conn.Send({1, payload});

namespace xgipc {

// 单条消息的上限。超了直接拒绝，避免对端一条消息把内存吃干。
constexpr uint32_t kMaxMessageSize = 16u * 1024u * 1024u;

struct Message {
    uint32_t type = 0;             // 由调用方定义，0 没有任何特殊含义
    std::vector<uint8_t> data;     // 裸字节

    Message() = default;
    Message(uint32_t t, std::vector<uint8_t> d) : type(t), data(std::move(d)) {}
    explicit Message(std::string text) : type(0), data(text.begin(), text.end()) {}
};

// 服务端视角下的一个客户端
struct ClientInfo {
    uint32_t id = 0;    // 服务端分配的连接号（从 1 开始，断开后不复用）
    uint32_t pid = 0;   // 对端进程 id，拿不到为 0
};

// 内部用：把裸句柄包成 Connection（服务端 accept 出来的连接）
struct ServerAccess;

// 一条连接的任意一端。可移动、不可拷贝；析构自动关闭。
class Connection {
public:
    Connection() noexcept;
    ~Connection();
    Connection(Connection&& other) noexcept;
    Connection& operator=(Connection&& other) noexcept;
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    bool Valid() const;

    // 关闭这一端；对端下一次读会得到 "peer closed"。
    void Close();

    // 打断正在阻塞的 Recv（另一个线程里调），让它马上返回 false。
    // 服务端连接池用它来叫醒读线程，普通调用方一般用不到。
    void Interrupt();

    // 整条发出去（内部对多线程调用串行化），失败时 err 带原因。
    bool Send(const Message& message, std::string* err = nullptr);

    // 收一条。timeoutMs = 0 表示一直等。
    // 超时返回 false、err = "timeout"，已读到的半条消息留在内部，下一次 Recv 接着读；
    // 对端关闭返回 false、err = "peer closed"。
    bool Recv(Message& out, uint32_t timeoutMs = 0, std::string* err = nullptr);

    // 对端进程 id，拿不到返回 0。
    uint32_t PeerProcessId() const;

private:
    friend class Server;
    friend struct ServerAccess;
    friend bool Connect(const std::wstring&, Connection&, uint32_t, std::string*);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 服务端：建管道、收连接进池、广播。一个 Server 只对应一个名字。
class Server {
public:
    Server() noexcept;
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // name 不用自己加 \\.\pipe\ 前缀；已经有同名服务端在监听时返回 false。
    bool Start(const std::wstring& name, std::string* err = nullptr);

    // 停止监听并断开所有客户端。阻塞在 Recv / WaitClients 的线程会返回 false。
    void Stop();

    bool Running() const;

    // 完整管道路径（\\.\pipe\xxx），排查问题用。
    std::wstring PipePath() const;

    // 当前在线客户端数 / 连接号列表（已断开的会被顺手回收）。
    size_t ClientCount() const;
    std::vector<uint32_t> Clients() const;
    bool ClientInfoOf(uint32_t id, ClientInfo* out) const;

    // 等到至少 count 个客户端在线；timeoutMs = 0 表示一直等。
    bool WaitClients(size_t count, uint32_t timeoutMs = 0, std::string* err = nullptr);

    // 收来自任意客户端的消息。from 非空时填写发送者。
    bool Recv(Message& out, ClientInfo* from, uint32_t timeoutMs = 0, std::string* err = nullptr);
    bool Recv(Message& out, uint32_t timeoutMs = 0, std::string* err = nullptr) {
        return Recv(out, nullptr, timeoutMs, err);
    }

    // 只发给一个客户端。对端已断开返回 false。
    bool Send(uint32_t clientId, const Message& message, std::string* err = nullptr);

    // 发给所有在线客户端，返回实际发出去的条数（中途断开的会跳过并计数）。
    // 对慢消费者是阻塞写：对方不读、管道缓冲又满了，调用方就会停在 WriteFile 上。
    size_t Broadcast(const Message& message, std::string* err = nullptr);

    // 异步广播：把消息塞进每个客户端的发送队列就返回，不等待对端读取；
    // 返回实际排上队的客户端数。每个客户端最多排 64 条，满了的客户端会被跳过；
    // 队列由该连接的写线程按顺序发出。大块数据推送给多个消费者时用它，不会卡住调用方。
    size_t BroadcastAsync(const Message& message);

    // 主动断开一个客户端。
    void Disconnect(uint32_t clientId);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 客户端：连到已有服务端。timeoutMs = 0 表示一直等（服务端起来之前会一直重试）。
bool Connect(const std::wstring& name, Connection& out, uint32_t timeoutMs = 0,
             std::string* err = nullptr);

} // namespace xgipc
