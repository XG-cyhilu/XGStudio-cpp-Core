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

// 跨进程 Hook 的参数块：调用方（静态库）和目标进程里的 agent DLL 共用这一份布局。
// 所有字段都是定长 POD，两边的结构体尺寸/偏移必须一致，改布局要同时升 kVersion。

#include <cstdint>

namespace xghook {
namespace remote {

constexpr uint32_t kMagic = 0x58474852; // 'XGHR'
constexpr uint32_t kVersion = 1;

enum Mode : int32_t {
    kModeCount = 0,  // 计数后跳到 trampoline，原函数照常执行
    kModeReturn = 1, // 计数后直接返回 value，原函数不再执行
};

enum State : int32_t {
    kStatePending = 0,
    kStateInstalled = 1,
    kStateDetached = 2,
    kStateFailed = -1,
};

struct Param {
    uint32_t magic;
    uint32_t version;

    int32_t mode;
    int32_t state;
    int32_t error; // Win32 错误码，或 agent 自己的阶段码
    int32_t reserved;

    uint32_t pid; // 仅用于排查，不参与逻辑

    uint64_t targetAddr;   // in: 0 表示按 module/function 解析
    uint64_t counterAddr;  // in/out: 0 表示由 agent 在目标进程里分配
    uint64_t value;        // in: kModeReturn 的返回值
    uint64_t trampoline;   // out
    uint64_t stubAddr;     // out: detour stub 在目标进程里的地址

    wchar_t module[64];  // in: 目标模块名或路径
    char function[128];  // in: 导出函数名
    wchar_t message[256]; // out: 失败原因
};

static_assert(sizeof(Param) < 4096, "param block must fit one page");

} // namespace remote
} // namespace xghook
