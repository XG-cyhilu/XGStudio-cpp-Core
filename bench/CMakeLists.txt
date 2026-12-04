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

# 基准程序：不注册 ctest，默认不构建。CPPLOCLIB_BUILD_BENCH=ON 才编。

if (MINGW)
    # 和测试一致：静态链 libstdc++/winpthread，不依赖 PATH 里的 MinGW DLL
    add_link_options(-static)
endif()

function(xg_add_bench_target target)
    add_executable(${target} ${ARGN})
    set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
endfunction()

if (TARGET XGPATCH::xgpatch)
    xg_add_bench_target(xgbench_patch xgbench_patch.cpp)
    target_link_libraries(xgbench_patch PRIVATE XGPATCH::xgpatch)
endif()

if (TARGET XGWATCH::xgwatch)
    xg_add_bench_target(xgbench_watch xgbench_watch.cpp)
    target_link_libraries(xgbench_watch PRIVATE XGWATCH::xgwatch)
endif()
