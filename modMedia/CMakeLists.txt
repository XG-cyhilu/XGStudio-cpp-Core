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
    project(XGMEDIA VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGMEDIA_VERSION 1.0.0)

# XGMEDIA —— 文本/二进制/反混淆/文件头与 WIC 图片 + WASAPI 音频 + SMTC 系统媒体会话
#
# 选项：
#   XGMEDIA_BUILD_DEMO  构建命令行示例（默认开）

option(XGMEDIA_BUILD_DEMO "Build the XGMEDIA demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xgmedia STATIC src/decode.cpp src/probe_image.cpp src/audio.cpp src/media_session.cpp)
add_library(XGMEDIA::xgmedia ALIAS xgmedia)

target_compile_features(xgmedia PUBLIC cxx_std_17)
target_include_directories(xgmedia PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xgmedia PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xgmedia PRIVATE /utf-8 /W3)
else()
    target_compile_options(xgmedia PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
target_link_libraries(xgmedia PRIVATE windowscodecs ole32 runtimeobject shcore)
set_target_properties(xgmedia PROPERTIES DEBUG_POSTFIX d)

if (XGMEDIA_BUILD_DEMO)
    add_executable(xgmedia_demo demo/main.cpp)
    target_link_libraries(xgmedia_demo PRIVATE XGMEDIA::xgmedia)
    target_compile_definitions(xgmedia_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xgmedia_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgmedia_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xgmedia_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xgmedia EXPORT XGMEDIATargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xgmedia DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGMEDIATargets NAMESPACE XGMEDIA:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgmedia)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xgmediaConfigVersion.cmake"
    VERSION ${XGMEDIA_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xgmediaConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGMEDIATargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xgmediaConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xgmediaConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgmedia)