// Copyright 2026 XGstudio
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// SPDX-License-Identifier: Apache-2.0

#include "xgsystem/xgsystem.h"

#include <windows.h>

#include <cmath>
#include <string>

namespace xgsystem {
namespace {

std::string WinError(const char* what, LONG code) {
    return std::string(what) + " failed (" + std::to_string(static_cast<long long>(code)) + ")";
}

bool CurrentMode(const std::wstring& device, DEVMODEW& dm) {
    ZeroMemory(&dm, sizeof dm);
    dm.dmSize = sizeof dm;
    return EnumDisplaySettingsExW(device.c_str(), ENUM_CURRENT_SETTINGS, &dm, 0) != FALSE;
}

} // namespace

bool ListDisplays(std::vector<DisplayInfo>& out, std::string* err) {
    if (err) err->clear();
    out.clear();
    const UINT32 flags = QDC_ONLY_ACTIVE_PATHS;
    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    LONG lr = GetDisplayConfigBufferSizes(flags, &pathCount, &modeCount);
    if (lr != ERROR_SUCCESS) {
        if (err) *err = WinError("GetDisplayConfigBufferSizes", lr);
        return false;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    lr = QueryDisplayConfig(flags, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
    if (lr != ERROR_SUCCESS) {
        if (err) *err = WinError("QueryDisplayConfig", lr);
        return false;
    }
    paths.resize(pathCount);

    for (const auto& path : paths) {
        if ((path.flags & DISPLAYCONFIG_PATH_ACTIVE) == 0) continue;

        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src.header.size = sizeof src;
        src.header.adapterId = path.sourceInfo.adapterId;
        src.header.id = path.sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS) continue;

        DISPLAYCONFIG_TARGET_DEVICE_NAME tgt{};
        tgt.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tgt.header.size = sizeof tgt;
        tgt.header.adapterId = path.targetInfo.adapterId;
        tgt.header.id = path.targetInfo.id;
        const bool hasTarget = DisplayConfigGetDeviceInfo(&tgt.header) == ERROR_SUCCESS;

        DisplayInfo info;
        info.device = src.viewGdiDeviceName;
        if (hasTarget) info.friendlyName = tgt.monitorFriendlyDeviceName;

        const UINT32 srcIdx = path.sourceInfo.modeInfoIdx;
        if (srcIdx != DISPLAYCONFIG_PATH_MODE_IDX_INVALID && srcIdx < modes.size() &&
            modes[srcIdx].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) {
            const auto& sm = modes[srcIdx].sourceMode;
            info.width = static_cast<int32_t>(sm.width);
            info.height = static_cast<int32_t>(sm.height);
            info.x = sm.position.x;
            info.y = sm.position.y;
        }

        const UINT32 tgtIdx = path.targetInfo.modeInfoIdx;
        if (tgtIdx != DISPLAYCONFIG_PATH_MODE_IDX_INVALID && tgtIdx < modes.size() &&
            modes[tgtIdx].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) {
            const auto& sig = modes[tgtIdx].targetMode.targetVideoSignalInfo;
            if (sig.vSyncFreq.Denominator != 0) {
                info.refreshHz = static_cast<uint32_t>(
                    std::lround(static_cast<double>(sig.vSyncFreq.Numerator) /
                                static_cast<double>(sig.vSyncFreq.Denominator)));
            }
        }

        // 少数驱动拿不到 source/target mode，退回 GDI 当前模式兜底。
        if (info.width == 0 || info.height == 0 || info.refreshHz == 0) {
            DEVMODEW dm{};
            if (CurrentMode(info.device, dm)) {
                if (info.width == 0) info.width = static_cast<int32_t>(dm.dmPelsWidth);
                if (info.height == 0) info.height = static_cast<int32_t>(dm.dmPelsHeight);
                if (info.refreshHz == 0) info.refreshHz = dm.dmDisplayFrequency;
                if (info.x == 0 && info.y == 0) {
                    info.x = dm.dmPosition.x;
                    info.y = dm.dmPosition.y;
                }
            }
        }
        info.primary = info.x == 0 && info.y == 0;
        out.push_back(std::move(info));
    }
    return true;
}

bool ListDisplayModes(const std::wstring& device, std::vector<DisplayMode>& out,
                      std::string* err) {
    if (err) err->clear();
    out.clear();
    if (device.empty()) {
        if (err) *err = "empty display device";
        return false;
    }
    DEVMODEW dm{};
    for (DWORD i = 0;; ++i) {
        ZeroMemory(&dm, sizeof dm);
        dm.dmSize = sizeof dm;
        if (!EnumDisplaySettingsExW(device.c_str(), i, &dm, 0)) break;
        DisplayMode m;
        m.width = static_cast<int32_t>(dm.dmPelsWidth);
        m.height = static_cast<int32_t>(dm.dmPelsHeight);
        m.refreshHz = dm.dmDisplayFrequency;
        m.bitsPerPixel = dm.dmBitsPerPel;
        if (m.width <= 0 || m.height <= 0) continue;
        out.push_back(m);
    }
    if (out.empty()) {
        if (err) *err = "no display modes";
        return false;
    }
    return true;
}

bool SetDisplayMode(const std::wstring& device, const DisplayMode& mode, std::string* err) {
    if (err) err->clear();
    if (device.empty() || mode.width <= 0 || mode.height <= 0) {
        if (err) *err = "invalid display mode";
        return false;
    }
    DEVMODEW dm{};
    dm.dmSize = sizeof dm;
    dm.dmPelsWidth = static_cast<DWORD>(mode.width);
    dm.dmPelsHeight = static_cast<DWORD>(mode.height);
    dm.dmBitsPerPel = mode.bitsPerPixel ? mode.bitsPerPixel : 32;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    if (mode.refreshHz != 0) {
        dm.dmDisplayFrequency = mode.refreshHz;
        dm.dmFields |= DM_DISPLAYFREQUENCY;
    }
    LONG r = ChangeDisplaySettingsExW(device.c_str(), &dm, nullptr, CDS_TEST, nullptr);
    if (r != DISP_CHANGE_SUCCESSFUL) {
        if (err) *err = WinError("display mode not supported", r);
        return false;
    }
    r = ChangeDisplaySettingsExW(device.c_str(), &dm, nullptr, 0, nullptr);
    if (r != DISP_CHANGE_SUCCESSFUL) {
        if (err) *err = WinError("ChangeDisplaySettingsEx", r);
        return false;
    }
    return true;
}

bool SetPrimaryDisplay(const std::wstring& device, std::string* err) {
    if (err) err->clear();
    if (device.empty()) {
        if (err) *err = "empty display device";
        return false;
    }
    DEVMODEW dm{};
    if (!CurrentMode(device, dm)) {
        if (err) *err = WinError("EnumDisplaySettingsEx", static_cast<LONG>(GetLastError()));
        return false;
    }
    dm.dmFields = DM_POSITION;
    dm.dmPosition.x = 0;
    dm.dmPosition.y = 0;
    const LONG r =
        ChangeDisplaySettingsExW(device.c_str(), &dm, nullptr, CDS_SET_PRIMARY | CDS_UPDATEREGISTRY,
                                 nullptr);
    if (r != DISP_CHANGE_SUCCESSFUL) {
        if (err) *err = WinError("SetPrimaryDisplay", r);
        return false;
    }
    return true;
}

} // namespace xgsystem