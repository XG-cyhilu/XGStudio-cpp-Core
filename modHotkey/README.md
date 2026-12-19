# XGHOTKEY

全局热键（`XGHOTKEY::xghotkey`）：基于 `RegisterHotKey` 的薄封装，后台线程消息循环收 `WM_HOTKEY`；支持热键序列、长按触发和占用查询。

```cpp
#include <xghotkey/xghotkey.h>

xghotkey::Hotkey hk;
std::string err;
xghotkey::ParseHotkey(L"Ctrl+Alt+Space", hk, &err);
std::wstring text = xghotkey::FormatHotkey(hk);        // "Ctrl+Alt+Space"
bool free = xghotkey::IsHotkeyAvailable(hk, &err);     // 冲突探测

xghotkey::HotkeyManager mgr;
mgr.Start(&err);
int id = mgr.Register(hk, [](int id, const xghotkey::Hotkey& hk) {
    // 热键线程回调；更新 UI 请切回自己的 UI 线程
}, &err);

// 长按：按住 500ms 触发一次
int holdId = mgr.RegisterHold(hk, 500, [](int, const xghotkey::Hotkey&) {}, &err);

// 序列："Ctrl+K, Ctrl+C"（也支持 "->" 分隔），步骤超时默认 2000ms
std::vector<xghotkey::Hotkey> seq;
xghotkey::ParseHotkeySequence(L"Ctrl+K, Ctrl+C", seq, &err);
int seqId = mgr.RegisterSequence(L"Ctrl+K, Ctrl+C", [](int, const xghotkey::Hotkey&) {}, 2000, &err);

// 占用查询
auto occ = xghotkey::QueryHotkeyOccupant(hk, &mgr);
// occ.available / occ.busy / occ.ownedByCurrentProcess / occ.processId / occ.hotkeyId / occ.error

mgr.Unregister(id);
```

| 接口 | 说明 |
|---|---|
| `ParseHotkey` | 解析 `Ctrl`/`Alt`/`Shift`/`Win`/`NoRepeat` + 键名；支持 A-Z、0-9、F1-F24、Space/Tab/Enter/Esc/Delete/Insert/Home/End/PageUp/PageDown/方向键/媒体键等 |
| `FormatHotkey` | 规范化输出（修饰键顺序 Ctrl、Alt、Shift、Win、NoRepeat） |
| `IsHotkeyAvailable` | 用临时隐藏窗口实际 `RegisterHotKey` 再注销来探测；被占用返回 false，`err = "already registered (1409)"` |
| `HotkeyManager::Start/Stop` | 起/停后台消息循环线程，重复 Start 会先 Stop |
| `HotkeyManager::Register` | 注册热键并分配 id（>0）；失败返回 0，`err` 带系统错误码；必须在 Start 之后调用 |
| `HotkeyManager::RegisterHold` | 长按触发：按住达到 `holdMs` 后回调一次（自动加 `NoRepeat`，松开前不重复） |
| `HotkeyManager::RegisterSequence` | 注册多步热键序列（`ParseHotkeySequence` / `FormatHotkeySequence` 可解析和格式化 `"Ctrl+K, Ctrl+C"`、`"Ctrl+K -> Ctrl+C"`） |
| `HotkeyManager::Unregister/UnregisterAll/IsRegistered/RegisteredIds/FindRegistered` | 注销单个/全部、查询已注册 id、按组合查本管理器内 id |
| `QueryHotkeyOccupant` | 返回 `HotkeyOccupant{available,busy,ownedByCurrentProcess,processId,hotkeyId,error}` |

- 冲突检测与注册失败都保留 Win32 错误码（`ERROR_HOTKEY_ALREADY_REGISTERED = 1409`）；
- 回调在热键线程上执行，不要在回调里直接摸窗口；
- 序列用 `WH_KEYBOARD_LL` 监听按键（不吞事件），匹配完成或超时后通过消息循环回调；非系统热键，不会屏蔽原按键；
- 占用查询说明：**Windows 没有公开 API 能反查外部占用热键的进程**。传入自己的 `HotkeyManager` 可识别本进程注册的 `hotkeyId` / `processId`；外部占用只能返回 `busy=true, ownedByCurrentProcess=false, processId=0, error=1409`。
- 不依赖 `modHook`；需要拦截组合键之外的低级键盘事件请用 XGHOOK 的 `KeyboardHook`。

## 构建与测试

CMake 目标 `XGHOTKEY::xghotkey`，选项 `XGHOTKEY_BUILD_DEMO`，依赖 `user32`。
`xgt_hotkey` 覆盖：文本解析/格式化、非法输入、`IsHotkeyAvailable`、`HotkeyManager` 注册/重复注册冲突/注销/重注册、
`UnregisterAll`、未 Start 调用报错、Start/Stop 状态、序列解析/格式化、占用查询（本进程识别与外部 busy）、
长按与序列合成按键触发。测试用冷门组合（Ctrl+Alt+Shift+F22/F23/F24）并在结束时注销，不改系统设置。