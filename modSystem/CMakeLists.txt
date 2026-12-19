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
    project(XGSYSTEM VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGSYSTEM_VERSION 1.0.0)

# XGSYSTEM —— 系统集成：外观/显示/电池快照、剪贴板、电源计划与电源动作
#
# 选项：
#   XGSYSTEM_BUILD_DEMO  构建示例（默认开）

option(XGSYSTEM_BUILD_DEMO "Build the XGSYSTEM demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xgsystem STATIC src/theme.cpp src/clipboard.cpp src/power.cpp src/display_config.cpp)
add_library(XGSYSTEM::xgsystem ALIAS xgsystem)

target_compile_features(xgsystem PUBLIC cxx_std_17)
target_include_directories(xgsystem PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xgsystem PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xgsystem PRIVATE /utf-8 /W3)
else()
    target_compile_options(xgsystem PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
target_link_libraries(xgsystem PUBLIC user32 advapi32 wtsapi32 shell32 powrprof ole32)
set_target_properties(xgsystem PROPERTIES DEBUG_POSTFIX d)

if (XGSYSTEM_BUILD_DEMO)
    add_executable(xgsystem_demo demo/main.cpp)
    target_link_libraries(xgsystem_demo PRIVATE XGSYSTEM::xgsystem)
    target_compile_definitions(xgsystem_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xgsystem_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgsystem_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xgsystem_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xgsystem EXPORT XGSYSTEMTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xgsystem DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGSYSTEMTargets NAMESPACE XGSYSTEM:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgsystem)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xgsystemConfigVersion.cmake"
    VERSION ${XGSYSTEM_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xgsystemConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGSYSTEMTargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xgsystemConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xgsystemConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgsystem)