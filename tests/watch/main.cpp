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

#include "xgwatch/xgwatch.h"

#include "../test_util.h"

#include <functional>
#include <fstream>

namespace {

std::wstring Lower(std::wstring s) {
    for (auto& c : s) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + 32);
    }
    return s;
}

bool EndsWith(const std::wstring& s, const std::wstring& tail) {
    std::wstring a = Lower(s), b = Lower(tail);
    return a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0;
}

void Touch(const std::wstring& path, const char* text) {
    std::ofstream f(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    f << text;
}

// 等到第一条满足 predicate 的事件；期间把不相关事件丢掉。
bool WaitFor(xgwatch::Watcher& w, const std::function<bool(const xgwatch::Event&)>& pred, int timeoutMs = 5000,
             xgwatch::Event* got = nullptr) {
    DWORD start = GetTickCount();
    while (GetTickCount() - start < static_cast<DWORD>(timeoutMs)) {
        xgwatch::Event ev;
        if (!w.Poll(ev, 50)) continue;
        if (pred(ev)) {
            if (got) *got = ev;
            return true;
        }
    }
    return false;
}

} // namespace

int main() {
    using xgwatch::Action;

    // 过滤规则本身
    XGT_CHECK(xgwatch::MatchFilter(L"", L"a.txt"));
    XGT_CHECK(xgwatch::MatchFilter(L"*.json", L"sub\\a.json"));
    XGT_CHECK(!xgwatch::MatchFilter(L"*.json", L"sub\\a.txt"));
    XGT_CHECK(xgwatch::MatchFilter(L"*.JSON", L"a.json"));
    XGT_CHECK(xgwatch::MatchFilter(L"sub\\logs", L"sub\\logs\\x.log"));
    XGT_CHECK(xgwatch::MatchFilter(L"sub/logs/", L"sub\\logs\\x.log"));
    XGT_CHECK(!xgwatch::MatchFilter(L"sub\\logs", L"sub\\logs2\\x.log"));
    XGT_CHECK(xgwatch::MatchFilter(L"sub", L"sub\\x.log"));

    std::wstring dir = xgt::TempDir(L"watch");
    xgwatch::Watcher w;
    std::string err;
    XGT_CHECK_MSG(w.Start(dir, xgwatch::Options{}, &err), err.c_str());
    XGT_CHECK(w.Running());
    XGT_CHECK(Lower(w.Dir()) == Lower(dir));

    std::wstring a = dir + L"\\a.txt";
    Touch(a, "one");
    XGT_CHECK(WaitFor(w, [&](const xgwatch::Event& e) {
        return e.action == Action::Added && EndsWith(e.path, L"a.txt");
    }));

    {
        std::ofstream f(std::filesystem::path(a), std::ios::binary | std::ios::app);
        f << "two";
    }
    XGT_CHECK(WaitFor(w, [&](const xgwatch::Event& e) {
        return e.action == Action::Modified && EndsWith(e.path, L"a.txt");
    }));

    std::wstring b = dir + L"\\b.txt";
    XGT_CHECK(MoveFileExW(a.c_str(), b.c_str(), MOVEFILE_REPLACE_EXISTING) != 0);
    XGT_CHECK(WaitFor(w, [&](const xgwatch::Event& e) {
        return e.action == Action::Renamed && EndsWith(e.path, L"b.txt") && EndsWith(e.oldPath, L"a.txt");
    }));

    std::wstring sub = dir + L"\\sub";
    XGT_CHECK(CreateDirectoryW(sub.c_str(), nullptr) != 0);
    std::wstring c = sub + L"\\c.txt";
    Touch(c, "deep");
    XGT_CHECK(WaitFor(w, [&](const xgwatch::Event& e) {
        return e.action == Action::Added && EndsWith(e.path, L"sub\\c.txt");
    }));

    XGT_CHECK(DeleteFileW(b.c_str()) != 0);
    XGT_CHECK(WaitFor(w, [&](const xgwatch::Event& e) {
        return e.action == Action::Removed && EndsWith(e.path, L"b.txt");
    }));

    w.Stop();
    XGT_CHECK(!w.Running());

    // 过滤：Start 之后 txt 不应出现，json 应出现
    xgwatch::Options fopt;
    fopt.filter = L"*.json";
    XGT_CHECK_MSG(w.Start(dir, fopt, &err), err.c_str());

    std::wstring d = dir + L"\\d.txt";
    Touch(d, "noise");
    xgwatch::Event ev;
    bool leaked = false;
    DWORD start = GetTickCount();
    while (GetTickCount() - start < 600) {
        if (w.Poll(ev, 50) && EndsWith(ev.path, L"d.txt")) leaked = true;
    }
    XGT_CHECK(!leaked);

    std::wstring e = dir + L"\\e.json";
    Touch(e, "{}");
    XGT_CHECK(WaitFor(w, [&](const xgwatch::Event& x) {
        return x.action == Action::Added && EndsWith(x.path, L"e.json");
    }, 5000, &ev));
    XGT_CHECK(ev.isDir == false);

    w.Stop();
    xgt::DropDir(dir);
    XGT_FINISH("watch");
}
