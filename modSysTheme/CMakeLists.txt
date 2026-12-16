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
    project(XGSYSTHEME VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGSYSTHEME_VERSION 1.0.0)

# XGSYSTHEME —— 系统外观/显示/电源状态（深色浅色、强调色、DPI、显示器、电池）
#
# 选项：
#   XGSYSTHEME_BUILD_DEMO  构建示例（默认开）

option(XGSYSTHEME_BUILD_DEMO "Build the XGSYSTHEME demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xgsystheme STATIC src/xgsystheme.cpp)
add_library(XGSYSTHEME::xgsystheme ALIAS xgsystheme)

target_compile_features(xgsystheme PUBLIC cxx_std_17)
target_include_directories(xgsystheme PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xgsystheme PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xgsystheme PRIVATE /utf-8 /W3)
else()
    target_compile_options(xgsystheme PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
target_link_libraries(xgsystheme PUBLIC user32 advapi32 wtsapi32)
set_target_properties(xgsystheme PROPERTIES DEBUG_POSTFIX d)

if (XGSYSTHEME_BUILD_DEMO)
    add_executable(xgsystheme_demo demo/main.cpp)
    target_link_libraries(xgsystheme_demo PRIVATE XGSYSTHEME::xgsystheme)
    target_compile_definitions(xgsystheme_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xgsystheme_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgsystheme_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xgsystheme_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xgsystheme EXPORT XGSYSTHEMETargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xgsystheme DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGSYSTHEMETargets NAMESPACE XGSYSTHEME:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgsystheme)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xgsysthemeConfigVersion.cmake"
    VERSION ${XGSYSTHEME_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xgsysthemeConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGSYSTHEMETargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xgsysthemeConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xgsysthemeConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgsystheme)
