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

// 跨进程 Hook 测试用的共享状态：target 进程写，测试进程读。
// 两边必须用同一份定义，字段顺序不能动。

#include <cstdint>

constexpr uint32_t XGT_SHARED_MAGIC = 0x58475453; // 'XGTS'

struct XgtShared {
    volatile uint32_t magic;
    volatile uint32_t pid;
    volatile uint64_t calls;
    volatile int64_t sum;
    volatile int64_t last;
    // 目标进程被挂坏时留下的现场，方便定位（正常运行时都是 0）
    volatile uint32_t excCode;
    volatile uint32_t reserved;
    volatile uint64_t excAddr;
    volatile uint64_t excInfo0;
    volatile uint64_t excInfo1;
};
