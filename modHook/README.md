# XGHOOK

进程内 API Hook。两块能力彼此独立，可以只用一个：

| 类型 | 做什么 | 不动的东西 |
|---|---|---|
| `InlineHook` | 把函数头改成跳转，原函数从 trampoline 继续可调 | 不用改源码、不用重链接 |
| `IatHook` | 换本进程某个模块导入表里的一个函数指针 | 一个字节的代码都不改 |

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

## 内联 Hook 怎么改

- x64：写 14 字节 `FF 25 00 00 00 00 <imm64>`（`jmp qword ptr [rip+0]`），不占寄存器；
  x86：写 5 字节 `E9 rel32`。
- 被覆盖的完整指令搬到目标附近（±2 GB 内）的 trampoline，末尾跳回 `target + stolen`。
  搬的时候会重算 RIP 相对寻址和 rel32 分支；rel32 目标如果落在被搬走的区间内，会映射到 trampoline 对应位置。
- 改字节前挂起本进程其余线程；如果某条线程正停在被覆盖的指令上，先把它的指令指针挪到 trampoline，
  避免恢复执行时踩到写了一半的跳转。卸载时也会把还停在 trampoline 里的线程送回目标函数，再释放内存。
- 指令长度解码只覆盖函数开头常见的子集。遇到 rel8 短跳（`EB`/`Jcc rel8`/`loop`）、VEX/EVEX、
  3DNow!、far jmp 会直接失败并在 `err` 里带偏移，不会硬搬。

## 边界

- 只支持同位数进程：x64 库改 x64 模块，x86 库改 x86 模块。
- 只做 IAT，不碰 EAT、延迟导入表（delay-load）。需要拦 `GetProcAddress` 的话先钩它本身。
- 不支持跨进程注入；这类需求请另配注入器（或直接用调试 API）。
- 线程冻结是"挂起全部其他线程"的粗粒度做法，不要在实时性极高的线程里频繁 Enable/Disable。
- `InlineHook` 的目标函数至少要有 x64 14 / x86 5 字节可搬迁的完整指令；太短的叶子函数会失败。
- Hook 是侵入性的：先确认目标模块的位数、调用约定和参数，再决定 detour 的签名。

## 构建与测试

```powershell
cmake -S . -B build -A x64 -DCPPLOCLIB_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release -R xgt_hook --output-on-failure
```

`xgt_hook` 覆盖：内联挂载/直调 trampoline/停用启用/卸载/重复挂载、空参数报错，
以及 IAT 挂钩 `GetCurrentProcessId`、停用启用、卸载、找不到导入时的报错。全部只在本进程内，不出网。
