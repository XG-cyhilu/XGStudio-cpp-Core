# XGIPC

本机进程间通信，基于命名管道（`\\.\pipe\...`）。双向、成帧、带类型，收消息不会收到半条。

```cpp
#include <xgipc/xgipc.h>

// 服务端
xgipc::Server server;
std::string err;
if (!server.Start(L"myapp.ipc", &err)) return;      // 名字不用带 \\.\pipe\

xgipc::Connection conn;
while (server.Accept(conn, 0, &err)) {               // 0 = 一直等
    xgipc::Message msg;
    if (!conn.Recv(msg, 1000, &err)) continue;       // "timeout" 不算断线
    xgipc::Message reply(msg.type + 1, msg.data);
    conn.Send(reply, &err);
}

// 客户端
xgipc::Connection client;
if (xgipc::Connect(L"myapp.ipc", client, 3000, &err)) {
    client.Send(xgipc::Message(1, payload), &err);
    xgipc::Message reply;
    client.Recv(reply, 3000, &err);
}
```

## 行为

| 项目 | 口径 |
| --- | --- |
| 传输 | `PIPE_TYPE_BYTE` + 64 KiB 行列缓冲；一条连接双向，`Send` 内部对多线程调用串行化 |
| 成帧 | 8 字节头（payload 长度 + 类型，小端）+ payload；单条上限 `kMaxMessageSize` = 16 MiB |
| 超时 | `Recv(msg, ms)` 带超时，超时**不会吃掉半条消息**——已读的字节留在连接里，下次接着读 |
| 关闭 | 任一端 `Close()` 后，对端下一次 `Recv` 得到 `"peer closed"`；`Send` 得到 `WriteFile failed (0x6d)` |
| 并发 | 一个 `Server` 同时只挂一个监听实例：`Accept` 交出一条连接后，下一个人会在 `CreateFile` 上等到下一次 `Accept`；服务器想并发就每连接开一条线程，`Server` 可以边服务边 `Accept` |
| 权限 | 管道用创建进程的默认安全描述符，同用户/同完整性级别可连；跨会话（服务进程 + 用户进程）自己加 `SECURITY_ATTRIBUTES` |
| 重名 | 第二个 `Start` 同名会失败，`err = "pipe name is already in use"`（靠 `FILE_FLAG_FIRST_PIPE_INSTANCE`） |

`Connection::PeerProcessId()` 直接给对端 pid（`GetNamedPipeClientProcessId` /
`GetNamedPipeServerProcessId`），做权限校验时不用自己猜。

## 为什么是管道

- **不用 socket**：不走网络栈、不需要端口、不会被防火墙弹窗；进程退出时管道句柄一关，对端立刻知道。
- **不做共享内存 + 事件**：那套要自己管环形缓冲、读写游标和崩溃恢复，管道由内核做流控和背压。
- **不做回调式**：和 XGWATCH 一样，接收在调用方线程上按需拉，避免库内部再藏一条线程和一套锁。

## 注意

- `Recv` 默认阻塞（`timeoutMs = 0`）。UI 线程上别直接调，要么给超时，要么放到工作线程。
- 16 MiB 是硬上限，超了 `Send` 直接拒绝而不是截断。传大块数据请自己分片。
- 管道名是全局命名空间：同一台机器上同名只能有一个服务端，多用户同时跑记得把名字带上用户名或 sid。
- `Accept` 用 100 ms 切片轮询停止标志，所以 `Stop()` 最多 100 ms 才把阻塞的 `Accept` 叫醒。
