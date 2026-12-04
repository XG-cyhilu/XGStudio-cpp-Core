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

// XGPATCH 基准：生成 → 应用 → 逐字节校验，输出补丁比例与两段吞吐。
// 数据不是纯随机：4 KB 块里 3/4 来自同一个池，1/4 随机，接近"有重复段的二进制"。

#include <xgpatch/xgpatch.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <process.h>
#include <random>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

double Ms(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

std::vector<uint8_t> MakeOld(size_t bytes) {
    std::mt19937 rng(12345);
    std::vector<uint8_t> pool(1u << 20);
    for (auto& b : pool) b = static_cast<uint8_t>(rng());

    std::vector<uint8_t> data(bytes);
    for (size_t off = 0; off < bytes; off += 4096) {
        size_t n = (bytes - off < 4096) ? bytes - off : 4096;
        if ((off / 4096) % 4 == 3) {
            for (size_t i = 0; i < n; ++i) data[off + i] = static_cast<uint8_t>(rng());
        } else {
            size_t src = (rng() % ((1u << 20) / 4096)) * 4096;
            for (size_t i = 0; i < n; ++i) data[off + i] = pool[src + i];
        }
    }
    return data;
}

std::vector<uint8_t> MakeNew(const std::vector<uint8_t>& old) {
    std::mt19937 rng(67890);
    std::vector<uint8_t> data = old;

    size_t insertAt = data.size() / 4;
    std::vector<uint8_t> ins(64 * 1024);
    for (auto& b : ins) b = static_cast<uint8_t>(rng());
    data.insert(data.begin() + static_cast<std::ptrdiff_t>(insertAt), ins.begin(), ins.end());

    size_t replaceAt = data.size() / 2;
    for (size_t i = 0; i < 128 * 1024; ++i) data[replaceAt + i] = static_cast<uint8_t>(rng());

    size_t eraseAt = data.size() * 3 / 4;
    data.erase(data.begin() + static_cast<std::ptrdiff_t>(eraseAt),
               data.begin() + static_cast<std::ptrdiff_t>(eraseAt + 32 * 1024));
    return data;
}

void WriteFile(const std::wstring& path, const std::vector<uint8_t>& data) {
    std::ofstream f(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

std::vector<uint8_t> ReadFile(const std::wstring& path) {
    std::ifstream f(std::filesystem::path(path), std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

} // namespace

int main(int argc, char** argv) {
    size_t mb = argc > 1 ? static_cast<size_t>(std::strtoull(argv[1], nullptr, 10)) : 32;
    int rounds = argc > 2 ? std::atoi(argv[2]) : 3;
    if (mb == 0) mb = 32;
    if (rounds <= 0) rounds = 1;

    std::error_code ec;
    std::filesystem::path dir =
        std::filesystem::temp_directory_path(ec) / (std::wstring(L"xgbench_patch_") + std::to_wstring(_getpid()));
    std::filesystem::create_directories(dir, ec);
    const std::wstring oldPath = (dir / L"old.bin").wstring();
    const std::wstring newPath = (dir / L"new.bin").wstring();
    const std::wstring patchPath = (dir / L"delta.xgp").wstring();
    const std::wstring outPath = (dir / L"out.bin").wstring();

    std::printf("xgbench_patch: %.1f MB, %d round(s)\n", static_cast<double>(mb), rounds);
    std::vector<uint8_t> old = MakeOld(mb * 1024 * 1024);
    std::vector<uint8_t> expected = MakeNew(old);
    WriteFile(oldPath, old);
    WriteFile(newPath, expected);

    double bestMake = 0.0, bestApply = 0.0, bestTotal = 0.0;
    uint64_t patchBytes = 0, copied = 0, literal = 0;
    uint32_t copyOps = 0, literalOps = 0;
    bool ok = true;

    for (int r = 0; r < rounds; ++r) {
        xgpatch::Stats makeStats, applyStats;
        xgpatch::Progress progress;
        std::string err;

        auto t0 = Clock::now();
        if (!xgpatch::Make(oldPath, newPath, patchPath, xgpatch::MakeOptions{}, &makeStats, &progress, &err)) {
            std::printf("make failed: %s\n", err.c_str());
            ok = false;
            break;
        }
        auto t1 = Clock::now();
        if (!xgpatch::Apply(oldPath, patchPath, outPath, xgpatch::ApplyOptions{}, &applyStats, &progress, &err)) {
            std::printf("apply failed: %s\n", err.c_str());
            ok = false;
            break;
        }
        auto t2 = Clock::now();

        double makeMs = Ms(t0, t1);
        double applyMs = Ms(t1, t2);
        if (r == 0 || makeMs + applyMs < bestTotal) {
            bestTotal = makeMs + applyMs;
            bestMake = makeMs;
            bestApply = applyMs;
            patchBytes = makeStats.patchBytes;
            copied = makeStats.copiedBytes;
            literal = makeStats.literalBytes;
            copyOps = makeStats.copyOps;
            literalOps = makeStats.literalOps;
        }

        std::vector<uint8_t> got = ReadFile(outPath);
        if (got != expected) {
            std::printf("verify failed on round %d\n", r + 1);
            ok = false;
            break;
        }
    }

    if (ok) {
        const double newMB = static_cast<double>(expected.size()) / (1024.0 * 1024.0);
        const double pct = 100.0 * static_cast<double>(patchBytes) / static_cast<double>(expected.size());
        std::printf("new=%.1f MB patch=%.2f MB (%.1f%%)\n", newMB,
                    static_cast<double>(patchBytes) / (1024.0 * 1024.0), pct);
        std::printf("make=%.1f ms (%.1f MB/s)  apply=%.1f ms (%.1f MB/s)\n", bestMake,
                    newMB / (bestMake / 1000.0), bestApply, newMB / (bestApply / 1000.0));
        std::printf("copy=%.2f MB/%u ops  literal=%.2f MB/%u ops  verify=OK\n",
                    static_cast<double>(copied) / (1024.0 * 1024.0), copyOps,
                    static_cast<double>(literal) / (1024.0 * 1024.0), literalOps);
    }

    std::filesystem::remove_all(dir, ec);
    return ok ? 0 : 1;
}
