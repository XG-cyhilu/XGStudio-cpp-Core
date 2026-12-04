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

// Offline-only: encoding, header helpers and a loopback request against a socket
// this test opens itself. No dependency on the internet, so CI cannot flake.

#include <xgnet/xgnet.h>

#include "../test_util.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <thread>

#if defined(_MSC_VER)
#pragma comment(lib, "ws2_32.lib")
#endif

namespace {

// Minimal HTTP/1.1 server: answers every request with one fixed response, then stops.
class LoopServer {
public:
    bool Start(const std::string& rawResponse) {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;

        sock_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock_ == INVALID_SOCKET) return false;

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(sock_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) return false;
        if (listen(sock_, 4) != 0) return false;

        sockaddr_in bound{};
        int len = sizeof bound;
        if (getsockname(sock_, reinterpret_cast<sockaddr*>(&bound), &len) != 0) return false;
        port_ = ntohs(bound.sin_port);

        worker_ = std::thread([this, rawResponse] {
            SOCKET c = accept(sock_, nullptr, nullptr);
            if (c != INVALID_SOCKET) {
                std::string req(4096, '\0');
                recv(c, req.data(), static_cast<int>(req.size()), 0);
                send(c, rawResponse.data(), static_cast<int>(rawResponse.size()), 0);
                shutdown(c, SD_BOTH);
                closesocket(c);
            }
        });
        return true;
    }

    std::string Url(const char* path) { return "http://127.0.0.1:" + std::to_string(port_) + path; }

    void Stop() {
        if (worker_.joinable()) worker_.join();
        if (sock_ != INVALID_SOCKET) closesocket(sock_);
        sock_ = INVALID_SOCKET;
        WSACleanup();
    }

private:
    SOCKET sock_ = INVALID_SOCKET;
    uint16_t port_ = 0;
    std::thread worker_;
};

} // namespace

int main() {
    // ---- percent encoding ----
    const std::string raw = "a b&c=d/中";
    const std::string enc = xgnet::UrlEncode(raw);
    XGT_CHECK(enc == "a%20b%26c%3Dd%2F%E4%B8%AD");
    XGT_CHECK(xgnet::UrlDecode(enc) == raw);
    XGT_CHECK(xgnet::UrlDecode("%zz") == "%zz");   // invalid escape kept as-is

    // ---- query ----
    auto pairs = xgnet::QueryDecode("q=hello%20world&lang=%E4%B8%AD&empty=&q=second");
    XGT_CHECK(pairs.size() == 4);
    XGT_CHECK(pairs[0].first == "q" && pairs[0].second == "hello world");
    XGT_CHECK(pairs[1].first == "lang" && pairs[1].second == "中");
    XGT_CHECK(pairs[2].first == "empty" && pairs[2].second.empty());
    XGT_CHECK(pairs[3].first == "q" && pairs[3].second == "second");

    std::string q = xgnet::QueryEncode({ { "a", "1 2" }, { "b", "中" } });
    XGT_CHECK(q == "a=1%202&b=%E4%B8%AD");
    XGT_CHECK(xgnet::QueryDecode(q).size() == 2);

    // ---- Request::HasHeader / Response::Header ----
    xgnet::Request req;
    req.headers.push_back({ "Accept", "application/json" });
    XGT_CHECK(req.HasHeader("accept"));
    XGT_CHECK(!req.HasHeader("content-type"));

    xgnet::Response res;
    res.headers.push_back({ "Content-Type", "text/plain" });
    std::string hv;
    XGT_CHECK(res.Header("content-type", hv) && hv == "text/plain");
    XGT_CHECK(!res.Header("x-missing", hv));

    // ---- loopback plain request ----
    {
        LoopServer srv;
        XGT_CHECK(srv.Start("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 8\r\n\r\nloopback"));
        xgnet::Client cli;
        xgnet::Response r;
        XGT_CHECK(cli.Get(srv.Url("/ping"), r, 5000));
        XGT_CHECK(r.status == 200);
        XGT_CHECK(r.body == "loopback");
        XGT_CHECK(r.received == 8);
        std::string ct;
        XGT_CHECK(r.Header("content-type", ct) && ct == "text/plain");
        srv.Stop();
    }

    // ---- gzip bomb is rejected by maxDecompressedBytes ----
    {
        // 161 字节的 gzip，解开是 128 KB 的 0；故意压得很小，验证上限先于内存分配生效。
        static const char kBomb[] =
            "\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\x0a\xed\xc1"
            "\x31\x01\x00\x00\x00\xc2\xa0\xf5\x4f\xed\x61\x0d"
            "\xa0\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
            "\x00\x00\x00\x00\x00\x00\x00\x00\x6e\xcd\xcd\xe8"
            "\x7e\x00\x00\x02\x00";
        std::string gz(kBomb, sizeof kBomb - 1);
        std::string resp = "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: " +
                           std::to_string(gz.size()) + "\r\n\r\n" + gz;

        LoopServer srv;
        XGT_CHECK(srv.Start(resp));
        xgnet::Client cli;
        xgnet::Request req;
        req.url = srv.Url("/bomb");
        req.maxDecompressedBytes = 64 * 1024;
        xgnet::Response r;
        XGT_CHECK(!cli.Perform(req, r));
        XGT_CHECK(r.error.find("exceeds") != std::string::npos);
        XGT_CHECK(!r.decompressed);

        // 上限 0 = 不限；默认 64 MB 也足够容纳这条 128 KB 的结果。
        // 两个 LoopServer 都等到最后再 Stop：Stop 里的 WSACleanup 会让同一进程里后续的
        // libcurl 连接拿到失效的 Winsock，测试里没必要反复初始/清理。
        LoopServer srv2;
        XGT_CHECK(srv2.Start(resp));
        xgnet::Client cli2;
        xgnet::Response r2;
        XGT_CHECK(cli2.Get(srv2.Url("/gzip"), r2, 5000));
        XGT_CHECK(r2.decompressed);
        XGT_CHECK(r2.body.size() == 128 * 1024);
        srv.Stop();
        srv2.Stop();
    }

    // ---- proxy probe must not crash regardless of machine settings ----
    {
        std::string pac;
        std::string proxy = xgnet::SystemProxy(&pac);
        XGT_CHECK(proxy.empty() || proxy.find('=') != std::string::npos || proxy.find(':') != std::string::npos);
    }

    XGT_FINISH("net");
}
