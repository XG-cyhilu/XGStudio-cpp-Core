# XGHOOK

进程内 / 跨进程 API Hook。三块能力彼此独立，可以只用一个：

| 类型 | 做什么 | 不动的东西 |
|---|---|---|
| `InlineHook` | 把函数头改成跳转，原函数从 trampoline 继续可调 | 不用改源码、不用重链接 |
| `IatHook` | 换本进程某个模块导入表里的一个函数指针 | 一个字节的代码都不改 |
| `RemoteHook` | 注入 `xghook_remote.dll`，在目标进程里做上面那件事 | 调用方不用自己写注入器 |
| `KeyboardHook` | 低级键盘钩子（`WH_KEYBOARD_LL`），按名单吞键 | 不碰别的进程 |
| `KeyboardHookGlobal` | 高级键盘钩子（`WH_KEYBOARD` + `xghook_kbd.dll`），全系统生效 | 名单走共享内存，动态改 |
| `MouseHook` | 低级鼠标钩子（`WH_MOUSE_LL`），按名单吞鼠标键 | 不碰别的进程 |
| `MouseHookGlobal` | 高级鼠标钩子（`WH_MOUSE` + `xghook_mouse.dll`），全系统生效 | 名单走共享内存，动态改 |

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

## 键盘钩子

只拦"单独按下"的键，组合键一律放行：名单里写 `VK_LWIN`，单按 Win 被吃掉，`Win + V` 照常。
拿到注入标志的只有低级钩子，所以两档能力不一样：

```cpp
#include <xghook/keyboard.h>

// 低级：本线程所在桌面生效，可以连修饰键一起拦
xghook::KeyboardHook kb;
std::string err;
if (!kb.Start({VK_LWIN}, &err)) { /* err 里是 SetWindowsHookEx 的错误码 */ }
uint64_t blocked = kb.Blocked();   // 到目前吞掉多少次
kb.Stop();

// 高级：装进系统钩子链，所有 GUI 进程都过一遍
xghook::KeyboardHookGlobal kbAll;
kbAll.Start(L"D:\\path\\xghook_kbd.dll", {VK_LWIN, VK_F24}, &err);
kbAll.Stop();
```

判定规则（`src/keyboard_filter.h` 的 `KeyFilter`）：

- 被拦的键按下时，如果已经有**别的**修饰键按着（Ctrl/Alt/Shift/Win），算组合键，放行。
- 低级钩子遇到被拦的修饰键，先吞掉不告诉系统，同时记为"待定"；如果接下来冒出别的按键，
  立刻 `SendInput` 把那个 `keydown` 补出去，让 `Win + V` 变成真正的组合键；如果到抬起都没有
  后续按键，就静静地吞掉，什么都不发。
- 只补发按下的修饰键，抬起时也补发一次 `keyup`，系统那边的按键状态不会残留。
- 高级钩子（`WH_KEYBOARD`）的 `lParam` 里没有"这是注入事件"的标志位，补发会被自己再拦一次，
  自己吞自己。所以高级模式**不拦修饰键**：名单里写 `VK_LWIN` 也不会生效，只能拦普通键。
- 自动重复会一直吞；注入事件只用来同步按键状态（`NoteDown` / `NoteUp`），不参与判定。

高级钩子的名单在共享内存里（`Local\xghook_kbd_cfg_v1`，结构见 `src/kbd_proto.h`），
DLL 懒打开、只在 `version` 变化时重读，所以同一个 `Start` 之后还能改名单，不用重装钩子。

## 鼠标钩子

和键盘同一套规则：只拦"单独按下"的鼠标键，Ctrl/Shift/Alt/Win 任一个按着的时候算组合键，放行。

```cpp
#include <xghook/mouse.h>

// 低级：全系统生效，不需要 DLL
xghook::MouseHook ms;
std::string err;
if (!ms.Start({xghook::MouseButton::Middle, xghook::MouseButton::X2}, &err)) { /* 错误码在 err */ }
uint64_t blocked = ms.Blocked();
ms.Stop();

// 高级：需要 xghook_mouse.dll（位数与调用方一致）
xghook::MouseHookGlobal msAll;
msAll.Start(L"D:\\path\\xghook_mouse.dll", {xghook::MouseButton::Middle}, &err);
```

- 可拦的键：`Left` / `Right` / `Middle` / `X1` / `X2`（对应 `MouseButton` 0..4）。
- 鼠标键本身不是修饰键，所以不需要键盘那套"延后 + 补发"：按下那一刻没有键盘修饰键就吞掉
  这次按下和对应的抬起，有修饰键就整对放行。
- 低级钩子放行带 `LLMHF_INJECTED` 的事件（`SendInput`、触摸板/笔模拟的点击），不会拦到程序
  自己合成的点击；高级钩子（`WH_MOUSE`）的 `lParam` 没有注入标志，不做这层过滤。
- 高级钩子名单在共享内存 `Local\xghook_mouse_cfg_v1`（`src/mouse_proto.h`），同样只在 `version`
  变化时重读。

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
- 键盘钩子的补发依赖 `SendInput`，对以管理员权限运行的前台窗口无效（UIPI 拦截注入），
  这时"拦 Win 单按、放行 Win+V"会退化成修饰键也不拦。
- `WH_KEYBOARD_LL` 有 `LowLevelHooksTimeout` 限制，钩子回调里不能干重活；这里只做查表判定和
  一次 `SendInput`，超时上限（默认 300 ms）足够。
- `KeyboardHookGlobal` 需要 DLL 位数与调用方一致；DLL 会被系统映射进每个装了钩子的 GUI 进程，
  32 位进程要单独编译一份 32 位 DLL。`MouseHookGlobal` 与 `xghook_mouse.dll` 同理。
- 低级鼠标钩子用 `GetAsyncKeyState` 判断组合键修饰键（Ctrl/Shift/Alt/Win），只认键盘修饰键；
  `Ctrl + 中键` 放行，单按中键吞掉。

## 构建与测试

```powershell
cmake -S . -B build -A x64 -DCPPLOCLIB_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release -R "xgt_hook|xgt_keyboard|xgt_mouse" --output-on-failure
```

- `xgt_hook`：内联挂载/直调 trampoline/停用启用/卸载/重复挂载、空参数报错，IAT 挂钩
  `GetCurrentProcessId`、停用启用、卸载、找不到导入时的报错。全在本进程，不出网。
- `xgt_hook_remote_agent`：在进程内直接调 agent 的两个导出，另起一个线程狂调被挂钩函数，
  验证并发下挂/摘不炸、计数正确、`Return` 模式改返回值。
- `xgt_hook_remote`：真起一个 `xgt_hook_target.exe`，注入 agent 改它的导出函数，
  通过共享内存观察目标进程的返回值与累加和，覆盖按名挂、按地址挂、`Return` 模式、错误路径。
- `xgt_keyboard`：不合成真实按键，直接喂事件给判定状态机（单键、组合键、被拦修饰键的补发、
  自动重复、注入事件同步、高级模式不拦修饰键），再真装一遍低级/高级钩子并调 `xghook_kbd.dll`
  里的钩子函数，验证名单内返回 1、名单外返回 0、停用后一律放行。
- `xgt_mouse`：消息到按钮号的映射、鼠标判定状态机（按下/抬起成对吞、组合键放行、名单外放行），
  再真装一遍低级/高级鼠标钩子并调 `xghook_mouse.dll` 里的钩子函数，验证名单内返回 1、
  名单外返回 0、停用后一律放行。
