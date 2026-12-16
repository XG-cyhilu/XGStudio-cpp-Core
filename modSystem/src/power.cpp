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
#include <powrprof.h>
#include <powersetting.h>

#include <objbase.h>

#include <string>
#include <vector>

namespace xgsystem {
namespace {

std::string WinError(const char* what, DWORD code) {
    return std::string(what) + " (" + std::to_string(static_cast<unsigned long>(code)) + ")";
}

std::wstring GuidToString(const GUID& g) {
    wchar_t buf[64] = {};
    const int n = StringFromGUID2(g, buf, static_cast<int>(sizeof(buf) / sizeof(buf[0])));
    return n > 0 ? std::wstring(buf, static_cast<size_t>(n - 1)) : std::wstring();
}

bool StringToGuid(const std::wstring& text, GUID& out) {
    if (text.empty()) return false;
    return SUCCEEDED(CLSIDFromString(text.c_str(), &out));
}

std::wstring ReadPlanName(const GUID& g) {
    DWORD size = 0;
    if (PowerReadFriendlyName(nullptr, &g, nullptr, nullptr, nullptr, &size) != ERROR_SUCCESS ||
        size == 0) {
        return std::wstring();
    }
    std::vector<BYTE> buf(size);
    if (PowerReadFriendlyName(nullptr, &g, nullptr, nullptr, buf.data(), &size) != ERROR_SUCCESS) {
        return std::wstring();
    }
    const auto* p = reinterpret_cast<const wchar_t*>(buf.data());
    size_t n = buf.size() / sizeof(wchar_t);
    while (n > 0 && (p[n - 1] == L'\0' || p[n - 1] == L' ')) --n;
    return std::wstring(p, n);
}

bool GetActivePlanGuid(GUID& out, DWORD* errCode = nullptr) {
    GUID* active = nullptr;
    const DWORD rc = PowerGetActiveScheme(nullptr, &active);
    if (rc != ERROR_SUCCESS || !active) {
        if (errCode) *errCode = rc;
        if (active) LocalFree(active);
        return false;
    }
    out = *active;
    LocalFree(active);
    return true;
}

bool AdjustShutdownPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }
    LUID luid{};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof tp, nullptr, nullptr) != FALSE &&
             GetLastError() == ERROR_SUCCESS;
    }
    CloseHandle(token);
    return ok;
}

} // namespace

bool ListPowerPlans(std::vector<PowerPlanInfo>& out, std::string* err) {
    out.clear();
    if (err) err->clear();

    GUID active{};
    const bool hasActive = GetActivePlanGuid(active);

    for (DWORD index = 0;; ++index) {
        GUID g{};
        DWORD size = sizeof g;
        const DWORD rc = PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, index,
                                        reinterpret_cast<UCHAR*>(&g), &size);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) {
            if (err) *err = WinError("enumerate power plans failed", rc);
            out.clear();
            return false;
        }
        PowerPlanInfo info;
        info.id = GuidToString(g);
        info.name = ReadPlanName(g);
        if (info.name.empty()) info.name = info.id;
        info.active = hasActive && IsEqualGUID(g, active);
        out.push_back(std::move(info));
    }
    return true;
}

bool GetActivePowerPlan(PowerPlanInfo& out, std::string* err) {
    out = PowerPlanInfo{};
    if (err) err->clear();
    GUID active{};
    DWORD rc = 0;
    if (!GetActivePlanGuid(active, &rc)) {
        if (err) *err = WinError("get active power plan failed", rc);
        return false;
    }
    out.id = GuidToString(active);
    out.name = ReadPlanName(active);
    if (out.name.empty()) out.name = out.id;
    out.active = true;
    return true;
}

bool SetActivePowerPlan(const std::wstring& id, std::string* err) {
    if (err) err->clear();
    GUID g{};
    if (!StringToGuid(id, g)) {
        if (err) *err = "invalid power plan guid";
        return false;
    }
    const DWORD rc = PowerSetActiveScheme(nullptr, &g);
    if (rc != ERROR_SUCCESS) {
        if (err) *err = WinError("set active power plan failed", rc);
        return false;
    }
    return true;
}

bool ExecutePowerAction(PowerAction action, std::string* err) {
    if (err) err->clear();
    switch (action) {
    case PowerAction::Lock: {
        if (!LockWorkStation()) {
            if (err) *err = WinError("lock workstation failed", GetLastError());
            return false;
        }
        return true;
    }
    case PowerAction::Sleep:
    case PowerAction::Hibernate: {
        const BOOLEAN hibernate = action == PowerAction::Hibernate ? TRUE : FALSE;
        if (!SetSuspendState(hibernate, FALSE, FALSE)) {
            if (err) *err = WinError("set suspend state failed", GetLastError());
            return false;
        }
        return true;
    }
    case PowerAction::LogOff:
    case PowerAction::Restart:
    case PowerAction::Shutdown: {
        if (!AdjustShutdownPrivilege()) {
            if (err) *err = WinError("enable shutdown privilege failed", GetLastError());
            return false;
        }
        UINT flags = EWX_FORCEIFHUNG;
        switch (action) {
        case PowerAction::LogOff:
            flags |= EWX_LOGOFF;
            break;
        case PowerAction::Restart:
            flags |= EWX_REBOOT;
            break;
        case PowerAction::Shutdown:
            flags |= EWX_POWEROFF;
            break;
        default:
            break;
        }
        if (!ExitWindowsEx(flags, 0)) {
            if (err) *err = WinError("exit windows failed", GetLastError());
            return false;
        }
        return true;
    }
    default:
        if (err) *err = "unknown power action";
        return false;
    }
}

bool SetKeepAwake(bool keepSystem, bool keepDisplay) {
    EXECUTION_STATE flags = ES_CONTINUOUS;
    if (keepSystem) flags |= ES_SYSTEM_REQUIRED;
    if (keepDisplay) flags |= ES_DISPLAY_REQUIRED;
    return SetThreadExecutionState(flags) != 0;
}

bool AllowSleep() { return SetThreadExecutionState(ES_CONTINUOUS) != 0; }

} // namespace xgsystem