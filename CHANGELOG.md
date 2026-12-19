# 变更记录

格式遵循 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)，版本号遵循语义化版本。
每个模块目录下另有自己的 README，写的是**怎么用**；这里只记**什么时候加了什么**。

## [未发布] — 2026-12-16

### 变更（BREAKING）

- **XGSYSTHEME（`modSysTheme/`）并入 XGSYSTEM（`modSystem/`）**：命名空间改为 `xgsystem`，
  目标改为 `XGSYSTEM::xgsystem`，开关改为 `CPPLOCLIB_BUILD_SYSTEM`，测试改名为 `xgt_system`；
  原主题/显示/电池快照与 `ThemeWatcher` 全部保留。旧 `modSysTheme/`、`XGSYSTHEME::xgsystheme`、
  `CPPLOCLIB_BUILD_SYSTHEME` 不再存在。
- **XGDECODE（`modDecode/`）并入 XGMEDIA（`modMedia/`）**：命名空间改为 `xgmedia`，
  目标改为 `XGMEDIA::xgmedia`，开关改为 `CPPLOCLIB_BUILD_MEDIA`，测试改名为 `xgt_media`；
  原文本/二进制/反混淆/媒体头解析与 WIC 图片编解码 API 全部保留。旧 `modDecode/`、
  `XGDECODE::xgdecode`、`CPPLOCLIB_BUILD_DECODE` 不再存在。

### 移除（BREAKING）

- **XGDL（`modDownload/`）停止维护并从仓库删除**，连同 `XGDL::xgdl` 目标、`CPPLOCLIB_BUILD_DOWNLOAD`
  选项、`xgt_download_selfcheck` 用例、XGCORE 聚合头里的 `xgdl` 分支，以及各文档中的引用一并移除。
  XGDL目前已停止维护（已删除），如有下载库需要我推荐Zoe（winsoft666/Zoe | MIT）和aria2（aria2/aria2 | GNU GPLv2）。
- **XGZIP（`modZip/`）停止维护并从仓库删除**，`XGZIP::xgzip` 目标、`CPPLOCLIB_BUILD_ZIP` 选项、
  `tests/zip/` 用例和文档引用一并移除。XGZIP 已停止维护（已删除）：zip/deflate 交给 zlib（zlib License）即可，
  没必要自己维护一套 inflate/deflate。

### 新增模块

- **XGPATCH**（`modPatch/`）：二进制差量。内容定义分块（gear 滚动哈希）+ 旧文件 64 位块索引，
  新文件查表产出 `COPY` / `LITERAL` 操作流；36 字节头带大小与 CRC32，可变长编码，
  `.xgp.tmp` + `MoveFileEx` 原子落盘，`Inspect` 可只读头预览，`Apply` 校验旧文件大小、越界、总长度与整文件 CRC。
- **XGWATCH**（`modWatch/`）：目录监控。`ReadDirectoryChangesW` + 一条后台线程 + 有界队列，
  `Poll` 取事件（新增/删除/修改/重命名，重命名合成带 `oldPath` 的一条）；支持递归、文件/目录开关、
  文件名通配与路径前缀过滤、缓冲区溢出与队列丢弃计数。
- **XGHOOK**（`modHook/`）：进程内 API Hook。`InlineHook` 在 x64 写 14 字节绝对跳转、x86 写 5 字节
  `E9 rel32`，把被覆盖的完整指令搬到 ±2 GB 内的 trampoline 并重算 RIP 相对/rel32；改字节前挂起其余线程，
  停在被改区域的指令指针会同步挪到 trampoline。`IatHook` 只替换本进程某个模块导入表的槽位，不动代码。
  两者都是 RAII，支持停用/启用/重复挂载，失败时 `err` 带原因。
- **XGHOOK 跨进程**（`modHook/`）：新增 `xghook_remote.dll`（agent）与 `RemoteHook`。调用方按 pid 注入
  agent，在目标进程里用同一套 `InlineHook` 改导出函数或绝对地址，行为为"计数透传"或"计数后改返回值"，
  调用次数通过 `ReadProcessMemory` 从目标进程读；卸载时先恢复原字节、等在途调用退出再释放 trampoline。
  参数块协议、PE 导出解析、32/64 位数校验都在库内完成，不需要 map 文件。
- **XGHOOK 键盘钩子**（`modHook/`）：新增 `KeyboardHook`（`WH_KEYBOARD_LL`）与 `KeyboardHookGlobal`
  （`WH_KEYBOARD` + `xghook_kbd.dll`）。只拦用户点名的"单独按下"的键，组合键一律放行（拦住 Win 时
  `Win + V` 照常）；低级钩子把被拦的修饰键先吞下、发现后续按键就用 `SendInput` 补发，
  高级钩子拿不到注入标志、补发会自我循环，因此只拦非修饰键。名单走共享内存 `Local\xghook_kbd_cfg_v1`，
  装好之后可以改名单而不重装钩子。
- **XGIPC**（`modIpc/`）：本机进程间通信。命名管道（`\\.\pipe\`）上的双向成帧消息：
  8 字节头（长度 + 类型）+ payload，单条上限 16 MiB。服务端是**连接池**：后台线程持续 accept，
  每连接一条读线程把成帧消息推进收件箱，`Recv` 取消息并带回连接号与 pid，另有 `Clients` /
  `ClientCount` / `WaitClients` / `Send(id)` / `Broadcast` / `Disconnect(id)`——主题变更、图标列表刷新
  这类"一端发、多端收"的场景不用自己维护连接列表。`Connection::Recv` 超时不会吃掉半条消息
  （已读字节留在连接里，下次接着读），`Interrupt()` 能叫醒阻塞读；`Broadcast` 对慢消费者是阻塞写，
  大消息请自行放工作线程并让接收端同时收。`Disconnect` 会标记踢人、叫醒读线程并由读线程关闭句柄，
  不会出现"取消了 I/O 但读线程还在轮询、连接永远不关"的竞态。
- **XGSYSTHEME**（`modSysTheme/`）：系统外观与显示/电源状态（只读）。深浅色模式（应用 / 系统分开）、
  强调色与 DWM 着色色、高对比度、透明效果、系统 DPI 与缩放、显示器枚举（物理/工作区、每屏 DPI、
  主屏标记）、电池状态。`ThemeWatcher` 用**不显示的顶层窗口**收系统广播（`WM_SETTINGCHANGE` 的
  `ImmersiveColorSet`、`WM_DWMCOLORIZATIONCOLORCHANGED`、`WM_THEMECHANGED`、`WM_SYSCOLORCHANGE`、
  `WM_DISPLAYCHANGE`、`WM_POWERBROADCAST`），150 ms 防抖后把新快照交给回调，切换主题立刻生效；
  `RequestRefresh()` 可手动催一次。新 DPI API 全部运行时动态取，老系统退到 `GetDeviceCaps`。
- **XGSHELL 图标提取**（`modShell/`）：`ExtractFileIcon` 走 `IShellItemImageFactory` 取 exe / .lnk /
  .ico / 任意文件的图标，输出 32 位带 alpha 的 PNG 字节（反预乘）；另有 `ExtractIconAt` 按序号取
  （`ExtractIconEx` + `DrawIconEx` 缩放到指定尺寸）和 `CountIcons`。另有 `HiconToRgba` /
  `ExtractFileIconRgba` / `WindowIconRgba` 直接把 `HICON` 转成 `R8G8B8A8_UNORM` 的顶朝下像素缓冲，
  正好能喂给 D3D11 纹理——`IShellItemImageFactory` 的 `HBITMAP` 与 `WM_GETICON` 的 `HICON` 都补齐了。
- **XGDECODE**（`modDecode/`）：解码工具箱。文本层做 UTF-8/UTF-16/代码页互转与 hex/base32/URL/HTML/C 转义；
  二进制层提供带边界检查的 `ByteReader`/`ByteWriter`、LEB128、MSB 位读与 `HexDump`；反混淆层有
  XOR（定长密钥/自动猜单字节）与 RC4；媒体层按文件头读出图片/视频/音频的宽高、时长、声道、采样率与编码，
  并可用 WIC 把图片解码成 RGBA（可缩放）、把 RGBA 编成 PNG。
- **XGWINDOW**（`modWindow/`）：窗口辅助。置顶/无边框切换、DWM 圆角与深色标题栏属性、
  捕获排除（`SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)`）、分层透明度、矩形读写、
  跨显示器移动与在当前显示器内居中；无效句柄统一返回 false。
- **XGHOTKEY**（`modHotkey/`）：全局热键。`ParseHotkey` / `FormatHotkey` 支持 Ctrl/Alt/Shift/Win/NoRepeat
  与字母数字/F1-F24/命名键（`+` 或 `-` 分隔）；`IsHotkeyAvailable` 做占用探测；`HotkeyManager`
  在隐藏窗口消息线程上注册/注销热键，冲突保留 `ERROR_HOTKEY_ALREADY_REGISTERED`（1409），
  回调按注册表分发，`UnregisterAll` 一次清空。

### 新增能力

- **XGSYSTEM 剪贴板与电源**（`modSystem/`）：剪贴板文本/图片（CF_DIBV5 写入，兼容 DIB 24/32bpp）/
  文件（CF_HDROP）读写与清空，`ClipboardWatcher` 用隐藏窗口 + `AddClipboardFormatListener`
  做 100 ms 防抖回调；`ListPowerPlans` / `GetActivePowerPlan` / `SetActivePowerPlan` 管理电源计划，
  `ExecutePowerAction` 支持 Sleep/Hibernate/Lock/LogOff/Restart/Shutdown，
  `SetKeepAwake` / `AllowSleep` 基于 `SetThreadExecutionState` 防休眠。
- **XGMEDIA 音频与 SMTC**（`modMedia/`）：WASAPI 枚举渲染设备、查询默认设备、读写音量与静音；
  直接按 WinRT 原生 ABI 调 `GlobalSystemMediaTransportControlsSessionManager`（MinGW 可编译，
  不依赖 C++/WinRT），读取当前媒体会话的来源应用/曲名/歌手/专辑/播放状态/进度/可控制项，
  并支持 TogglePlayPause/Play/Pause/Next/Previous 控制命令。
- **XGHOOK 鼠标钩子**（`modHook/`）：`MouseHook`（`WH_MOUSE_LL`）与 `MouseHookGlobal`（`WH_MOUSE` +
  `xghook_mouse.dll`），名单支持 `Left` / `Right` / `Middle` / `X1` / `X2`。和键盘同一套规则：只拦
  单独按下的鼠标键，Ctrl/Shift/Alt/Win 任一按着时算组合键放行；按下被吞则对应抬起也吞。
  低级钩子放行 `LLMHF_INJECTED` 合成事件；高级钩子名单走共享内存 `Local\xghook_mouse_cfg_v1`。
- **XGSHELL 缩略图 / 图标缓存 / 任务栏**（`modShell/`）：`ExtractFileThumbnailRgba` 走
  `IShellItemImageFactory` 的 `SIIGBF_THUMBNAILONLY` 输出 RGBA（拿不到返回 false，不退成图标）；
  `IconCache` 线程安全 LRU 按 (路径, 尺寸) 缓存图标、`Hits`/`Misses` 可查；`Taskbar` 封装
  `ITaskbarList3` 的进度条、覆盖图标与缩略图提示，无任务栏环境 `Valid()` 为 false 且方法安全返回 false。
- **XGIPC 异步广播**（`modIpc/`）：新增 `Server::BroadcastAsync(msg)`——消息排进每个客户端的发送队列
  立即返回（不卡慢消费者），每客户端上限 64 条（满了跳过），由每连接独立的写线程按序发出。
  `Connection::Send` 改为 Overlapped + 分片等待，`Interrupt()` 能叫醒卡在满管道写里的写线程；
  `Disconnect`/`Stop` 会先等读、写线程都退出再关句柄。
- **XGSYSTHEME 锁屏/解锁通知**（`modSysTheme/`）：`ThemeWatcher` 注册
  `WTSRegisterSessionNotification`，收到 `WM_WTSSESSION_CHANGE` 的 `WTS_SESSION_LOCK` /
  `WTS_SESSION_UNLOCK` 时也会防抖重读并回调（锁屏期间可能换过主题，解锁回来立刻跟上）。
- **XGMEDIA SMTC 封面缩略图**（`modMedia/`）：新增 `GetCurrentMediaThumbnail(Image&, maxDim, err)` 与
  `GetCurrentMediaCoverPng(std::vector<uint8_t>&, maxDim, err)`：通过 `IMediaProperties::get_Thumbnail`
  取当前媒体缩略图流，经 `CreateStreamOverRandomAccessStream` 读字节后交给 WIC 解码成 RGBA 或编码成 PNG；
  无封面/无会话时返回 false 并带 err。MinGW 下补了 `shcore` 中条件隐藏的声明。
- **XGWINDOW DPI / 点击穿透 / 阴影 / 淡入淡出 / 贴边**（`modWindow/`）：新增 `SetThreadDpiAwareness` /
  `GetThreadDpiAwareness`（运行时动态取 `SetThreadDpiAwarenessContext` 等）、`GetWindowDpi`、
  `SetClickThrough` / `IsClickThrough`、`SetDropShadow`、`FadeWindow`、`SnapToEdge`（支持半屏）。
- **XGSYSTEM 显示器配置**（`modSystem/`）：新增 `DisplayInfo` / `DisplayMode` 与 `ListDisplays` /
  `ListDisplayModes` / `SetDisplayMode` / `SetPrimaryDisplay`。活动显示器通过 `QueryDisplayConfig` 读取并
  用 GDI 兜底；切换分辨率/刷新率先 `CDS_TEST` 再应用；设置主屏走 `CDS_SET_PRIMARY | CDS_UPDATEREGISTRY`。
- **XGHOTKEY 序列 / 长按 / 占用查询**（`modHotkey/`）：新增 `ParseHotkeySequence` / `FormatHotkeySequence`
  （`,` 或 `->` 分隔）、`HotkeyManager::RegisterHold`（按住达到 holdMs 触发一次）、
  `HotkeyManager::RegisterSequence`（`WH_KEYBOARD_LL` 监听按键、不吞事件，匹配完成后经消息循环回调）、
  `FindRegistered` 与 `QueryHotkeyOccupant`。Windows 无公开 API 反查外部热键占用进程，外部占用只返回
  `busy=true / error=1409`，本进程注册可识别 `hotkeyId` 与 `processId`。
- **fuzz**（`fuzz/`）：`CPPLOCLIB_BUILD_FUZZ=ON` 时编译三个目标，分别覆盖 XGCFG 解析与 Dump 往返、
  XGNET 的 gzip 解码、XGPATCH 的补丁解析与应用。MSVC 下用内置变异循环跑（可当 ctest 冒烟），
  `CPPLOCLIB_FUZZ_USE_LIBFUZZER=ON` + Clang 时切换为 libFuzzer + ASan。默认关闭，CI 不受影响。
- **GCC / MinGW-w64 构建（可选）**：MSVC 仍是默认工具链；新增 GNU 分支的编译选项、`-municode`
  与可执行文件的 `-static` 链接，测试与 fuzz 冒烟在 GCC 16.2（UCRT/posix）下 14/14 通过。
  XGNET 仍只走 MSVC（仓库里的静态 libcurl 是 MSVC 产物）。
- **bench**（`bench/`）：`CPPLOCLIB_BUILD_BENCH=ON` 时编两个手工基准——`xgbench_patch`
  输出补丁比例与 Make/Apply 吞吐，`xgbench_watch` 压递归监听的 Added 延迟与溢出计数。
  默认关闭，不进 ctest。

### 修复

- **XGNET 压缩炸弹防护**：`Request::maxDecompressedBytes`（默认 64 MB，`0` = 不限）限制 gunzip
  的输出量，超过立即失败并清空结果；`tests/net` 增加“161 字节 gzip 解出 128 KB”的拒绝用例，
  以及默认上限下正常解压的对照。

## [1.0.0] — 2026-11-24

首个完整的聚合版本。12 个模块 + 聚合头，全部独立可构建、独立可 `find_package`。

### 新增模块

- **XGSHELL**（`modShell/`）：单实例互斥与"唤起已有窗口"、协议/文件关联（只写 `HKCU\Software\Classes`）、
  `IShellLink` 快捷方式读写、开机自启、托盘图标、已知文件夹、`OpenUrl/RevealInExplorer`、提权重启。
- **XGCRASH**（`modCrash/`）：SEH、`std::terminate`、可选 VEH 三路汇到一份 MiniDump，固定目录 +
  保留最近 N 份 + 写完回调；栈溢出时主动跳过 VEH，避免二次崩溃。
- **XGCORE**（`modCore/`）：聚合头 `<xgcore/xgcore.h>`（`__has_include` 逐个判定）+ 版本宏 +
  运行期版本/构建时间/已编译模块清单。

### 新增能力

- **XGDL**：`TaskOptions`（期望字节数、多种哈希、优先级、镜像列表、请求头、`resume`、`mtimeMs`）；
  `.part` 断点续传（`Range: bytes=N-`，服务端忽略 Range 时自动回退全量重下）；MD5/SHA1/SHA256/SHA512 校验；
  失败时自动轮换下一个镜像；全局限速 `maxSpeedBytesPerSec`；下载完成写回 `mtimeMs`。
- **XGFS**：长路径规范化、磁盘剩余空间、目录总大小、原子目录替换、删除重试。
- **XGSECURE**（新库）：Base64 / Base64Url、密码学随机、HMAC-SHA256、AES-256-GCM 密封、PBKDF2-HMAC-SHA256。
- **XGZIP（写入端）**：`Writer`（`AddFile` / `AddMemory` / `AddDirectory` / `Commit`），store 与固定 Huffman
  deflate 两种方式；`.tmp` 原子提交；UTF-8 文件名；压不小就退回 store。
- **XGNET**：系统代理探测（含 PAC URL）、`Accept-Encoding: gzip` + 自带 gunzip（`Response::decompressed`）、
  URL/query 编解码、cookie jar（`SetCookieFile / DumpCookies / ClearCookies`）。
- **XGCFG**：`Dirty()` 脏标记、`SetOnChange` 变更回调、`Merge`（对象深合并 / 数组与标量整体替换）、
  `Binder` 结构体字段双向绑定（`Pull` 不覆盖默认值、`Push` 只写差异）。
- **XGTHREAD**：`CancelToken`（跨线程协作取消，下载/IO 统一语义）。

### 修复

- XGDL：`MoveFileEx` 与写盘线程抢同一句柄导致改名失败 → `Sink::closed` 标志 + `WaitSinkClosed` 等待收尾。
  此前偶发"文件下完了但 rename failed"就是它。
- XGDL：`curl_multi_*` 非线程安全，多线程同时 Submit 会炸 → `Engine::curlMu_` 把 `add_handle / perform /
  info_read / remove_handle / cleanup` 全部串行化。
- XGNET：确认仓库自带的静态 libcurl 编的是 `CURL_ZLIB=OFF / HTTP_ONLY=ON`，不会自动解 gzip →
  改由库自己 gunzip，README 原"没开压缩"的说明同步修正。

### 新增

- **ctest 套件**：`tests/` 下每个模块一条用例（`-DCPPLOCLIB_BUILD_TESTS=ON` 开启），
  全都不出网 —— 网络相关只打 127.0.0.1；XGDL 直接复用 demo 里的 `--selfcheck`。
  本机 13 条全绿，耗时约 17 秒。
- **GitHub Actions**：`.github/workflows/windows.yml`（`windows-latest`，不指定生成器，
  configure → build → `ctest`，约 50 秒）。CI 范围是 11 个不依赖外部的模块：XGDL / XGNET 需要静态
  libcurl，vcpkg 的 curl 包接口带 `$<LINK_ONLY:...>`、CMake 4.x 生成导出文件时会报错，因此这两者的
  回归留在本地 `--selfcheck` / demo。已在 README 中写明。

### 未做（刻意的）

- 不自更新模块、不做安装任务图、不做目录监控 —— 需要产品形态才能定，属上层领域逻辑。
- 不做证书/签名解析 —— 静态 libcurl 已走 schannel，证书校验交给系统。
- 不引 gtest —— 每个用例自带 20 行断言头，省一个依赖，也省一次 `FetchContent`。
