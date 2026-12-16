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

// 高级鼠标钩子（WH_MOUSE）与调用方之间的约定：一份具名共享内存 + 一个导出函数。
// 系统把 DLL 注入到各个 GUI 进程，DLL 里的钩子从共享内存里读拦截名单。

#pragma once

#include <cstdint>

namespace xghook {
namespace mouse {

constexpr uint32_t kMagic = 0x58474D53; // 'XGMS'
constexpr uint32_t kVersion = 1;
constexpr size_t kMaxButtons = 8;
constexpr wchar_t kMappingName[] = L"Local\\xghook_mouse_cfg_v1";
constexpr char kProcName[] = "XghookMouseProc";

struct Config {
    uint32_t magic;
    uint32_t version;   // 每次 Start/Stop 自增，DLL 靠它判断要不要重读
    uint32_t ownerPid;
    uint32_t enabled;   // 0 = 已停用（DLL 直接放行）
    uint32_t buttonCount;
    int32_t buttons[kMaxButtons];
};

} // namespace mouse
} // namespace xghook