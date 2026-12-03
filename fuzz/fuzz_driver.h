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

#pragma once

// 极小的 fuzz 驱动：
//   * 用 clang-cl 编（-fsanitize=fuzzer,address）时只提供 LLVMFuzzerTestOneInput，main 交给 libFuzzer；
//   * 用 MSVC 编时走内置变异循环，能当 ctest 冒烟跑，也能在没装 LLVM 的机器上抓崩溃。
//
// 用法（MSVC 冒烟）：fuzz_xgcfg [iterations] [corpus_dir] [rng_seed]

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace xgfuzz {

using Target = int (*)(const uint8_t*, size_t);

inline std::vector<uint8_t> Mutate(const std::vector<uint8_t>& in, std::mt19937& rng) {
    std::vector<uint8_t> out = in;
    if (out.empty()) out.push_back(0);
    const uint32_t rounds = 1 + (rng() % 8);
    for (uint32_t i = 0; i < rounds; ++i) {
        uint32_t op = rng() % 6;
        if (out.empty()) out.push_back(static_cast<uint8_t>(rng()));
        size_t pos = rng() % out.size();
        switch (op) {
        case 0:  // 翻一位
            out[pos] ^= static_cast<uint8_t>(1u << (rng() % 8));
            break;
        case 1:  // 换字节
            out[pos] = static_cast<uint8_t>(rng());
            break;
        case 2: {  // 插入
            size_t n = 1 + rng() % 32;
            std::vector<uint8_t> add(n);
            for (auto& b : add) b = static_cast<uint8_t>(rng());
            out.insert(out.begin() + static_cast<std::ptrdiff_t>(pos), add.begin(), add.end());
            break;
        }
        case 3: {  // 删除
            size_t n = 1 + rng() % 64;
            n = std::min(n, out.size() - pos);
            out.erase(out.begin() + static_cast<std::ptrdiff_t>(pos),
                      out.begin() + static_cast<std::ptrdiff_t>(pos + n));
            break;
        }
        case 4: {  // 复制一段
            size_t n = 1 + rng() % 128;
            n = std::min(n, out.size() - pos);
            std::vector<uint8_t> dup(out.begin() + static_cast<std::ptrdiff_t>(pos),
                                     out.begin() + static_cast<std::ptrdiff_t>(pos + n));
            out.insert(out.begin() + static_cast<std::ptrdiff_t>(pos), dup.begin(), dup.end());
            break;
        }
        default:  // 截断
            out.resize(pos + 1);
            break;
        }
        if (out.size() > (1u << 20)) out.resize(1u << 20);
    }
    return out;
}

inline int Main(const char* name, Target target, std::vector<std::vector<uint8_t>> seeds, int argc, char** argv) {
    int iterations = argc > 1 ? std::atoi(argv[1]) : 20000;
    std::string corpusDir = argc > 2 ? argv[2] : "";
    uint32_t rngSeed = argc > 3 ? static_cast<uint32_t>(std::strtoul(argv[3], nullptr, 10)) : 20261203u;
    if (iterations <= 0) iterations = 20000;

    std::vector<std::vector<uint8_t>> corpus;
    if (!corpusDir.empty()) {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(corpusDir, ec)) {
            if (!e.is_regular_file()) continue;
            std::ifstream f(e.path(), std::ios::binary);
            std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (!b.empty() && b.size() <= (1u << 20)) corpus.push_back(std::move(b));
            if (corpus.size() >= 64) break;
        }
    }
    for (auto& s : seeds) corpus.push_back(std::move(s));
    if (corpus.empty()) corpus.push_back({});

    std::mt19937 rng(rngSeed);
    int step = iterations > 1000 ? iterations / 10 : 100;
    for (int i = 0; i < iterations; ++i) {
        const auto& base = corpus[rng() % corpus.size()];
        std::vector<uint8_t> input = Mutate(base, rng);
        try {
            target(input.data(), input.size());
        } catch (...) {
            std::printf("%s: target threw on iteration %d\n", name, i);
            return 3;
        }
        if (step && (i + 1) % step == 0) std::printf("%s: %d/%d\n", name, i + 1, iterations);
    }
    std::printf("%s: %d iterations, %zu seeds, ok\n", name, iterations, corpus.size());
    return 0;
}

} // namespace xgfuzz
