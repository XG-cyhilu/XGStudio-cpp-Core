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
    project(XGDECODE VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGDECODE_VERSION 1.0.0)

# XGDECODE —— 文本/二进制/反混淆/媒体头解析 + WIC 图片解码
#
# 选项：
#   XGDECODE_BUILD_DEMO  构建命令行示例（默认开）

option(XGDECODE_BUILD_DEMO "Build the XGDECODE demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xgdecode STATIC src/xgdecode.cpp src/media.cpp)
add_library(XGDECODE::xgdecode ALIAS xgdecode)

target_compile_features(xgdecode PUBLIC cxx_std_17)
target_include_directories(xgdecode PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xgdecode PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xgdecode PRIVATE /utf-8 /W3)
else()
    target_compile_options(xgdecode PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
target_link_libraries(xgdecode PRIVATE windowscodecs ole32)
set_target_properties(xgdecode PROPERTIES DEBUG_POSTFIX d)

if (XGDECODE_BUILD_DEMO)
    add_executable(xgdecode_demo demo/main.cpp)
    target_link_libraries(xgdecode_demo PRIVATE XGDECODE::xgdecode)
    target_compile_definitions(xgdecode_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xgdecode_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgdecode_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xgdecode_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xgdecode EXPORT XGDECODETargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xgdecode DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGDECODETargets NAMESPACE XGDECODE:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgdecode)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xgdecodeConfigVersion.cmake"
    VERSION ${XGDECODE_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xgdecodeConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGDECODETargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xgdecodeConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xgdecodeConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgdecode)
