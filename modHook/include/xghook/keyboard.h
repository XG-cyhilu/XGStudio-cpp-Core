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

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// XGHOOK 的键盘部分：只拦"单独按下"的键，带修饰键的组合放行。
//
//   KeyboardHook        低级钩子（WH_KEYBOARD_LL）。全系统生效，不需要 DLL，能识别注入事件，
//                       所以修饰键（Win/Ctrl/Alt/Shift）也能做到"单独按拦、做组合键放行"。
//   KeyboardHookGlobal  高级钩子（WH_KEYBOARD）。需要 xghook_kbd.dll，由系统注入到各个 GUI 进程；
//                       只能覆盖同位数进程，拿不到注入标志，所以修饰键一律不拦（Win+V 不受影响）。
//
// 判定规则对两者一致：按下这一刻已经有修饰键按住 → 视为组合键，放行。

namespace xghook {

class KeyboardHook {
public:
    KeyboardHook() noexcept;
    ~KeyboardHook();

    KeyboardHook(const KeyboardHook&) = delete;
    KeyboardHook& operator=(const KeyboardHook&) = delete;
    KeyboardHook(KeyboardHook&&) = delete;
    KeyboardHook& operator=(KeyboardHook&&) = delete;

    // 安装钩子并起消息循环线程。keys 是虚拟键码（VK_*）。重复 Start 会先 Stop。
    bool Start(const std::vector<int>& keys, std::string* err = nullptr);
    void Stop();
    bool Running() const;

    uint64_t Blocked() const;  // 吞掉的事件数
    uint64_t Injected() const; // 为组合键补发的 keydown 次数

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class KeyboardHookGlobal {
public:
    KeyboardHookGlobal() noexcept;
    ~KeyboardHookGlobal();

    KeyboardHookGlobal(const KeyboardHookGlobal&) = delete;
    KeyboardHookGlobal& operator=(const KeyboardHookGlobal&) = delete;
    KeyboardHookGlobal(KeyboardHookGlobal&&) = delete;
    KeyboardHookGlobal& operator=(KeyboardHookGlobal&&) = delete;

    // dllPath：xghook_kbd.dll 的绝对路径，位数要和本进程一致。
    bool Start(const std::wstring& dllPath, const std::vector<int>& keys, std::string* err = nullptr);
    void Stop();
    bool Running() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace xghook
