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
    project(XGHOTKEY VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGHOTKEY_VERSION 1.0.0)

# XGHOTKEY —— 全局热键：RegisterHotKey 封装、文本解析、冲突探测、回调
#
# 选项：
#   XGHOTKEY_BUILD_DEMO  构建命令行示例（默认开）

option(XGHOTKEY_BUILD_DEMO "Build the XGHOTKEY demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xghotkey STATIC src/hotkey.cpp)
add_library(XGHOTKEY::xghotkey ALIAS xghotkey)

target_compile_features(xghotkey PUBLIC cxx_std_17)
target_include_directories(xghotkey PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xghotkey PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xghotkey PRIVATE /utf-8 /W3)
else()
    target_compile_options(xghotkey PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
target_link_libraries(xghotkey PUBLIC user32)
set_target_properties(xghotkey PROPERTIES DEBUG_POSTFIX d)

if (XGHOTKEY_BUILD_DEMO)
    add_executable(xghotkey_demo demo/main.cpp)
    target_link_libraries(xghotkey_demo PRIVATE XGHOTKEY::xghotkey)
    target_compile_definitions(xghotkey_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xghotkey_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xghotkey_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xghotkey_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xghotkey EXPORT XGHOTKEYTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xghotkey DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGHOTKEYTargets NAMESPACE XGHOTKEY:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xghotkey)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xghotkeyConfigVersion.cmake"
    VERSION ${XGHOTKEY_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xghotkeyConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGHOTKEYTargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xghotkeyConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xghotkeyConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xghotkey)