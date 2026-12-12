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

// 一个进程里跑服务端 + 两个客户端：广播发出去，两条回执收回来。

#include <xgipc/xgipc.h>

#include <cstdio>
#include <string>
#include <thread>

namespace {

std::vector<uint8_t> Bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

std::string Text(const std::vector<uint8_t>& v) { return std::string(v.begin(), v.end()); }

void RunClient(const std::wstring& name, const char* who) {
    xgipc::Connection conn;
    std::string err;
    if (!xgipc::Connect(name, conn, 3000, &err)) {
        std::printf("[%s] connect failed: %s\n", who, err.c_str());
        return;
    }
    std::printf("[%s] connected, server pid=%u\n", who, conn.PeerProcessId());
    for (;;) {
        xgipc::Message msg;
        if (!conn.Recv(msg, 3000, &err)) break;
        std::printf("[%s] got type=%u body=%s\n", who, msg.type, Text(msg.data).c_str());
        conn.Send(xgipc::Message(msg.type + 1, Bytes(std::string("ack from ") + who)), &err);
    }
    std::printf("[%s] done: %s\n", who, err.c_str());
}

} // namespace

int wmain() {
    const std::wstring name = L"xgipc_demo";
    xgipc::Server server;
    std::string err;
    if (!server.Start(name, &err)) {
        std::printf("server start failed: %s\n", err.c_str());
        return 1;
    }
    std::printf("server listening on %ls\n", server.PipePath().c_str());

    std::thread desktop(RunClient, name, "desktop");
    std::thread tray(RunClient, name, "tray");

    if (!server.WaitClients(2, 5000, &err)) {
        std::printf("nobody connected: %s\n", err.c_str());
    } else {
        std::printf("clients online: %zu\n", server.ClientCount());
        for (int i = 0; i < 3; ++i) {
            const size_t sent =
                server.Broadcast(xgipc::Message(100 + i, Bytes("theme changed")), &err);
            std::printf("broadcast #%d -> %zu clients\n", i, sent);
            for (size_t k = 0; k < sent; ++k) {
                xgipc::Message ack;
                xgipc::ClientInfo from;
                if (server.Recv(ack, &from, 3000, &err)) {
                    std::printf("  ack type=%u from id=%u pid=%u: %s\n", ack.type, from.id,
                                from.pid, Text(ack.data).c_str());
                }
            }
        }
    }

    server.Stop();
    desktop.join();
    tray.join();
    return 0;
}
