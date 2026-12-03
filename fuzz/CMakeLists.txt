# Copyright 2026 XGstudio
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# SPDX-License-Identifier: Apache-2.0

# fuzz 目标：默认不参与构建。CPPLOCLIB_BUILD_FUZZ=ON 才会编。
#
#   MSVC        → 内置变异循环，成品可以直接跑（也可以挂到 ctest 当冒烟）
#   Clang + CPPLOCLIB_FUZZ_USE_LIBFUZZER=ON → 真正的 libFuzzer + ASan
#
# 详见同目录 README.md。

option(CPPLOCLIB_FUZZ_USE_LIBFUZZER "用 libFuzzer + AddressSanitizer 编译 fuzz 目标（需要 Clang）" OFF)

if(CPPLOCLIB_FUZZ_USE_LIBFUZZER AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "CPPLOCLIB_FUZZ_USE_LIBFUZZER 需要 Clang/ClangCL，当前编译器是 ${CMAKE_CXX_COMPILER_ID}")
endif()

if(MINGW AND NOT CPPLOCLIB_FUZZ_USE_LIBFUZZER)
  # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
  add_link_options(-static)
endif()

function(xg_add_fuzz_target target)
  add_executable(${target} ${ARGN})
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

  if(CPPLOCLIB_FUZZ_USE_LIBFUZZER)
    target_compile_definitions(${target} PRIVATE XG_FUZZ_LIBFUZZER=1)
    target_compile_options(${target} PRIVATE -fsanitize=fuzzer,address -g -O1 -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE -fsanitize=fuzzer,address)
    set_target_properties(${target} PROPERTIES LINKER_LANGUAGE CXX)
  else()
    if(MSVC)
      target_compile_options(${target} PRIVATE /W4 /utf-8)
      target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
      target_compile_options(${target} PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
endif()
endfunction()

# 配置解析 / Dump 往返
if(TARGET XGCFG::xgcfg)
  xg_add_fuzz_target(xgfuzz_cfg xgcfg_parse.cpp)
  target_link_libraries(xgfuzz_cfg PRIVATE XGCFG::xgcfg)
endif()

# gzip 解码（内部头在 modNet/src 下）
if(TARGET XGNET::xgnet)
  xg_add_fuzz_target(xgfuzz_net xgnet_gunzip.cpp)
  target_include_directories(xgfuzz_net PRIVATE "${CMAKE_SOURCE_DIR}/modNet/src")
  target_link_libraries(xgfuzz_net PRIVATE XGNET::xgnet)
endif()

# 补丁解析 / 应用
if(TARGET XGPATCH::xgpatch)
  xg_add_fuzz_target(xgfuzz_patch xgpatch_apply.cpp)
  target_link_libraries(xgfuzz_patch PRIVATE XGPATCH::xgpatch)
endif()

if(CPPLOCLIB_BUILD_TESTS AND NOT CPPLOCLIB_FUZZ_USE_LIBFUZZER)
  set(xg_fuzz_smoke_tests "")
  if(TARGET xgfuzz_cfg)
    add_test(NAME fuzz_cfg_smoke COMMAND xgfuzz_cfg 5000)
    list(APPEND xg_fuzz_smoke_tests fuzz_cfg_smoke)
  endif()
  if(TARGET xgfuzz_net)
    add_test(NAME fuzz_net_smoke COMMAND xgfuzz_net 5000)
    list(APPEND xg_fuzz_smoke_tests fuzz_net_smoke)
  endif()
  if(TARGET xgfuzz_patch)
    add_test(NAME fuzz_patch_smoke COMMAND xgfuzz_patch 300)
    list(APPEND xg_fuzz_smoke_tests fuzz_patch_smoke)
  endif()
  if(xg_fuzz_smoke_tests)
    set_tests_properties(${xg_fuzz_smoke_tests} PROPERTIES TIMEOUT 120)
  endif()
endif()
