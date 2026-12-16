# XGIPC

本机进程间通信，基于命名管道（`\\.\pipe\...`）。双向、成帧、带类型，收消息不会收到半条。

服务端是**连接池**：多个客户端同时在线，可以定向发，也可以一次广播给所有人。桌面、任务栏、设置、托盘这类"一个服务端 + 多个消费者"的结构不用自己维护连接列表。

```cpp
#include <xgipc/xgipc.h>

// 服务端
xgipc::Server server;
std::string err;
if (!server.Start(L"myapp.ipc", &err)) return;       // 名字不用带 \\.\pipe\

// 主题变了、图标列表变了，一条广播发出去
server.Broadcast(xgipc::Message(kThemeChanged, payload), &err);

// 收客户端上报；from 告诉你这条是谁发的（id 可回给 Send）
xgipc::Message msg;
xgipc::ClientInfo from;
while (server.Recv(msg, &from, 1000, &err)) {         // "timeout" 不算断线
    if (msg.type == kPing) server.Send(from.id, xgipc::Message(kPong, {}), &err);
}

// 客户端
xgipc::Connection client;
if (xgipc::Connect(L"myapp.ipc", client, 3000, &err)) {
    client.Send(xgipc::Message(1, payload), &err);
    xgipc::Message reply;
    client.Recv(reply, 3000, &err);
}
```

## 服务端 API

| 调用 | 说明 |
| --- | --- |
| `Start(name, err)` | 起监听，后台线程持续 `ConnectNamedPipe` 接人 |
| `ClientCount()` / `Clients()` | 在线数量 / 连接号列表 |
| `ClientInfoOf(id, &info)` | 某个连接号的 pid 等信息 |
| `WaitClients(n, ms, err)` | 等到至少有 n 个客户端 |
| `Recv(msg, &from, ms, err)` | 从池子里取一条上报，`from` 可选 |
| `Send(id, msg, err)` | 定向发给某个连接 |
| `Broadcast(msg, err)` | 发给所有在线连接，返回实际发出条数（阻塞写） |
| `BroadcastAsync(msg)` | 把消息排进每个客户端的发送队列就返回，不等待对端读取；返回排上队的客户端数 |
| `Disconnect(id)` | 踢人（关掉那一端的管道句柄） |

## 行为

| 项目 | 口径 |
| --- | --- |
| 传输 | `PIPE_TYPE_BYTE` + 64 KiB 缓冲；一条连接双向，`Send` 内部对多线程调用串行化 |
| 成帧 | 8 字节头（payload 长度 + 类型，小端）+ payload；单条上限 `kMaxMessageSize` = 16 MiB |
| 超时 | `Recv(msg, ms)` 带超时，超时**不会吃掉半条消息**——已读的字节留在连接里，下次接着读 |
| 关闭 | 任一端 `Close()` 后，对端下一次 `Recv` 得到 `"peer closed"`；`Send` 得到 `WriteFile failed (0x6d)` |
| 并发 | 每个连接一条读线程、一条写线程；读线程把成帧后的消息推进队列，`Recv` 只是从队列取，不占连接 |
| 广播 | `Broadcast` 是**阻塞写**：某个客户端不读、管道缓冲塞满，调用方就会卡在写里（`Interrupt`/踢人能把它叫醒）。`BroadcastAsync` 走每连接独立的发送队列，最多排 64 条，满了跳过该客户端；大消息推送用异步版，先发先到（同一客户端的顺序和调用顺序一致） |
| 权限 | 管道用创建进程的默认安全描述符，同用户/同完整性级别可连；跨会话（服务进程 + 用户进程）自己加 `SECURITY_ATTRIBUTES` |
| 重名 | 第二个 `Start` 同名会失败，`err = "pipe name is already in use"`（靠 `FILE_FLAG_FIRST_PIPE_INSTANCE`） |

`Connection::PeerProcessId()` 直接给对端 pid（`GetNamedPipeClientProcessId` /
`GetNamedPipeServerProcessId`），做权限校验时不用自己猜。

`Connection::Interrupt()` 会 `CancelIoEx` 掉正在阻塞的读，用来在别处叫醒一个卡在 `Recv` 的线程。

## 为什么是管道

- **不用 socket**：不走网络栈、不需要端口、不会被防火墙弹窗；进程退出时管道句柄一关，对端立刻知道。
- **不做共享内存 + 事件**：那套要自己管环形缓冲、读写游标和崩溃恢复，管道由内核做流控和背压。
- **不做回调式**：接收在调用方线程上按需拉，避免库内部再藏一条线程和一套锁（只有每连接的读线程是必需的）。

## 注意

- `Recv` 默认阻塞（`timeoutMs = 0`）。UI 线程上别直接调，要么给超时，要么放到工作线程。
- `Broadcast` 对慢消费者是阻塞写，别在主线程上广播大块数据；用 `BroadcastAsync` 不会卡住调用方。
- 写操作是 Overlapped + 分片等待，`Interrupt()`/踢人时即使写线程正卡在满管道的写里也能在
  100 ms 内退出；`Disconnect`/`Stop` 会先等读写线程都退出再关句柄。
- 16 MiB 是硬上限，超了 `Send` 直接拒绝而不是截断。传大块数据请自己分片。
- 管道名是全局命名空间：同一台机器上同名只能有一个服务端，多用户同时跑记得把名字带上用户名或 sid。
- 客户端断开后，连接号会被回收，`Send` 过去得到 `"no such client"`。
