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

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.20)
    project(XGHOOK VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGHOOK_VERSION 1.0.0)

# XGHOOK —— 进程内 API Hook（内联 detour + IAT）
#
# 选项：
#   XGHOOK_BUILD_DEMO  构建命令行示例（默认开）

option(XGHOOK_BUILD_DEMO "Build the XGHOOK demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xghook STATIC src/xghook.cpp src/remote/client.cpp src/keyboard.cpp src/keyboard_filter.cpp src/mouse.cpp src/mouse_filter.cpp)
add_library(XGHOOK::xghook ALIAS xghook)

target_compile_features(xghook PUBLIC cxx_std_17)
target_include_directories(xghook PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xghook PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xghook PRIVATE /utf-8 /W3)
else()
    target_compile_options(xghook PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
set_target_properties(xghook PROPERTIES DEBUG_POSTFIX d POSITION_INDEPENDENT_CODE ON)

# 跨进程 agent：注入目标进程后在里面挂本地 Hook，只导出 Install/Uninstall 两个入口。
add_library(xghook_remote SHARED src/remote/agent.cpp)
set_target_properties(xghook_remote PROPERTIES
    PREFIX ""
    OUTPUT_NAME "xghook_remote"
    POSITION_INDEPENDENT_CODE ON)
target_link_libraries(xghook_remote PRIVATE XGHOOK::xghook)
target_compile_definitions(xghook_remote PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xghook_remote PRIVATE /utf-8 /W3)
else()
    target_compile_options(xghook_remote PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

# 高级键盘钩子的 DLL：被系统注入到各 GUI 进程，靠共享内存读拦截名单。
add_library(xghook_kbd SHARED src/kbd_agent.cpp src/keyboard_filter.cpp)
set_target_properties(xghook_kbd PROPERTIES
    PREFIX ""
    OUTPUT_NAME "xghook_kbd"
    POSITION_INDEPENDENT_CODE ON)
target_include_directories(xghook_kbd PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(xghook_kbd PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xghook_kbd PRIVATE /utf-8 /W3)
else()
    target_compile_options(xghook_kbd PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

# 高级鼠标钩子的 DLL：被系统注入到各 GUI 进程，靠共享内存读拦截名单。
add_library(xghook_mouse SHARED src/mouse_agent.cpp src/mouse_filter.cpp)
set_target_properties(xghook_mouse PROPERTIES
    PREFIX ""
    OUTPUT_NAME "xghook_mouse"
    POSITION_INDEPENDENT_CODE ON)
target_include_directories(xghook_mouse PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(xghook_mouse PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xghook_mouse PRIVATE /utf-8 /W3)
else()
    target_compile_options(xghook_mouse PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

if (XGHOOK_BUILD_DEMO)
    add_executable(xghook_demo demo/main.cpp)
    target_link_libraries(xghook_demo PRIVATE XGHOOK::xghook)
    target_compile_definitions(xghook_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xghook_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xghook_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xghook_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xghook xghook_remote xghook_kbd xghook_mouse EXPORT XGHOOKTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xghook DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGHOOKTargets NAMESPACE XGHOOK:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xghook)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xghookConfigVersion.cmake"
    VERSION ${XGHOOK_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xghookConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGHOOKTargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xghookConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xghookConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xghook)
