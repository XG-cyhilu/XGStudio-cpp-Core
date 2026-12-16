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
    project(XGWINDOW VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGWINDOW_VERSION 1.0.0)

# XGWINDOW —— 窗口管理：置顶、无边框、DWM 圆角/深色标题栏、捕获排除、多显示器居中
#
# 选项：
#   XGWINDOW_BUILD_DEMO  构建示例（默认开）

option(XGWINDOW_BUILD_DEMO "Build the XGWINDOW demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xgwindow STATIC src/window.cpp)
add_library(XGWINDOW::xgwindow ALIAS xgwindow)

target_compile_features(xgwindow PUBLIC cxx_std_17)
target_include_directories(xgwindow PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xgwindow PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xgwindow PRIVATE /utf-8 /W3)
else()
    target_compile_options(xgwindow PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
target_link_libraries(xgwindow PUBLIC user32 dwmapi)
set_target_properties(xgwindow PROPERTIES DEBUG_POSTFIX d)

if (XGWINDOW_BUILD_DEMO)
    add_executable(xgwindow_demo demo/main.cpp)
    target_link_libraries(xgwindow_demo PRIVATE XGWINDOW::xgwindow)
    target_compile_definitions(xgwindow_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xgwindow_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgwindow_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xgwindow_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xgwindow EXPORT XGWINDOWTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xgwindow DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGWINDOWTargets NAMESPACE XGWINDOW:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgwindow)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xgwindowConfigVersion.cmake"
    VERSION ${XGWINDOW_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xgwindowConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGWINDOWTargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xgwindowConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xgwindowConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgwindow)