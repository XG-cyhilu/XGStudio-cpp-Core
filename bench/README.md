# bench

两个手工基准，默认不构建，也不进 ctest——它们测的是吞吐和延迟，数字随机器/杀软/磁盘变化，
不适合当回归门槛。

```bat
cmake -S . -B build -A x64 -DCPPLOCLIB_BUILD_BENCH=ON
cmake --build build --config Release --parallel
build\bench\Release\xgbench_patch.exe 32 3
build\bench\Release\xgbench_watch.exe 2000
```

## xgbench_patch

`xgbench_patch [sizeMB] [rounds]`，默认 32 MB / 3 轮。

- 旧文件按 4 KB 块生成：3/4 从同一个 1 MB 池里取，1/4 随机，模拟"有重复段的二进制"。
- 新文件在 1/4 处插 64 KB、1/2 处换 128 KB、3/4 处删 32 KB，全部随机内容。
- 每轮跑 `Make` + `Apply`，读回输出逐字节比对；报告补丁大小/比例、两段耗时与 MB/s、
  COPY/LITERAL 的字节与操作数。取多轮里最快的一次。

## xgbench_watch

`xgbench_watch [files]`，默认 2000，递归监听 4 个子目录。

- 先 `Start`（1 MB 内核缓冲、16384 队列），再连续新建 N 个文件，`Poll` 到"每个文件都见到 Added"
  或 30 秒超时。
- 分别报告"建文件耗时"和"看事件耗时"——前者经常被 Defender 拖慢，别把它算到 watcher 头上。
- 最后打印 `Dropped` / `Overflows`；有丢事件时进程返回 2。
