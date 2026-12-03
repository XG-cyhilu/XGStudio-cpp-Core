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

// 靶子：XGNET 自带的 gzip 解码（modNet/src/gzip.cpp）。
// HTTP 响应的压缩体同样是不可信输入；解压路径的越界/死循环都该在这里被拦住。

#include "fuzz_driver.h"

#include "gzip.h"

namespace {

int One(const uint8_t* data, size_t size) {
    if (size > (64u << 10)) return 0;
    std::string in(reinterpret_cast<const char*>(data), size);
    std::string out;
    std::string err;
    xgnet::detail::Gunzip(in, out, err);
    return 0;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    return One(data, size);
}

#ifndef XG_FUZZ_LIBFUZZER
int main(int argc, char** argv) {
    // 一个真实的 gzip 流（"hello xgnet fuzz"），没有语料时也能从有效结构开始变异。
    static const uint8_t kGzip[] = { 0x1F, 0x8B, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A,
                                     0xCB, 0x48, 0xCD, 0xC9, 0xC9, 0x57, 0xA8, 0x48, 0xCF, 0x4B,
                                     0x2D, 0x51, 0x48, 0x2B, 0xAD, 0xAA, 0x02, 0x00, 0xD9, 0x30,
                                     0x1D, 0x80, 0x10, 0x00, 0x00, 0x00 };
    std::vector<std::vector<uint8_t>> seeds{ std::vector<uint8_t>(kGzip, kGzip + sizeof kGzip) };
    return xgfuzz::Main("xgnet_gunzip", One, std::move(seeds), argc, argv);
}
#endif
