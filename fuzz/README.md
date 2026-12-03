# fuzz

对"吃不可信输入"的三个入口做模糊测试：

| 目标 | 模块 | 入口 |
| --- | --- | --- |
| `xgfuzz_cfg` | XGCFG | 宽松 JSON 解析 + `Dump` 往返（配置文件、清单） |
| `xgfuzz_net` | XGNET | `detail::Gunzip`，HTTP 响应里的 gzip 体 |
| `xgfuzz_patch` | XGPATCH | 补丁头解析 + `Apply`，从服务器下发的 `.xgp` |

默认不编。打开：

```bat
cmake -S . -B build -A x64 -DCPPLOCLIB_BUILD_FUZZ=ON -DCPPLOCLIB_BUILD_TESTS=ON
cmake --build build --config Release --parallel
```

## MSVC / GCC：内置变异循环

没有 libFuzzer 也能跑——`fuzz/fuzz_driver.h` 里有个几百行的变异器（翻位/换字节/插入/删除/复制/截断），
从种子或语料目录出发跑固定轮数。适合当 ctest 冒烟，也适合在没装 LLVM 的机器上抓崩溃。
MSVC 和 MinGW-w64 GCC 都能编这套驱动（GCC 下 `-static` 链 libstdc++，不依赖 PATH 里的 DLL）。

```bat
build\fuzz\Release\xgfuzz_cfg.exe 20000
build\fuzz\Release\xgfuzz_net.exe 20000 corpus\net
build\fuzz\Release\xgfuzz_patch.exe 5000
```

参数：`[iterations] [corpus_dir] [rng_seed]`。种子固定时结果可复现；挂了会打印轮次并以非零退出。

打开 `CPPLOCLIB_BUILD_TESTS` 后，三个目标会自动注册成 `fuzz_*_smoke`，各跑固定轮数（超时 120 秒）。

## Clang：libFuzzer + ASan

装了 LLVM 的机器上：

```bat
cmake -S . -B build-fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang-cl ^
      -DCPPLOCLIB_BUILD_FUZZ=ON -DCPPLOCLIB_FUZZ_USE_LIBFUZZER=ON
cmake --build build-fuzz
build-fuzz\fuzz\xgfuzz_cfg.exe corpus\cfg -max_total_time=600
```

这时 `LLVMFuzzerTestOneInput` 由 libFuzzer 驱动，内置变异循环不参与编译（`XG_FUZZ_LIBFUZZER`）。
如果本机的 clang-cl 不认 `-fsanitize=fuzzer`，把编译器换成 `clang++ --target=x86_64-pc-windows-msvc`
（同一个 LLVM 里的另一个驱动），其余参数不变。
本仓库的 CI 用 MSVC 编这三个冒烟目标并挂进 ctest（XGNET 被排除，所以 CI 里没有 `xgfuzz_net`）；
libFuzzer 只在装了 LLVM 的本地机器上跑。

## 语料

`fuzz/corpus/<target>/` 放种子文件即可（每个文件一条输入，上限 1 MB，最多读 64 个）：

- `cfg/`：几份真实配置；空对象、数组、注释、非 UTF-8 字节都值得放一份。
- `net/`：正常 gzip 流、截断的流、坏 CRC、超大 deflate 块。
- `patch/`：用 `xgpatch` demo 对一个真实旧文件生成 `.xgp`，再手工截断/改头部各存一份。

MSVC 驱动每次都从种子重新变异，不会写回语料；要攒语料请用 libFuzzer 模式。
