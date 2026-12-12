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

// 命名管道：同一进程里的服务端/客户端先把链路跑通，再验超时、重名、断链。

#include <xgipc/xgipc.h>

#include "../test_util.h"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

int main() {
    const std::wstring name = L"xgt_ipc_" + std::to_wstring(GetCurrentProcessId());

    xgipc::Server server;
    std::string err;
    XGT_CHECK_MSG(server.Start(name, &err), err.c_str());
    XGT_CHECK(server.Running());
    XGT_CHECK(server.PipePath().find(L"\\\\.\\pipe\\") == 0);

    // 同一个名字再起一个服务端应当被拒
    {
        xgipc::Server dup;
        std::string e2;
        XGT_CHECK(!dup.Start(name, &e2));
        XGT_CHECK(e2.find("already in use") != std::string::npos);
    }

    std::atomic<bool> accepted{false};
    std::atomic<bool> echoed{false};
    std::thread worker([&] {
        xgipc::Connection conn;
        std::string e;
        if (!server.Accept(conn, 5000, &e)) return;
        accepted = true;
        xgipc::Message msg;
        while (conn.Recv(msg, 5000, &e)) {
            echoed = true;
            xgipc::Message reply(msg.type + 1, msg.data);
            if (!conn.Send(reply, &e)) break;
        }
    });

    xgipc::Connection client;
    XGT_CHECK_MSG(xgipc::Connect(name, client, 3000, &err), err.c_str());
    XGT_CHECK(client.Valid());
    XGT_CHECK(client.PeerProcessId() == GetCurrentProcessId());

    // 普通消息
    {
        xgipc::Message req(7, std::vector<uint8_t>{'p', 'i', 'n', 'g'});
        XGT_CHECK_MSG(client.Send(req, &err), err.c_str());
        xgipc::Message rep;
        XGT_CHECK_MSG(client.Recv(rep, 3000, &err), err.c_str());
        XGT_CHECK(rep.type == 8);
        XGT_CHECK(std::string(rep.data.begin(), rep.data.end()) == "ping");
    }

    // 大消息（超过管道缓冲区，必须成帧分多次读）
    {
        std::vector<uint8_t> big(1024 * 1024);
        for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i * 31 + 7);
        xgipc::Message req(9, big);
        XGT_CHECK_MSG(client.Send(req, &err), err.c_str());
        xgipc::Message rep;
        XGT_CHECK_MSG(client.Recv(rep, 5000, &err), err.c_str());
        XGT_CHECK(rep.type == 10);
        XGT_CHECK(rep.data.size() == big.size());
        XGT_CHECK(rep.data == big);
    }

    // 空消息也要能过
    {
        xgipc::Message req(11, std::vector<uint8_t>{});
        XGT_CHECK_MSG(client.Send(req, &err), err.c_str());
        xgipc::Message rep;
        XGT_CHECK_MSG(client.Recv(rep, 3000, &err), err.c_str());
        XGT_CHECK(rep.type == 12);
        XGT_CHECK(rep.data.empty());
    }

    // 对端没发东西：超时，且连接还能继续用
    {
        xgipc::Message rep;
        err.clear();
        const auto t0 = GetTickCount64();
        XGT_CHECK(!client.Recv(rep, 200, &err));
        const auto spent = GetTickCount64() - t0;
        XGT_CHECK(err == "timeout");
        XGT_CHECK(spent >= 150 && spent < 2000);

        xgipc::Message req(13, std::vector<uint8_t>{'a', 'f', 't', 'e', 'r'});
        XGT_CHECK_MSG(client.Send(req, &err), err.c_str());
        XGT_CHECK_MSG(client.Recv(rep, 3000, &err), err.c_str());
        XGT_CHECK(rep.type == 14);
        XGT_CHECK(std::string(rep.data.begin(), rep.data.end()) == "after");
    }

    XGT_CHECK(accepted.load());
    XGT_CHECK(echoed.load());

    // 客户端主动断开，服务端应当读到 "peer closed" 并退出循环
    client.Close();
    worker.join();
    XGT_CHECK(!client.Valid());

    // 没人监听的名字：连接超时
    {
        xgipc::Connection ghost;
        err.clear();
        const auto t0 = GetTickCount64();
        XGT_CHECK(!xgipc::Connect(L"xgt_ipc_nobody_" + std::to_wstring(GetCurrentProcessId()), ghost,
                                  300, &err));
        const auto spent = GetTickCount64() - t0;
        XGT_CHECK(spent >= 250 && spent < 2000);
        XGT_CHECK(!err.empty());
    }

    // Accept 超时，以及 Stop 能叫醒正在 Accept 的线程
    {
        xgipc::Server idle;
        err.clear();
        XGT_CHECK_MSG(idle.Start(L"xgt_ipc_idle_" + std::to_wstring(GetCurrentProcessId()), &err),
                      err.c_str());

        xgipc::Connection c;
        err.clear();
        XGT_CHECK(!idle.Accept(c, 200, &err));
        XGT_CHECK(err == "timeout");

        // 线程里只记结果，断言留给主线程（XGT_CHECK 的计数器不是原子的）
        std::atomic<bool> done{false};
        std::string stopErr;
        std::thread waiter([&] {
            xgipc::Connection cc;
            if (!idle.Accept(cc, 0, &stopErr)) done = true;
        });
        Sleep(200);
        idle.Stop();
        waiter.join();
        XGT_CHECK(done.load());
        XGT_CHECK(stopErr == "stopped");
        XGT_CHECK(!idle.Running());
    }

    // 参数校验
    {
        xgipc::Server s;
        XGT_CHECK(!s.Start(L"", &err));
        xgipc::Connection c;
        XGT_CHECK(!xgipc::Connect(L"", c, 100, &err));
        XGT_CHECK(!c.Valid());
        xgipc::Message m;
        XGT_CHECK(!c.Send(m, &err));
        XGT_CHECK(!c.Recv(m, 10, &err));
    }

    server.Stop();
    XGT_CHECK(!server.Running());
    XGT_FINISH("ipc");
}
