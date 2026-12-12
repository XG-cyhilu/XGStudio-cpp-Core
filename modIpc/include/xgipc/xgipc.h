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
//   xgipc::Server server;
//   server.Start(L"myapp.ipc");
//   xgipc::Connection conn;
//   server.Accept(conn, 5000);
//   xgipc::Message msg;
//   conn.Recv(msg, 5000);
//   conn.Send(msg);
//
// 客户端：
//
//   xgipc::Connection conn;
//   xgipc::Connect(L"myapp.ipc", conn, 5000);
//   conn.Send({1, payload});
//
// 服务端同一时刻只挂一个监听实例：Accept 返回后连接归调用方，通常再 Accept 下一个
// （单线程服务器可以每连接开一个线程）。没人在 Accept 时，后来者会在 CreateFile 上
// 拿到 ERROR_PIPE_BUSY，然后等下一次 Accept。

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
    friend bool Connect(const std::wstring&, Connection&, uint32_t, std::string*);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 服务端：建管道、接连接。一个 Server 只对应一个名字。
class Server {
public:
    Server() noexcept;
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // name 不用自己加 \\.\pipe\ 前缀；已经有同名服务端在监听时返回 false。
    bool Start(const std::wstring& name, std::string* err = nullptr);

    // 停止监听。正在 Accept 的线程会被叫醒并返回 false（err = "stopped"）。
    void Stop();

    bool Running() const;

    // 阻塞等下一个连接。timeoutMs = 0 表示一直等。
    // 成功后 out 拿到这条连接；本对象可以立刻再 Accept。
    bool Accept(Connection& out, uint32_t timeoutMs = 0, std::string* err = nullptr);

    // 完整管道路径（\\.\pipe\xxx），排查问题用。
    std::wstring PipePath() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 客户端：连到已有服务端。timeoutMs = 0 表示一直等（服务端 Accept 之前会一直等）。
bool Connect(const std::wstring& name, Connection& out, uint32_t timeoutMs = 0,
             std::string* err = nullptr);

} // namespace xgipc
