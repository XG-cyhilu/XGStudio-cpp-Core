# XGSYSTEM

系统集成薄层（`XGSYSTEM::xgsystem`），三块能力合在一个静态库里：

- **外观与显示**：深色/浅色、强调色/着色色、高对比度、透明效果、DPI 与每屏缩放、显示器枚举、电池状态，以及监听系统广播的 `ThemeWatcher`；
- **剪贴板**：文本、RGBA 图片、文件列表的读写，`ClearClipboard`，以及 `ClipboardWatcher` 变化通知；
- **电源**：电源计划枚举/切换，锁屏/睡眠/休眠/注销/重启/关机，`SetKeepAwake` 防休眠。

由原 `modSysTheme`（外观/显示）并入 clipboard 与 power 后改名而来。

## 外观与显示

```cpp
#include <xgsystem/xgsystem.h>

xgsystem::EnablePerMonitorDpi();          // 建窗口之前调一次
xgsystem::Snapshot s = xgsystem::GetSnapshot();
if (s.apps == xgsystem::Mode::Dark) UseDarkPalette();

xgsystem::ThemeWatcher watcher;
watcher.Start([](const xgsystem::Snapshot& s) { ApplyPalette(s); });  // 监视线程回调
```

深浅色读的是"个性化"里那两个开关：

- 应用模式 `HKCU\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize\AppsUseLightTheme`
- 系统模式 同上 `\SystemUsesLightTheme`（任务栏、开始菜单）

强调色读 `HKCU\Software\Microsoft\Windows\DWM\AccentColor`（ABGR）与 `ColorizationColor`。

`ThemeWatcher` 用不显示的顶层窗口收系统广播：`WM_SETTINGCHANGE (ImmersiveColorSet)`、`WM_DWMCOLORIZATIONCOLORCHANGED`、`WM_DISPLAYCHANGE`、`WM_POWERBROADCAST`、`WM_THEMECHANGED`、`WM_SYSCOLORCHANGE`、`WM_WTSSESSION_CHANGE`（锁屏/解锁），150 ms 防抖后重新取一份 `Snapshot` 回调；`RequestRefresh()` 手动催一次。回调在监视线程上执行，不要在里面直接摸窗口。

DPI 新 API 动态取，老系统退到 `GetDeviceCaps`；`ScaleForWindow(nullptr)` 退回系统缩放。

### 显示器配置

```cpp
std::vector<xgsystem::DisplayInfo> displays;
xgsystem::ListDisplays(displays, &err);          // 活动显示器：设备名/友好名/位置/尺寸/刷新率/是否主屏

std::vector<xgsystem::DisplayMode> modes;
xgsystem::ListDisplayModes(displays[0].device, modes, &err);
xgsystem::SetDisplayMode(displays[0].device, modes[0], &err);
xgsystem::SetPrimaryDisplay(displays[0].device, &err);
```

- `ListDisplays` 走 `GetDisplayConfigBufferSizes` / `QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS)`，读 source/target 设备信息与模式；拿不到时退回 `EnumDisplaySettingsExW`；
- `ListDisplayModes` 用 `EnumDisplaySettingsExW` 枚举该设备支持的分辨率/刷新率/色深；
- `SetDisplayMode` 先 `CDS_TEST` 确认模式支持再应用，失败时 `err` 带 `DISP_CHANGE_*` 码；
- `SetPrimaryDisplay` 把目标设备挪到 `(0,0)` 并 `CDS_SET_PRIMARY | CDS_UPDATEREGISTRY`；
- 无显示器/远程会话下可能只能拿到主屏信息，相关失败返回 `false` + `err`，不会崩。

## 剪贴板

```cpp
xgsystem::SetClipboardText(L"你好");
std::wstring text;
xgsystem::GetClipboardText(text);

xgsystem::ClipboardImage img{2, 2, { /* 2*2*4 RGBA */ }};
xgsystem::SetClipboardImage(img);
xgsystem::GetClipboardImage(img);

xgsystem::SetClipboardFiles({L"D:\\a.txt", L"D:\\b.txt"});
std::vector<std::wstring> files;
xgsystem::GetClipboardFiles(files);
```

- 所有函数内部对 `OpenClipboard` 做重试（别的进程可能短暂占用），失败时 `err` 带系统错误码；
- 图片写 `CF_DIBV5`（32 位带 alpha），读取兼容 24/32 位的 `CF_DIB` / `CF_DIBV5`，32 位全 0 alpha 当作不透明；
- 文件走 `CF_HDROP`；
- `ClipboardWatcher`：隐藏顶层窗口 + `AddClipboardFormatListener`（`WM_CLIPBOARDUPDATE`），100 ms 防抖后在监视线程回调。

## 电源

```cpp
std::vector<xgsystem::PowerPlanInfo> plans;
xgsystem::ListPowerPlans(plans);
xgsystem::PowerPlanInfo active;
xgsystem::GetActivePowerPlan(active);
xgsystem::SetActivePowerPlan(plans[0].id);

xgsystem::ExecutePowerAction(xgsystem::PowerAction::Lock);
xgsystem::SetKeepAwake(true, true);   // 当前线程保持系统/屏幕唤醒
xgsystem::AllowSleep();
```

- 电源计划走 `PowerEnumerate` / `PowerReadFriendlyName` / `PowerGetActiveScheme` / `PowerSetActiveScheme`；
- `ExecutePowerAction` 支持 `Sleep` / `Hibernate` / `Lock` / `LogOff` / `Restart` / `Shutdown`，注销/重启/关机会先启用 `SE_SHUTDOWN_NAME` 权限；只负责发起，失败时 `err` 带系统错误码；
- `SetKeepAwake` / `AllowSleep` 封装 `SetThreadExecutionState`，作用于调用线程（需要常驻的线程自己持有）。

## 构建与测试

依赖系统库 `user32 advapi32 wtsapi32 shell32 powrprof ole32`，无第三方依赖。CMake 目标 `XGSYSTEM::xgsystem`，选项 `XGSYSTEM_BUILD_DEMO`。

`xgt_system` 用例覆盖外观取值合法性、`ThemeWatcher` 启动/刷新/停止、剪贴板文本/图片/文件往返回读、`ClipboardWatcher` 回调、电源计划枚举与 `SetKeepAwake`/`AllowSleep`、活动显示器枚举/模式列表与非法显示模式/不存在设备的失败路径（不会真的切换分辨率或主屏）。