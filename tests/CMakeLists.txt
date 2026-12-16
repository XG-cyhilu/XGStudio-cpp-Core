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

# ctest 套件：每个模块一个小 exe，全部只依赖本仓库 + 系统库，可在无网 CI 上跑。
# 只有目标存在才注册，所以 -DCPPLOCLIB_BUILD_XXX=OFF 后不会因为缺目标而配置失败。

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

function(xgt_add_test name module)
    add_executable(xgt_${name} ${name}/main.cpp)
    target_link_libraries(xgt_${name} PRIVATE ${module})
    target_include_directories(xgt_${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(xgt_${name} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xgt_${name} PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgt_${name} PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    add_test(NAME xgt_${name} COMMAND xgt_${name})
    set_tests_properties(xgt_${name} PROPERTIES TIMEOUT 120)
endfunction()

if (TARGET XGCFG::xgcfg)
    xgt_add_test(cfg XGCFG::xgcfg)
endif()

if (TARGET XGFS::xgfs)
    xgt_add_test(fs XGFS::xgfs)
endif()

if (TARGET XGPATCH::xgpatch)
    xgt_add_test(patch XGPATCH::xgpatch)
endif()

if (TARGET XGWATCH::xgwatch)
    xgt_add_test(watch XGWATCH::xgwatch)
endif()

if (TARGET XGLOG::xglog)
    xgt_add_test(log XGLOG::xglog)
endif()

if (TARGET XGCRYPTO::xgcrypto)
    xgt_add_test(crypto XGCRYPTO::xgcrypto)
endif()

if (TARGET XGSECURE::xgsecure)
    xgt_add_test(secure XGSECURE::xgsecure)
endif()

if (TARGET XGTHREAD::xgthread)
    xgt_add_test(thread XGTHREAD::xgthread)
endif()

if (TARGET XGSHELL::xgshell)
    xgt_add_test(shell XGSHELL::xgshell)
endif()

if (TARGET XGPROC::xgproc)
    xgt_add_test(proc XGPROC::xgproc)
endif()

if (TARGET XGCRASH::xgcrash)
    xgt_add_test(crash XGCRASH::xgcrash)
endif()

if (TARGET XGHOOK::xghook)
    xgt_add_test(hook XGHOOK::xghook)
endif()

# 键盘钩子：低级（LL）+ 高级（WH_KEYBOARD + DLL）
if (TARGET XGHOOK::xghook AND TARGET xghook_kbd)
    add_executable(xgt_keyboard hook/keyboard.cpp)
    target_link_libraries(xgt_keyboard PRIVATE XGHOOK::xghook)
    target_include_directories(xgt_keyboard PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(xgt_keyboard PRIVATE
        UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS
        XGT_KBD_DLL="$<TARGET_FILE:xghook_kbd>")
    if (MSVC)
        target_compile_options(xgt_keyboard PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgt_keyboard PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    add_dependencies(xgt_keyboard xghook_kbd)
    add_test(NAME xgt_keyboard COMMAND xgt_keyboard)
    set_tests_properties(xgt_keyboard PROPERTIES TIMEOUT 120)
endif()

# 鼠标钩子：低级（LL）+ 高级（WH_MOUSE + DLL）
if (TARGET XGHOOK::xghook AND TARGET xghook_mouse)
    add_executable(xgt_mouse hook/mouse.cpp)
    target_link_libraries(xgt_mouse PRIVATE XGHOOK::xghook)
    target_include_directories(xgt_mouse PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(xgt_mouse PRIVATE
        UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS
        XGT_MOUSE_DLL="$<TARGET_FILE:xghook_mouse>")
    if (MSVC)
        target_compile_options(xgt_mouse PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgt_mouse PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    add_dependencies(xgt_mouse xghook_mouse)
    add_test(NAME xgt_mouse COMMAND xgt_mouse)
    set_tests_properties(xgt_mouse PROPERTIES TIMEOUT 120)
endif()

# 跨进程 Hook：agent DLL + 一个被挂钩的目标进程，只有两个目标都在才注册。
if (TARGET XGHOOK::xghook AND TARGET xghook_remote)
    add_executable(xgt_hook_target hook/remote_target.cpp)
    add_executable(xgt_hook_remote hook/remote.cpp)
    add_executable(xgt_hook_remote_agent hook/remote_agent.cpp)
    target_link_libraries(xgt_hook_remote PRIVATE XGHOOK::xghook)
    target_link_libraries(xgt_hook_remote_agent PRIVATE XGHOOK::xghook)
    target_include_directories(xgt_hook_remote PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(xgt_hook_remote_agent PRIVATE
        XGT_REMOTE_DLL="$<TARGET_FILE:xghook_remote>")
    add_dependencies(xgt_hook_remote_agent xghook_remote)
    foreach (tgt xgt_hook_target xgt_hook_remote xgt_hook_remote_agent)
        target_compile_definitions(${tgt} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        if (MSVC)
            target_compile_options(${tgt} PRIVATE /utf-8 /W3)
        else()
            target_compile_options(${tgt} PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
        endif()
    endforeach()
    target_compile_definitions(xgt_hook_remote PRIVATE
        XGT_REMOTE_DLL="$<TARGET_FILE:xghook_remote>"
        XGT_REMOTE_TARGET="$<TARGET_FILE:xgt_hook_target>")
    add_dependencies(xgt_hook_remote xghook_remote xgt_hook_target)
    add_test(NAME xgt_hook_remote COMMAND xgt_hook_remote)
    set_tests_properties(xgt_hook_remote PROPERTIES TIMEOUT 120)
    add_test(NAME xgt_hook_remote_agent COMMAND xgt_hook_remote_agent)
    set_tests_properties(xgt_hook_remote_agent PROPERTIES TIMEOUT 120)
endif()

if (TARGET XGMEDIA::xgmedia)
    xgt_add_test(media XGMEDIA::xgmedia)
endif()

if (TARGET XGNET::xgnet)
    xgt_add_test(net XGNET::xgnet)
    # tests/net 里只靠 #pragma comment(lib, "ws2_32.lib")，GCC 不认这个 pragma。
    target_link_libraries(xgt_net PRIVATE ws2_32)
endif()

if (TARGET XGIPC::xgipc)
    xgt_add_test(ipc XGIPC::xgipc)
endif()

if (TARGET XGSYSTEM::xgsystem)
    xgt_add_test(system XGSYSTEM::xgsystem)
endif()

if (TARGET XGWINDOW::xgwindow)
    xgt_add_test(window XGWINDOW::xgwindow)
endif()

if (TARGET XGHOTKEY::xghotkey)
    xgt_add_test(hotkey XGHOTKEY::xghotkey)
endif()

if (TARGET XGCORE::xgcore)
    xgt_add_test(core XGCORE::xgcore)
endif()
