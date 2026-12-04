// Copyright 2026 XGstudio
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// SPDX-License-Identifier: Apache-2.0

// XGWATCH 压力：递归监听 4 个子目录，连续新建 N 个文件，统计"全部看见"的耗时与吞吐。
// 重点是看内核缓冲/队列是否溢出，而不是做精确微基准。

#include <xgwatch/xgwatch.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <process.h>
#include <set>
#include <string>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;

double Ms(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

} // namespace

int main(int argc, char** argv) {
    int count = argc > 1 ? std::atoi(argv[1]) : 2000;
    if (count <= 0) count = 2000;

    std::error_code ec;
    std::filesystem::path dir =
        std::filesystem::temp_directory_path(ec) / (std::wstring(L"xgbench_watch_") + std::to_wstring(_getpid()));
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const int kDirs = 4;
    for (int d = 0; d < kDirs; ++d) std::filesystem::create_directories(dir / (L"d" + std::to_wstring(d)), ec);

    xgwatch::Options opt;
    opt.recursive = true;
    opt.files = true;
    opt.dirs = false;
    opt.bufferBytes = 1024 * 1024;
    opt.queueCapacity = 16384;

    xgwatch::Watcher watcher;
    std::string err;
    if (!watcher.Start(dir.wstring(), opt, &err)) {
        std::printf("start failed: %s\n", err.c_str());
        std::filesystem::remove_all(dir, ec);
        return 1;
    }

    std::printf("xgbench_watch: %d files across %d dirs\n", count, kDirs);
    auto t0 = Clock::now();
    for (int i = 0; i < count; ++i) {
        std::filesystem::path p = dir / (L"d" + std::to_wstring(i % kDirs)) / (L"f" + std::to_wstring(i) + L".txt");
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f << "bench " << i;
    }
    auto tCreate = Clock::now();

    std::set<std::wstring> seen;
    uint64_t events = 0;
    const auto deadline = t0 + std::chrono::seconds(30);
    while (static_cast<int>(seen.size()) < count && Clock::now() < deadline) {
        xgwatch::Event e;
        while (watcher.Poll(e, 50)) {
            ++events;
            if (e.action == xgwatch::Action::Added) seen.insert(e.path);
        }
    }
    auto t1 = Clock::now();

    double elapsed = Ms(t0, t1);
    double createMs = Ms(t0, tCreate);
    std::printf("create=%.1f ms  watch=%.1f ms  total=%.1f ms\n", createMs, Ms(tCreate, t1), elapsed);
    std::printf("seen=%zu/%d events=%llu (%.0f files/s end-to-end)\n", seen.size(), count,
                static_cast<unsigned long long>(events),
                elapsed > 0 ? static_cast<double>(seen.size()) / (elapsed / 1000.0) : 0.0);
    std::printf("dropped=%llu overflows=%llu\n", static_cast<unsigned long long>(watcher.Dropped()),
                static_cast<unsigned long long>(watcher.Overflows()));

    watcher.Stop();
    std::filesystem::remove_all(dir, ec);
    return seen.size() == static_cast<size_t>(count) ? 0 : 2;
}
