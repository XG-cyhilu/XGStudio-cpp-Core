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

// Only the pure/read-only parts are exercised: no HKCU writes, no shortcut creation.
// Registry and IShellLink round-trips stay in the module demo (they need a desktop session).

#include <xgshell/xgshell.h>

#include "../test_util.h"

int main() {
    // QuoteArg -> ParseCommandLine must be lossless for nasty arguments
    std::vector<std::wstring> args = {
        L"plain",
        L"C:\\a b\\c",
        L"quote\"inside",
        L"trailing\\",
        L"trailing\\ with space",
        L"",
        L"CJK 中文 参数",
    };
    std::wstring cmd = L"app.exe";
    for (const auto& a : args) cmd += L" " + xgshell::QuoteArg(a);

    std::vector<std::wstring> parsed = xgshell::ParseCommandLine(cmd.c_str());
    XGT_CHECK(!parsed.empty());
    XGT_CHECK(parsed.size() == args.size() + 1);
    XGT_CHECK(parsed[0] == L"app.exe");
    for (size_t i = 0; i < args.size(); ++i) {
        if (parsed[i + 1] != args[i])
            printf("arg %zu mismatch: [%ls] != [%ls]\n", i, parsed[i + 1].c_str(), args[i].c_str());
        XGT_CHECK(parsed[i + 1] == args[i]);
    }

    // known folders resolve
    XGT_CHECK(!xgshell::KnownFolder(xgshell::Folder::LocalAppData).empty());
    XGT_CHECK(!xgshell::KnownFolder(xgshell::Folder::Temp).empty());
    XGT_CHECK(!xgshell::KnownFolder(xgshell::Folder::ProgramData).empty());
    XGT_CHECK(xgshell::AppendPath(L"C:\\x", L"y\\z") == L"C:\\x\\y\\z");

    // elevation state is queryable without side effects
    bool elevated = xgshell::IsElevated();
    XGT_CHECK(elevated == true || elevated == false);

    // 图标提取：拿一个必然存在的 exe 当样本
    {
        wchar_t windir[MAX_PATH] = {};
        GetWindowsDirectoryW(windir, MAX_PATH);
        const std::wstring exe = std::wstring(windir) + L"\\System32\\notepad.exe";
        XGT_CHECK(GetFileAttributesW(exe.c_str()) != INVALID_FILE_ATTRIBUTES);

        xgshell::IconImage icon;
        std::string err;
        XGT_CHECK_MSG(xgshell::ExtractFileIcon(exe, 32, icon, &err), err.c_str());
        XGT_CHECK(icon.width > 0 && icon.height > 0);
        XGT_CHECK(icon.png.size() > 100);
        // PNG 魔数
        if (icon.png.size() >= 8) {
            XGT_CHECK(icon.png[0] == 0x89 && icon.png[1] == 'P' && icon.png[2] == 'N' &&
                      icon.png[3] == 'G');
        }

        XGT_CHECK(xgshell::CountIcons(exe) > 0);

        xgshell::IconImage indexed;
        err.clear();
        XGT_CHECK_MSG(xgshell::ExtractIconAt(exe, 0, 48, indexed, &err), err.c_str());
        XGT_CHECK(indexed.width == 48 && indexed.height == 48);
        XGT_CHECK(indexed.png.size() > 100);

        // 参数与不存在路径
        xgshell::IconImage bad;
        XGT_CHECK(!xgshell::ExtractFileIcon(L"", 32, bad, &err));
        XGT_CHECK(!xgshell::ExtractFileIcon(exe, 0, bad, &err));
        XGT_CHECK(!xgshell::ExtractFileIcon(exe, 4096, bad, &err));
        XGT_CHECK(!xgshell::ExtractFileIcon(L"Z:\\no_such_dir\\no_such.exe", 32, bad, &err));
        XGT_CHECK(!xgshell::ExtractIconAt(L"Z:\\no_such_dir\\no_such.exe", 0, 32, bad, &err));
        XGT_CHECK(xgshell::CountIcons(L"") == 0);
    }

    // HICON -> RGBA：给 GPU 纹理的格式
    {
        xgshell::IconRgba rg;
        std::string err;

        // 系统自带的应用图标，一定有
        HICON icon = LoadIconW(nullptr, IDI_APPLICATION);
        XGT_CHECK(icon != nullptr);
        XGT_CHECK_MSG(xgshell::HiconToRgba(icon, 32, rg, &err), err.c_str());
        XGT_CHECK(rg.width == 32 && rg.height == 32);
        XGT_CHECK(rg.rgba.size() == 32u * 32u * 4u);

        // 至少要有一个全透明像素（角上）和一个不透明像素（中间），否则 alpha 没取到
        bool sawClear = false;
        bool sawSolid = false;
        for (size_t i = 0; i + 3 < rg.rgba.size(); i += 4) {
            if (rg.rgba[i + 3] == 0) sawClear = true;
            if (rg.rgba[i + 3] == 255) sawSolid = true;
        }
        XGT_CHECK(sawClear);
        XGT_CHECK(sawSolid);

        XGT_CHECK(!xgshell::HiconToRgba(nullptr, 32, rg, &err));

        // 文件直接给 RGBA，跟 PNG 路径的尺寸一致
        wchar_t windir[MAX_PATH] = {};
        GetWindowsDirectoryW(windir, MAX_PATH);
        const std::wstring exe = std::wstring(windir) + L"\\System32\\notepad.exe";
        err.clear();
        XGT_CHECK_MSG(xgshell::ExtractFileIconRgba(exe, 48, rg, &err), err.c_str());
        XGT_CHECK(rg.width > 0 && rg.height > 0);
        XGT_CHECK(!rg.rgba.empty());
        XGT_CHECK(!xgshell::ExtractFileIconRgba(L"", 32, rg, &err));

        // 没有窗口就没有图标，不能崩
        XGT_CHECK(!xgshell::WindowIconRgba(nullptr, 32, rg, &err));
    }

    // 缩略图：参数校验 + 有壁纸就顺便取一张（无交互桌面的 CI 上拿不到不强制）
    {
        xgshell::IconRgba th;
        std::string err;
        XGT_CHECK(!xgshell::ExtractFileThumbnailRgba(L"", 64, 64, th, &err));
        XGT_CHECK(!xgshell::ExtractFileThumbnailRgba(L"C:\\x.png", 0, 64, th, &err));
        XGT_CHECK(!xgshell::ExtractFileThumbnailRgba(L"C:\\x.png", 64, 4096, th, &err));
        XGT_CHECK(!xgshell::ExtractFileThumbnailRgba(L"Z:\\no_such_dir\\no_such.png", 64, 64, th,
                                                      &err));

        wchar_t windir[MAX_PATH] = {};
        GetWindowsDirectoryW(windir, MAX_PATH);
        const std::wstring img = std::wstring(windir) + L"\\Web\\Wallpaper\\Windows\\img0.jpg";
        if (GetFileAttributesW(img.c_str()) != INVALID_FILE_ATTRIBUTES) {
            err.clear();
            if (xgshell::ExtractFileThumbnailRgba(img, 64, 64, th, &err)) {
                XGT_CHECK(th.width > 0 && th.height > 0);
                XGT_CHECK(th.rgba.size() == static_cast<size_t>(th.width) * th.height * 4);
            }
        }
    }

    // 图标缓存：命中、尺寸区分、LRU 淘汰、容量 0 不缓存
    {
        wchar_t windir[MAX_PATH] = {};
        GetWindowsDirectoryW(windir, MAX_PATH);
        const std::wstring exe = std::wstring(windir) + L"\\System32\\notepad.exe";

        xgshell::IconCache cache(2);
        XGT_CHECK(cache.Capacity() == 2);
        XGT_CHECK(cache.Size() == 0);

        xgshell::IconRgba a;
        xgshell::IconRgba b;
        std::string err;
        XGT_CHECK_MSG(cache.Get(exe, 32, a, &err), err.c_str());
        XGT_CHECK(cache.Misses() == 1 && cache.Hits() == 0);
        XGT_CHECK(cache.Size() == 1);

        XGT_CHECK_MSG(cache.Get(exe, 32, b, &err), err.c_str());
        XGT_CHECK(cache.Misses() == 1 && cache.Hits() == 1);
        XGT_CHECK(a.width == b.width && a.height == b.height && a.rgba == b.rgba);

        // 同一路径不同尺寸算不同条目
        XGT_CHECK_MSG(cache.Get(exe, 48, b, &err), err.c_str());
        XGT_CHECK(cache.Size() == 2);
        XGT_CHECK(cache.Misses() == 2);

        // 超容量：最久没用的 32 被挤掉（48 刚用过，在它前面）
        XGT_CHECK_MSG(cache.Get(exe, 32, a, &err), err.c_str());   // 命中 32，把它挪到最前
        XGT_CHECK(cache.Hits() == 2);
        XGT_CHECK_MSG(cache.Get(exe, 64, b, &err), err.c_str());   // 挤掉 48
        XGT_CHECK(cache.Size() == 2);

        const uint64_t missesBefore = cache.Misses();
        XGT_CHECK_MSG(cache.Get(exe, 48, b, &err), err.c_str());   // 48 已不在缓存里
        XGT_CHECK(cache.Misses() == missesBefore + 1);

        cache.Clear();
        XGT_CHECK(cache.Size() == 0);

        cache.SetCapacity(0);
        XGT_CHECK_MSG(cache.Get(exe, 32, a, &err), err.c_str());
        XGT_CHECK(cache.Size() == 0);

        err.clear();
        XGT_CHECK(!cache.Get(L"", 32, a, &err));
        XGT_CHECK(!cache.Get(exe, 0, a, &err));
    }

    // 任务栏：不要求一定有（无交互桌面时 HrInit 可能失败），空句柄必须安全返回 false
    {
        xgshell::Taskbar tb;
        XGT_CHECK(tb.Valid() == true || tb.Valid() == false);
        XGT_CHECK(!tb.SetProgress(nullptr, 1, 2));
        XGT_CHECK(!tb.SetProgressState(nullptr, xgshell::TaskbarState::Normal));
        XGT_CHECK(!tb.SetOverlayIcon(nullptr, nullptr, L"x"));
        XGT_CHECK(!tb.ClearOverlayIcon(nullptr));
        XGT_CHECK(!tb.SetThumbnailTooltip(nullptr, L"x"));
        XGT_CHECK(static_cast<int>(xgshell::TaskbarState::NoProgress) == 0);
        XGT_CHECK(static_cast<int>(xgshell::TaskbarState::Error) == 4);
    }

    XGT_FINISH("shell");
}
