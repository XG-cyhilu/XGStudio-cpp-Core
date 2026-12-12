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
    project(XGIPC VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGIPC_VERSION 1.0.0)

# XGIPC —— 本机进程间通信（命名管道，成帧消息）
#
# 选项：
#   XGIPC_BUILD_DEMO  构建示例（默认开）

option(XGIPC_BUILD_DEMO "Build the XGIPC demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xgipc STATIC src/xgipc.cpp)
add_library(XGIPC::xgipc ALIAS xgipc)

target_compile_features(xgipc PUBLIC cxx_std_17)
target_include_directories(xgipc PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xgipc PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xgipc PRIVATE /utf-8 /W3)
else()
    target_compile_options(xgipc PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
set_target_properties(xgipc PROPERTIES DEBUG_POSTFIX d)

if (XGIPC_BUILD_DEMO)
    add_executable(xgipc_demo demo/main.cpp)
    target_link_libraries(xgipc_demo PRIVATE XGIPC::xgipc)
    target_compile_definitions(xgipc_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xgipc_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgipc_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xgipc_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xgipc EXPORT XGIPCTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xgipc DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGIPCTargets NAMESPACE XGIPC:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgipc)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xgipcConfigVersion.cmake"
    VERSION ${XGIPC_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xgipcConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGIPCTargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xgipcConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xgipcConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgipc)
