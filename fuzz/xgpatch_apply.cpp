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

// 靶子：XGPATCH 的补丁解析与应用。
// 补丁文件是要从服务器下载的，属于不可信输入；头部、varint、COPY/LITERAL 边界都要抗住乱改。

#include "fuzz_driver.h"

#include <xgpatch/xgpatch.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <process.h>
#include <system_error>

namespace {

struct Env {
    std::wstring dir;
    std::wstring oldPath;
    std::wstring patchPath;
    std::wstring outPath;
};

Env& GetEnv() {
    static Env env = [] {
        Env e;
        std::error_code ec;
        std::filesystem::path dir =
            std::filesystem::temp_directory_path(ec) / (std::wstring(L"xgp_fuzz_") + std::to_wstring(_getpid()));
        std::filesystem::create_directories(dir, ec);
        e.dir = dir.wstring();
        e.oldPath = e.dir + L"\\old.bin";
        e.patchPath = e.dir + L"\\cur.xgp";
        e.outPath = e.dir + L"\\out.bin";
        std::ofstream f(std::filesystem::path(e.oldPath), std::ios::binary | std::ios::trunc);
        for (int i = 0; i < 4096; ++i) f.put(static_cast<char>((i * 37 + 11) % 251));
        return e;
    }();
    return env;
}

int One(const uint8_t* data, size_t size) {
    if (size < 36 || size > (512u << 10)) return 0;
    Env& e = GetEnv();

    {
        std::ofstream f(std::filesystem::path(e.patchPath), std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    }

    xgpatch::Info info;
    std::string err;
    if (xgpatch::Inspect(e.patchPath, info, &err)) {
        // 只对尺寸合理的头做实际应用，别让随机头去申请几十 GB 的临时文件。
        if (info.oldSize <= (8u << 20) && info.newSize <= (16u << 20)) {
            xgpatch::Apply(e.oldPath, e.patchPath, e.outPath, xgpatch::ApplyOptions{}, nullptr, nullptr, &err);
        }
    }

    std::error_code ec;
    std::filesystem::remove(e.patchPath, ec);
    std::filesystem::remove(e.outPath, ec);
    std::filesystem::remove(e.outPath + L".xgp.tmp", ec);
    return 0;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    return One(data, size);
}

#ifndef XG_FUZZ_LIBFUZZER
int main(int argc, char** argv) {
    Env& e = GetEnv();

    // 先用真实 Make 产一份补丁当种子，让变异从合法结构开始。
    std::wstring newPath = e.dir + L"\\new.bin";
    {
        std::ofstream f(std::filesystem::path(newPath), std::ios::binary | std::ios::trunc);
        for (int i = 0; i < 5000; ++i) {
            if (i >= 1500 && i < 1600) continue;  // 删一段
            f.put(static_cast<char>((i * 37 + 11) % 251));
            if (i == 800) {
                for (int k = 0; k < 40; ++k) f.put('X');  // 插一段
            }
        }
    }
    std::wstring seedPatch = e.dir + L"\\seed.xgp";
    xgpatch::Make(e.oldPath, newPath, seedPatch, xgpatch::MakeOptions{}, nullptr, nullptr, nullptr);

    std::vector<std::vector<uint8_t>> seeds;
    std::ifstream f(std::filesystem::path(seedPatch), std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (!bytes.empty()) seeds.push_back(std::move(bytes));

    std::error_code ec;
    std::filesystem::remove(newPath, ec);
    std::filesystem::remove(seedPatch, ec);

    return xgfuzz::Main("xgpatch", One, std::move(seeds), argc, argv);
}
#endif
