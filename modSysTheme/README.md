# XGSYSTHEME

系统外观与显示/电源状态，只读：深色浅色、强调色、高对比度、透明效果、DPI 缩放、
显示器枚举、电池。不改任何系统设置。

```cpp
#include <xgsystheme/xgsystheme.h>

xgsystheme::EnablePerMonitorDpi();          // 建窗口之前调一次

xgsystheme::Snapshot s = xgsystheme::GetSnapshot();
if (s.apps == xgsystheme::Mode::Dark) UseDarkPalette();
Paint(s.accent.accent.r, s.accent.accent.g, s.accent.accent.b);

for (const auto& m : s.monitors)
    printf("%ls %dx%d dpi=%u scale=%.2f%s\n", m.device.c_str(), m.bounds.Width(),
           m.bounds.Height(), m.dpi, m.scale, m.primary ? " primary" : "");

// 主题一变就重新取色：回调直接把新快照给你，不用再 GetSnapshot 一次
// （回调在监视线程上跑，转到 UI 线程用 MainQueue/PostMessage 自己接一下）
xgsystheme::ThemeWatcher watcher;
watcher.Start([](const xgsystheme::Snapshot& s) { ApplyPalette(s); });

watcher.RequestRefresh();   // 需要立刻重读一次时手动催（比如刚被别的窗口挡回来）
```

## 变化通知

`ThemeWatcher` 不去轮询注册表，而是在自己的线程上建一个**不显示的顶层窗口**听系统广播：

| 消息 | 触发场景 |
| --- | --- |
| `WM_SETTINGCHANGE`（`ImmersiveColorSet` 或空） | 深/浅色、透明效果、强调色切换 |
| `WM_DWMCOLORIZATIONCOLORCHANGED` | DWM 取色变了 |
| `WM_THEMECHANGED` / `WM_SYSCOLORCHANGE` | 经典主题、系统颜色 |
| `WM_DISPLAYCHANGE` | 分辨率、显示器插拔 |
| `WM_POWERBROADCAST`（只认 `PBT_APMPOWERSTATUSCHANGE`） | 插拔电源、电量档位变化 |
| `WM_WTSSESSION_CHANGE`（只认 `WTS_SESSION_LOCK` / `WTS_SESSION_UNLOCK`） | 锁屏 / 解锁（锁屏期间可能换过主题，解锁回来重读） |

一次切换会连着来好几条消息，内部统一走 150 ms 防抖定时器，一次变化只回调一次。

锁屏/解锁靠 `WTSRegisterSessionNotification(NOTIFY_FOR_THIS_SESSION)` 注册，注册失败不影响主题
监听本身；`Stop()` 时会 `WTSUnRegisterSessionNotification`。

`RequestRefresh()` 是手动催一次；它走的是自己的窗口消息，**不是** `WM_SETTINGCHANGE`——
后者是"只能同步发送"的系统消息，`PostMessageW` 会返回 `ERROR_MESSAGE_SYNC_ONLY`。

## 取值来源

| 项目 | 来源 |
| --- | --- |
| 应用深/浅色 | `HKCU\...\Themes\Personalize\AppsUseLightTheme`（1 浅 0 深，没有这个值返回 `Unknown`） |
| 系统深/浅色 | 同上 `SystemUsesLightTheme`（任务栏、开始菜单） |
| 高对比度 | `SystemParametersInfo(SPI_GETHIGHCONTRAST)` 的 `HCF_HIGHCONTRASTON` |
| 透明效果 | 同上 `Personalize\EnableTransparency` |
| 强调色 | `HKCU\Software\Microsoft\Windows\DWM\AccentColor`（`0xAABBGGRR`）与 `ColorizationColor`（`0xAARRGGBB`） |
| 系统 DPI | `GetDpiForSystem`，取不到退回 `GetDeviceCaps(LOGPIXELSY)` |
| 显示器 | `EnumDisplayMonitors` + `GetMonitorInfoW` + `EnumDisplayDevicesW`（友好名）+ `GetDpiForMonitor`（每屏 DPI） |
| 电池 | `GetSystemPowerStatus`：是否插电、是否充电、百分比、剩余秒数 |

新 API（`GetDpiForSystem` / `GetDpiForWindow` / `GetDpiForMonitor` / `SetProcessDpiAwarenessContext`）
全部运行时 `GetProcAddress`，老系统上退到旧接口，不会因为缺导出而加载失败。

## 注意

- `Rect` 用的是物理像素：进程没设 DPI 感知时，`GetMonitorInfoW` 返回的是被系统缩放过的坐标。
  先 `EnablePerMonitorDpi()`（或清单里声明 per-monitor v2）再取。
- `apps` / `system` 有可能不一致——"应用用深色、系统用浅色"是合法的用户配置。
- `AccentColor` 的 alpha 分量不是"不透明度"，Windows 只是把 `0xCC`/`0xFF` 随手写进去；比较色值只看 rgb。
- 监听窗口必须是**不带 `WS_VISIBLE` 的顶层窗口**：消息专用窗口（`HWND_MESSAGE`）收不到广播。
  任何隐藏都不影响收消息，但用 `HWND_MESSAGE` 父窗口就会收不到。
- 停止用 `PostMessageW` 发给窗口（`WM_APP + 0x5E`）；线程消息（`PostThreadMessage`）不会进
  `DispatchMessage`，窗口过程拿不到。
- 回调在监视线程上执行，做耗时的重绘请自己转到 UI 线程，别在里面等锁。
- 电池信息走 `GetSystemPowerStatus`：台式机上 `present = false`、`percent = -1`。
