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

// 靶子：XGCFG 的宽松 JSON 解析 + Dump 往返。
// 解析器处理的是"不可信输入"（用户配置、下载的清单），是这块最该 fuzz 的地方。

#include "fuzz_driver.h"

#include <xgcfg/xgcfg.h>

#include <cstring>

namespace {

int One(const uint8_t* data, size_t size) {
    if (size > (256u << 10)) return 0;
    std::string text(reinterpret_cast<const char*>(data), size);

    xgcfg::Value v;
    std::string err;
    if (xgcfg::Parse(text, v, &err, true)) {
        std::string dumped = xgcfg::Dump(v, false);
        if (dumped.size() <= (1u << 20)) {
            xgcfg::Value again;
            std::string err2;
            xgcfg::Parse(dumped, again, &err2, false);
        }
    }

    xgcfg::Value strict;
    std::string err3;
    xgcfg::Parse(text, strict, &err3, false);
    return 0;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    return One(data, size);
}

#ifndef XG_FUZZ_LIBFUZZER
int main(int argc, char** argv) {
    std::vector<std::vector<uint8_t>> seeds;
    auto add = [&](const char* s) {
        seeds.emplace_back(reinterpret_cast<const uint8_t*>(s),
                           reinterpret_cast<const uint8_t*>(s) + std::strlen(s));
    };
    add("{}");
    add("{\"a\":1,\"b\":[true,null,1.5],\"c\":{\"d\":\"x\"}}");
    add("{a:1,b:[1,2,],} /* loose */");
    add("[1,2,3,{\"k\":\"\\u4e2d\",\"n\":-1e10}]");
    return xgfuzz::Main("xgcfg", One, std::move(seeds), argc, argv);
}
#endif
