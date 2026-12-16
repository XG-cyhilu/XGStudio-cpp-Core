# XGWINDOW

窗口管理辅助（`XGWINDOW::xgwindow`）：置顶、无边框、DWM 圆角 / 深色标题栏、捕获排除、分层透明度、多显示器移动/居中。

```cpp
#include <xgwindow/xgwindow.h>

xgwindow::SetBorderless(hwnd, true);
xgwindow::SetTopMost(hwnd, true);
xgwindow::SetRoundedCorners(hwnd, xgwindow::CornerPreference::Round);   // Win11
xgwindow::SetDarkTitleBar(hwnd, true);                                  // Win10 1809+
xgwindow::SetExcludedFromCapture(hwnd, true);                           // WDA_EXCLUDEFROMCAPTURE
xgwindow::SetLayeredAlpha(hwnd, 230);
xgwindow::CenterOnMonitor(hwnd, -1);        // -1 = 窗口当前所在显示器
xgwindow::MoveToMonitor(hwnd, 1, true);      // 第 2 台显示器工作区居中
```

| 接口 | 说明 |
|---|---|
| `SetTopMost` / `IsTopMost` | `SetWindowPos(HWND_TOPMOST / HWND_NOTOPMOST)` + `SWP_NOACTIVATE`，不抢焦点 |
| `SetBorderless` / `IsBorderless` | `WS_OVERLAPPEDWINDOW` ↔ `WS_POPUP`，带 `SWP_FRAMECHANGED` |
| `SetRoundedCorners` | `DWMWA_WINDOW_CORNER_PREFERENCE = 33`（Default / DoNotRound / Round / RoundSmall） |
| `SetDarkTitleBar` | `DWMWA_USE_IMMERSIVE_DARK_MODE = 20`，失败时退回老属性号 19 |
| `SetExcludedFromCapture` | `SetWindowDisplayAffinity`，`WDA_EXCLUDEFROMCAPTURE`（Win10 2004+） |
| `SetLayeredAlpha` | 加 `WS_EX_LAYERED` + `SetLayeredWindowAttributes(LWA_ALPHA)` |
| `GetBounds` / `SetBounds` | 屏幕坐标矩形读写（`SetWindowPos`，不激活窗口） |
| `CenterOnMonitor` / `MoveToMonitor` | 按工作区居中/移动；索引越界退回主显示器 |

- 所有 `hwnd` 参数是 `void*`，公开头不引 `<windows.h>`；
- 无效句柄返回 `false`，不崩；
- DWM 属性在没有 DWM 的组合/老系统上会返回 `false`，调用方可以按需忽略。

## 构建与测试

CMake 目标 `XGWINDOW::xgwindow`，选项 `XGWINDOW_BUILD_DEMO`，依赖 `user32 dwmapi`。
`xgt_window` 用不显示的窗口验证：置顶/取消、无边框/恢复、DWM 属性不崩、捕获排除不崩、透明度设置、
矩形读写、多显示器居中落在对应工作区内。全程不显示任何可见窗口。