# XGHOOK

进程内 / 跨进程 API Hook。三块能力彼此独立，可以只用一个：

| 类型 | 做什么 | 不动的东西 |
|---|---|---|
| `InlineHook` | 把函数头改成跳转，原函数从 trampoline 继续可调 | 不用改源码、不用重链接 |
| `IatHook` | 换本进程某个模块导入表里的一个函数指针 | 一个字节的代码都不改 |
| `RemoteHook` | 注入 `xghook_remote.dll`，在目标进程里做上面那件事 | 调用方不用自己写注入器 |

```cpp
#include <xghook/xghook.h>

int (*g_orig)(int, int) = nullptr;
int Detour(int a, int b) { return g_orig(a, b) * 2; }

xghook::InlineHook hook;
std::string err;
if (!hook.Attach(reinterpret_cast<void*>(&Target), reinterpret_cast<void*>(&Detour),
                 reinterpret_cast<void**>(&g_orig), &err)) {
    // err 里是原因，例如 "unsupported instruction at +0"
}
// g_orig(...) 就是原函数；hook.Disable() 临时还原，hook.Detach() 彻底卸载
```

IAT 版本：

```cpp
xghook::IatHook iat;
void* orig = nullptr;
iat.Attach(GetModuleHandleW(nullptr), "KERNEL32.dll", "GetCurrentProcessId",
           reinterpret_cast<void*>(&MyGetPid), &orig, &err);
```

`AttachOrdinal` 用于只有序号的导入。

跨进程版本（目标进程不需要配合，也不需要带符号）：

```cpp
xghook::RemoteHook remote;
std::string err;
// agent dll 必须是绝对路径，位数与本进程一致
if (!remote.Attach(pid, L"D:\\path\\xghook_remote.dll", "target.exe", "ExportedFn",
                   xghook::RemoteMode::Count, 0, &err)) {
    // err 里有 agent 回传的原因，例如 "target export not found (0x0000007f)"
}
Sleep(500);
uint64_t calls = remote.Calls();   // 目标进程里那个计数器
remote.Detach();

// 直接把返回值改掉（原函数不再执行）
remote.Attach(pid, dll, "target.exe", "ExportedFn", xghook::RemoteMode::Return, 4242, &err);
```

`AttachAddress` 用绝对地址挂（非导出函数、或调用方自己算的模块基址 + 偏移）。

## 内联 Hook 怎么改

- x64：写 14 字节 `FF 25 00 00 00 00 <imm64>`（`jmp qword ptr [rip+0]`），不占寄存器；
  x86：写 5 字节 `E9 rel32`。
- 被覆盖的完整指令搬到目标附近（±2 GB 内）的 trampoline，末尾跳回 `target + stolen`。
  搬的时候会重算 RIP 相对寻址和 rel32 分支；rel32 目标如果落在被搬走的区间内，会映射到 trampoline 对应位置。
- 改字节前挂起本进程其余线程；如果某条线程正停在被覆盖的指令上，先把它的指令指针挪到 trampoline，
  避免恢复执行时踩到写了一半的跳转。卸载时也会把还停在 trampoline 里的线程送回目标函数，再释放内存。
- 指令长度解码只覆盖函数开头常见的子集。遇到 rel8 短跳（`EB`/`Jcc rel8`/`loop`）、VEX/EVEX、
  3DNow!、far jmp 会直接失败并在 `err` 里带偏移，不会硬搬。

## 跨进程怎么走

1. `OpenProcess`（`CREATE_THREAD | VM_OPERATION | VM_WRITE | VM_READ | QUERY_INFORMATION | SUSPEND_RESUME`），
   先用 `IsWow64Process2` 比位数，不一致直接拒绝。
2. 在目标里 `VirtualAllocEx` 一块参数块（`src/remote/proto.h` 里的 `Param`），把行为、模块名、导出名、
   目标地址写进去。参数块同时是回传通道：状态、错误码、counter 地址、trampoline 地址。
3. `CreateRemoteThread(LoadLibraryW)` 注入 agent DLL，模块基址从 Toolhelp 快照里查（不用
   `LoadLibrary` 的返回值，x64 上会被截断成 32 位）。
4. agent 导出函数的地址 = 目标里的模块基址 + 本地 DLL 文件的导出表 RVA（自己解析 PE，不依赖 map 文件）。
5. 远程线程跑 `XghookRemoteInstall(param)`：agent 在目标进程内用同一套 `InlineHook` 把函数头跳到
   一段自建 stub 上，stub 计数后跳 trampoline（`Count`）或直接返回常量（`Return`）。
6. 卸载时远程跑 `XghookRemoteUninstall(param)`：先 `Disable` 恢复原字节，等 50 ms 让还跑在 stub 里的
   调用退出，再释放 trampoline/stub/计数器。

stub 的 x64 形状（计数模式）：

```
80 3D <disp32> 00          cmp byte ptr [rip+disp], 0    ; trampoline 还没填好就自旋
74 F7                      je  -9
9C 50                      pushfq / push rax
48 B8 <counter>            mov rax, imm64
F0 48 FF 00                lock inc qword ptr [rax]
58 9D                      pop rax / popfq
FF 25 00 00 00 00 <tramp>  jmp qword ptr [rip+0]
```

字节是手写的，`je` 的位移和 `cmp` 的 RIP 相对位移都按"指令末尾"算，改这段务必对着
`tests/hook/remote_agent` 里的并发测试跑一遍。

## 边界

- 只支持同位数进程：x64 库改 x64 模块，x86 库改 x86 模块；跨位数会被 `Attach` 拒掉。
- 目标进程要同用户、同完整性级别；PPL / 受保护进程会被 `OpenProcess` 拒绝。
- 跨进程只能按**导出名**或绝对地址挂，且 detour 行为只有 `Count` / `Return` 两种；
  要跑自定义 detour 逻辑，得自己写 payload DLL 并链接 `xghook`（agent 只是把这条链路打通）。
- agent DLL 注入后不卸载（多挂点共享一份），只在 `Detach` 时摘 Hook。
- 只做 IAT，不碰 EAT、延迟导入表（delay-load）。需要拦 `GetProcAddress` 的话先钩它本身。
- 线程冻结是"挂起全部其他线程"的粗粒度做法，不要在实时性极高的线程里频繁 Enable/Disable。
- `InlineHook` 的目标函数至少要有 x64 14 / x86 5 字节可搬迁的完整指令；太短的叶子函数会失败。
- Hook 是侵入性的：先确认目标模块的位数、调用约定和参数，再决定 detour 的签名。

## 构建与测试

```powershell
cmake -S . -B build -A x64 -DCPPLOCLIB_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release -R xgt_hook --output-on-failure
```

- `xgt_hook`：内联挂载/直调 trampoline/停用启用/卸载/重复挂载、空参数报错，IAT 挂钩
  `GetCurrentProcessId`、停用启用、卸载、找不到导入时的报错。全在本进程，不出网。
- `xgt_hook_remote_agent`：在进程内直接调 agent 的两个导出，另起一个线程狂调被挂钩函数，
  验证并发下挂/摘不炸、计数正确、`Return` 模式改返回值。
- `xgt_hook_remote`：真起一个 `xgt_hook_target.exe`，注入 agent 改它的导出函数，
  通过共享内存观察目标进程的返回值与累加和，覆盖按名挂、按地址挂、`Return` 模式、错误路径。
