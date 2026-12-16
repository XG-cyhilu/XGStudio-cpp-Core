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

// 管道连接池：多客户端、广播、定向发送、断开回收、超时与断链。

#include <xgipc/xgipc.h>

#include "../test_util.h"

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

namespace {

std::vector<uint8_t> Bytes(const char* s) {
    return std::vector<uint8_t>(s, s + std::string(s).size());
}

std::string Text(const std::vector<uint8_t>& v) { return std::string(v.begin(), v.end()); }

// 轮询等到条件成立
template <class Fn>
bool WaitFor(Fn fn, int timeoutMs) {
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < static_cast<ULONGLONG>(timeoutMs)) {
        if (fn()) return true;
        Sleep(20);
    }
    return fn();
}

// 错误串可能带 " (0x0000006d)" 这样的系统错误码，所以按前缀比
template <class... Args>
bool StartsWithAny(const std::string& s, Args... prefixes) {
    return ((s.rfind(prefixes, 0) == 0) || ...);
}

} // namespace

int main() {
    const std::wstring name = L"xgt_ipc_" + std::to_wstring(GetCurrentProcessId());

    xgipc::Server server;
    std::string err;
    XGT_CHECK_MSG(server.Start(name, &err), err.c_str());
    XGT_CHECK(server.Running());
    XGT_CHECK(server.PipePath().find(L"\\\\.\\pipe\\") == 0);
    XGT_CHECK(server.ClientCount() == 0);

    // 同一个名字再起一个服务端应当被拒
    {
        xgipc::Server dup;
        std::string e2;
        XGT_CHECK(!dup.Start(name, &e2));
        XGT_CHECK(e2.find("already in use") != std::string::npos);
    }

    // 三个客户端（桌面 / 托盘 / 设置）
    xgipc::Connection c1;
    xgipc::Connection c2;
    xgipc::Connection c3;
    XGT_CHECK_MSG(xgipc::Connect(name, c1, 3000, &err), err.c_str());
    XGT_CHECK_MSG(xgipc::Connect(name, c2, 3000, &err), err.c_str());
    XGT_CHECK_MSG(xgipc::Connect(name, c3, 3000, &err), err.c_str());
    XGT_CHECK(c1.PeerProcessId() == GetCurrentProcessId());

    err.clear();
    XGT_CHECK_MSG(server.WaitClients(3, 5000, &err), err.c_str());
    XGT_CHECK(server.ClientCount() == 3);

    std::vector<uint32_t> ids = server.Clients();
    XGT_CHECK(ids.size() == 3);
    std::sort(ids.begin(), ids.end());
    XGT_CHECK(ids[0] != ids[1] && ids[1] != ids[2] && ids[0] != ids[2]);
    XGT_CHECK(ids[0] >= 1);

    for (uint32_t id : ids) {
        xgipc::ClientInfo info;
        XGT_CHECK(server.ClientInfoOf(id, &info));
        XGT_CHECK(info.pid == GetCurrentProcessId());
    }

    // 广播：三个人都收到
    {
        xgipc::Message out(42, Bytes("theme=dark"));
        XGT_CHECK(server.Broadcast(out, &err) == 3);
        for (xgipc::Connection* c : {&c1, &c2, &c3}) {
            xgipc::Message in;
            XGT_CHECK_MSG(c->Recv(in, 3000, &err), err.c_str());
            XGT_CHECK(in.type == 42);
            XGT_CHECK(Text(in.data) == "theme=dark");
        }
    }

    // 客户端上报：服务端知道是谁发的
    {
        XGT_CHECK_MSG(c2.Send(xgipc::Message(7, Bytes("i-am-tray")), &err), err.c_str());
        xgipc::Message in;
        xgipc::ClientInfo from;
        XGT_CHECK_MSG(server.Recv(in, &from, 3000, &err), err.c_str());
        XGT_CHECK(in.type == 7);
        XGT_CHECK(Text(in.data) == "i-am-tray");
        XGT_CHECK(from.pid == GetCurrentProcessId());
        XGT_CHECK(std::find(ids.begin(), ids.end(), from.id) != ids.end());
    }

    // 定向发送：只有被点的 c1 收到（连接号按先后分配，ids[0] 就是 c1）
    {
        XGT_CHECK_MSG(server.Send(ids[0], xgipc::Message(8, Bytes("only-you")), &err), err.c_str());
        xgipc::Message in;
        XGT_CHECK_MSG(c1.Recv(in, 3000, &err), err.c_str());
        XGT_CHECK(in.type == 8);
        XGT_CHECK(Text(in.data) == "only-you");

        xgipc::Message nobody;
        std::string e2;
        XGT_CHECK(!c2.Recv(nobody, 200, &e2));
        XGT_CHECK(e2 == "timeout");

        std::string e3;
        XGT_CHECK(!server.Send(9999, xgipc::Message(1, std::vector<uint8_t>{}), &e3));
        XGT_CHECK(e3 == "no such client");
    }

    // 大消息（超过管道缓冲，必须多次读写）
    // 注意：Broadcast 对慢消费者是阻塞写，1 MiB 必须边发边收，否则写满 64 KiB 缓冲就自锁
    {
        std::vector<uint8_t> big(1024 * 1024);
        for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i * 31 + 7);

        struct Sink {
            xgipc::Connection* conn = nullptr;
            xgipc::Message msg;
            bool ok = false;
            std::string err;
        };
        Sink sinks[3];
        xgipc::Connection* const conns[3] = {&c1, &c2, &c3};
        std::vector<std::thread> readers;
        for (int i = 0; i < 3; ++i) {
            sinks[i].conn = conns[i];
            readers.emplace_back([&sinks, i] {
                sinks[i].ok = sinks[i].conn->Recv(sinks[i].msg, 8000, &sinks[i].err);
            });
        }

        XGT_CHECK_MSG(server.Broadcast(xgipc::Message(9, big), &err) == 3, err.c_str());
        for (auto& t : readers) t.join();

        for (int i = 0; i < 3; ++i) {
            XGT_CHECK_MSG(sinks[i].ok, sinks[i].err.c_str());
            XGT_CHECK(sinks[i].msg.type == 9);
            XGT_CHECK(sinks[i].msg.data == big);
        }
    }

    // 断开一个：池子自动回收
    {
        c3.Close();
        XGT_CHECK(WaitFor([&] { return server.ClientCount() == 2; }, 3000));
        const std::vector<uint32_t> left = server.Clients();
        XGT_CHECK(left.size() == 2);
        XGT_CHECK(std::find(left.begin(), left.end(), ids[2]) == left.end());
        XGT_CHECK(server.Broadcast(xgipc::Message(10, Bytes("still-here")), &err) == 2);

        for (xgipc::Connection* c : {&c1, &c2}) {
            xgipc::Message in;
            XGT_CHECK_MSG(c->Recv(in, 3000, &err), err.c_str());
            XGT_CHECK(in.type == 10);
        }
    }

    // 主动踢人
    {
        XGT_CHECK(server.ClientCount() == 2);
        server.Disconnect(ids[1]);
        XGT_CHECK(WaitFor([&] { return server.ClientCount() == 1; }, 3000));
        xgipc::Message dead;
        std::string e;
        XGT_CHECK(!c2.Recv(dead, 1000, &e));
        XGT_CHECK(StartsWithAny(e, "peer closed"));
    }

    // 服务端 Recv 空转：超时
    {
        xgipc::Message in;
        std::string e;
        const ULONGLONG t0 = GetTickCount64();
        XGT_CHECK(!server.Recv(in, nullptr, 200, &e));
        const ULONGLONG spent = GetTickCount64() - t0;
        XGT_CHECK(e == "timeout");
        XGT_CHECK(spent >= 150 && spent < 2000);
    }

    // 没有客户端时广播返回 0
    {
        server.Disconnect(ids[0]);
        XGT_CHECK(WaitFor([&] { return server.ClientCount() == 0; }, 3000));
        XGT_CHECK(server.Broadcast(xgipc::Message(11, std::vector<uint8_t>{}), &err) == 0);
        std::string e;
        XGT_CHECK(!server.WaitClients(1, 200, &e));
        XGT_CHECK(e == "timeout");
    }

    // 新客户端连上之后 WaitClients 立刻返回；Stop 之后连接一律断开
    {
        xgipc::Connection c4;
        XGT_CHECK_MSG(xgipc::Connect(name, c4, 3000, &err), err.c_str());
        XGT_CHECK_MSG(server.WaitClients(1, 3000, &err), err.c_str());
        XGT_CHECK(server.Broadcast(xgipc::Message(12, Bytes("welcome")), &err) == 1);
        xgipc::Message in;
        XGT_CHECK_MSG(c4.Recv(in, 3000, &err), err.c_str());
        XGT_CHECK(in.type == 12);

        // 异步广播：客户端还没开始读，1 MiB 也不能卡住调用方；多条按排队顺序到达
        {
            std::vector<uint8_t> big(1024 * 1024, 0x5A);
            const ULONGLONG t0 = GetTickCount64();
            XGT_CHECK(server.BroadcastAsync(xgipc::Message(13, Bytes("first"))) == 1);
            XGT_CHECK(server.BroadcastAsync(xgipc::Message(14, big)) == 1);
            XGT_CHECK(GetTickCount64() - t0 < 500);

            xgipc::Message m;
            XGT_CHECK_MSG(c4.Recv(m, 8000, &err), err.c_str());
            XGT_CHECK(m.type == 13);
            XGT_CHECK(Text(m.data) == "first");
            XGT_CHECK_MSG(c4.Recv(m, 8000, &err), err.c_str());
            XGT_CHECK(m.type == 14);
            XGT_CHECK(m.data == big);
        }

        server.Stop();
        XGT_CHECK(!server.Running());
        std::string e;
        XGT_CHECK(!c4.Recv(in, 3000, &e));
        XGT_CHECK(StartsWithAny(e, "peer closed", "stopped"));

        XGT_CHECK(!server.Recv(in, nullptr, 100, &e));
        XGT_CHECK(e == "server is not running");
    }

    // 没人监听的名字：连接超时
    {
        xgipc::Connection ghost;
        err.clear();
        const ULONGLONG t0 = GetTickCount64();
        XGT_CHECK(!xgipc::Connect(L"xgt_ipc_nobody_" + std::to_wstring(GetCurrentProcessId()), ghost,
                                  300, &err));
        const ULONGLONG spent = GetTickCount64() - t0;
        XGT_CHECK(spent >= 250 && spent < 2000);
        XGT_CHECK(!err.empty());
    }

    // 参数校验
    {
        xgipc::Server s;
        XGT_CHECK(!s.Start(L"", &err));
        XGT_CHECK(!s.Running());
        XGT_CHECK(s.ClientCount() == 0);
        XGT_CHECK(s.Broadcast(xgipc::Message(1, std::vector<uint8_t>{}), &err) == 0);
        XGT_CHECK(s.BroadcastAsync(xgipc::Message(1, std::vector<uint8_t>{})) == 0);

        xgipc::Connection c;
        XGT_CHECK(!xgipc::Connect(L"", c, 100, &err));
        XGT_CHECK(!c.Valid());
        xgipc::Message m;
        XGT_CHECK(!c.Send(m, &err));
        XGT_CHECK(!c.Recv(m, 10, &err));
        c.Interrupt();   // 无效连接上调用不能崩
    }

    c1.Close();
    c2.Close();

    XGT_FINISH("ipc");
}
