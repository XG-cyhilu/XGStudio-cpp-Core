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

// 一个进程里跑服务端线程和客户端，走一遍 ping-pong。

#include <xgipc/xgipc.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

int wmain() {
    const std::wstring name = L"xgipc_demo";
    xgipc::Server server;
    std::string err;
    if (!server.Start(name, &err)) {
        std::printf("server start failed: %s\n", err.c_str());
        return 1;
    }
    std::printf("server listening on %ls\n", server.PipePath().c_str());

    std::thread worker([&] {
        xgipc::Connection conn;
        if (!server.Accept(conn, 5000, &err)) {
            std::printf("accept failed: %s\n", err.c_str());
            return;
        }
        std::printf("client connected, pid=%u\n", conn.PeerProcessId());
        xgipc::Message msg;
        while (conn.Recv(msg, 5000, &err)) {
            std::printf("server got type=%u size=%zu\n", msg.type, msg.data.size());
            xgipc::Message reply(msg.type + 1, msg.data);
            if (!conn.Send(reply, &err)) break;
        }
        std::printf("server loop done: %s\n", err.c_str());
    });

    xgipc::Connection client;
    if (!xgipc::Connect(name, client, 5000, &err)) {
        std::printf("connect failed: %s\n", err.c_str());
        server.Stop();
        worker.join();
        return 1;
    }

    for (int i = 0; i < 3; ++i) {
        const std::string body = "hello ipc #" + std::to_string(i);
        xgipc::Message req(static_cast<uint32_t>(i),
                           std::vector<uint8_t>(body.begin(), body.end()));
        if (!client.Send(req, &err)) {
            std::printf("send failed: %s\n", err.c_str());
            break;
        }
        xgipc::Message rep;
        if (!client.Recv(rep, 5000, &err)) {
            std::printf("recv failed: %s\n", err.c_str());
            break;
        }
        std::printf("client got type=%u body=%s\n", rep.type,
                    std::string(rep.data.begin(), rep.data.end()).c_str());
    }

    client.Close();
    worker.join();
    server.Stop();
    return 0;
}
