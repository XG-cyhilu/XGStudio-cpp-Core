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

#include "xgpatch/xgpatch.h"

#include "../test_util.h"

#include <cstring>
#include <fstream>
#include <random>
#include <vector>

namespace {

void WriteBytes(const std::wstring& path, const std::vector<uint8_t>& data) {
    std::ofstream f(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    if (!data.empty()) f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

std::vector<uint8_t> ReadBytes(const std::wstring& path) {
    std::ifstream f(std::filesystem::path(path), std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::vector<uint8_t> RandomBytes(size_t n, uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<uint8_t> v(n);
    for (auto& b : v) b = static_cast<uint8_t>(rng() >> 13);
    return v;
}

} // namespace

int main() {
    std::wstring dir = xgt::TempDir(L"patch");
    std::string err;

    std::vector<uint8_t> old = RandomBytes(2u << 20, 7);
    std::vector<uint8_t> ins = RandomBytes(8u << 10, 11);
    std::vector<uint8_t> rep = RandomBytes(16u << 10, 13);
    std::vector<uint8_t> tail = RandomBytes(32u << 10, 17);

    std::vector<uint8_t> neu;
    neu.insert(neu.end(), old.begin(), old.begin() + (300u << 10));
    neu.insert(neu.end(), ins.begin(), ins.end());
    neu.insert(neu.end(), old.begin() + (300u << 10), old.begin() + (900u << 10));
    // 删掉 [900KB, 904KB)
    neu.insert(neu.end(), old.begin() + (904u << 10), old.begin() + (1500u << 10));
    neu.insert(neu.end(), rep.begin(), rep.end());
    neu.insert(neu.end(), old.begin() + (1516u << 10), old.end());
    neu.insert(neu.end(), tail.begin(), tail.end());

    std::wstring oldPath = dir + L"\\old.bin";
    std::wstring newPath = dir + L"\\new.bin";
    std::wstring patchPath = dir + L"\\delta.xgp";
    std::wstring outPath = dir + L"\\out.bin";
    WriteBytes(oldPath, old);
    WriteBytes(newPath, neu);

    xgpatch::Stats mk;
    XGT_CHECK_MSG(xgpatch::Make(oldPath, newPath, patchPath, xgpatch::MakeOptions{}, &mk, nullptr, &err),
                  err.c_str());
    XGT_CHECK(mk.oldBytes == old.size());
    XGT_CHECK(mk.newBytes == neu.size());
    XGT_CHECK(mk.copyOps > 0);
    XGT_CHECK(mk.literalOps > 0);
    XGT_CHECK(mk.patchBytes < neu.size() / 2);
    XGT_CHECK(mk.patchBytes == ReadBytes(patchPath).size());

    xgpatch::Info info;
    XGT_CHECK_MSG(xgpatch::Inspect(patchPath, info, &err), err.c_str());
    XGT_CHECK(info.oldSize == old.size());
    XGT_CHECK(info.newSize == neu.size());
    XGT_CHECK(info.avgBlock >= 1024);

    xgpatch::Stats ap;
    XGT_CHECK_MSG(xgpatch::Apply(oldPath, patchPath, outPath, xgpatch::ApplyOptions{}, &ap, nullptr, &err),
                  err.c_str());
    XGT_CHECK(ap.copiedBytes + ap.literalBytes == neu.size());
    XGT_CHECK(ReadBytes(outPath) == neu);

    // 同路径应用：先拷一份 old 到 work，再原地打补丁
    std::wstring work = dir + L"\\work.bin";
    WriteBytes(work, old);
    XGT_CHECK_MSG(xgpatch::Apply(work, patchPath, work, xgpatch::ApplyOptions{}, nullptr, nullptr, &err), err.c_str());
    XGT_CHECK(ReadBytes(work) == neu);

    // 大小不同的旧文件
    std::wstring badOld = dir + L"\\bad_old.bin";
    std::vector<uint8_t> bad = old;
    bad.push_back(0);
    WriteBytes(badOld, bad);
    XGT_CHECK(!xgpatch::Apply(badOld, patchPath, outPath, xgpatch::ApplyOptions{}, nullptr, nullptr, &err));

    // 同大小但内容不对：整文件 CRC 必须拦下
    std::wstring wrongOld = dir + L"\\wrong_old.bin";
    std::vector<uint8_t> wrong = old;
    wrong[old.size() / 2] ^= 0xFF;
    WriteBytes(wrongOld, wrong);
    XGT_CHECK(!xgpatch::Apply(wrongOld, patchPath, outPath, xgpatch::ApplyOptions{}, nullptr, nullptr, &err));

    // 坏补丁（头 CRC）
    std::vector<uint8_t> corrupt = ReadBytes(patchPath);
    corrupt[32] ^= 0x01;
    std::wstring corruptPath = dir + L"\\corrupt.xgp";
    WriteBytes(corruptPath, corrupt);
    XGT_CHECK(!xgpatch::Apply(oldPath, corruptPath, outPath, xgpatch::ApplyOptions{}, nullptr, nullptr, &err));

    // 截断补丁（少了 END）
    std::vector<uint8_t> cut = ReadBytes(patchPath);
    cut.pop_back();
    std::wstring cutPath = dir + L"\\cut.xgp";
    WriteBytes(cutPath, cut);
    XGT_CHECK(!xgpatch::Apply(oldPath, cutPath, outPath, xgpatch::ApplyOptions{}, nullptr, nullptr, &err));

    // 完全相同的文件：补丁应该只有头 + END
    std::wstring samePath = dir + L"\\same.bin";
    WriteBytes(samePath, old);
    std::wstring samePatch = dir + L"\\same.xgp";
    XGT_CHECK_MSG(xgpatch::Make(oldPath, samePath, samePatch, xgpatch::MakeOptions{}, nullptr, nullptr, &err),
                  err.c_str());
    XGT_CHECK(ReadBytes(samePatch).size() < 4096);
    XGT_CHECK_MSG(xgpatch::Apply(oldPath, samePatch, outPath, xgpatch::ApplyOptions{}, nullptr, nullptr, &err),
                  err.c_str());
    XGT_CHECK(ReadBytes(outPath) == old);

    // 空文件
    std::wstring e1 = dir + L"\\e1.bin";
    std::wstring e2 = dir + L"\\e2.bin";
    std::wstring ep = dir + L"\\e.xgp";
    std::wstring eo = dir + L"\\eo.bin";
    WriteBytes(e1, {});
    WriteBytes(e2, {});
    XGT_CHECK_MSG(xgpatch::Make(e1, e2, ep, xgpatch::MakeOptions{}, nullptr, nullptr, &err), err.c_str());
    XGT_CHECK_MSG(xgpatch::Apply(e1, ep, eo, xgpatch::ApplyOptions{}, nullptr, nullptr, &err), err.c_str());
    XGT_CHECK(ReadBytes(eo).empty());

    // 进度计数
    xgpatch::Progress prog;
    XGT_CHECK_MSG(xgpatch::Apply(oldPath, patchPath, outPath, xgpatch::ApplyOptions{}, nullptr, &prog, &err),
                  err.c_str());
    XGT_CHECK(prog.bytesTotal.load() == neu.size());
    XGT_CHECK(prog.bytesDone.load() == neu.size());

    xgt::DropDir(dir);
    XGT_FINISH("patch");
}
