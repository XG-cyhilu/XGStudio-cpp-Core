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

// 主题一变就重新取色（回调在监视线程上）
xgsystheme::ThemeWatcher watcher;
watcher.Start([&] { ApplyPalette(xgsystheme::GetSnapshot()); });
```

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
- `ThemeWatcher` 盯的是注册表变化（个性化 + DWM 两个键），**不**覆盖分辨率/显示器插拔/电源状态变化；
  那类变化要自己听 `WM_DISPLAYCHANGE` 与 `WM_POWERBROADCAST`。
- 主题切换会连着写多个值，监听内部有 150 ms 等待，一次变化只回调一次。
- 电池信息走 `GetSystemPowerStatus`：台式机上 `present = false`、`percent = -1`。
