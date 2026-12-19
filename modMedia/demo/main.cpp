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

// XGMEDIA 示例：文本、二进制、反混淆、图片各来一小段。

#include <xgmedia/xgmedia.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

int wmain() {
    using namespace xgmedia;

    std::string wide = ToUtf8(ToWide("中文 🙂 XGMEDIA"));
    std::printf("utf8: %s\n", wide.c_str());

    std::vector<uint8_t> raw{0x00, 0x7F, 0xAB, 0xFF};
    std::printf("hex : %s\n", HexEncode(raw, true, ' ').c_str());

    std::printf("url : %s -> %s\n", UrlEncode("a b/中").c_str(),
                UrlDecode(UrlEncode("a b/中")).c_str());
    std::printf("html: %s\n", HtmlUnescape("&lt;b&gt;&#20013;").c_str());
    std::printf("esc : %s\n", CEscape("a\n\t\"\\").c_str());

    ByteWriter w;
    w.U16Le(0x0201);
    w.Varint(300);
    ByteReader r(w.data().data(), w.size());
    uint16_t a = 0;
    uint64_t v = 0;
    r.U16Le(a);
    r.Varint(v);
    std::printf("bin : %04X %llu\n", a, static_cast<unsigned long long>(v));
    std::printf("%s", HexDump(w.data().data(), w.size()).c_str());

    const std::string text = "The quick brown fox jumps over the lazy dog";
    std::vector<uint8_t> enc = XorBytes(text.data(), text.size(), "\x5A", 1);
    std::vector<uint8_t> dec;
    uint8_t key = 0;
    if (XorSingleByte(enc.data(), enc.size(), dec, key)) {
        std::printf("xor : key=0x%02X -> %s\n", key, std::string(dec.begin(), dec.end()).c_str());
    }

    // 4x3 渐变 -> PNG -> 探测 -> 解回
    Image img;
    img.width = 4;
    img.height = 3;
    img.rgba.resize(4 * 3 * 4);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 4; ++x) {
            size_t i = (static_cast<size_t>(y) * 4 + x) * 4;
            img.rgba[i + 0] = static_cast<uint8_t>(x * 60);
            img.rgba[i + 1] = static_cast<uint8_t>(y * 80);
            img.rgba[i + 2] = 0x40;
            img.rgba[i + 3] = 0xFF;
        }
    }
    std::vector<uint8_t> png;
    std::string err;
    if (!EncodePng(img, png, &err)) {
        std::printf("EncodePng 失败：%s\n", err.c_str());
        return 1;
    }
    MediaInfo info;
    ProbeMedia(png.data(), png.size(), info);
    std::printf("png : %s %dx%d %zu bytes\n", info.format.c_str(), info.width, info.height, png.size());

    Image back;
    if (!DecodeImage(png.data(), png.size(), back, 0, &err)) {
        std::printf("DecodeImage 失败：%s\n", err.c_str());
        return 1;
    }
    std::printf("back: %dx%d rgba[0]=%u,%u,%u,%u\n", back.width, back.height, back.rgba[0],
                back.rgba[1], back.rgba[2], back.rgba[3]);

    MediaSessionInfo now;
    if (GetCurrentMedia(now) && now.valid) {
        std::printf("media: %ls - %ls\n", now.title.c_str(), now.artist.c_str());
        Image cover;
        std::string coverErr;
        if (GetCurrentMediaThumbnail(cover, 128, &coverErr)) {
            std::printf("cover: %dx%d\n", cover.width, cover.height);
        } else {
            std::printf("cover unavailable: %s\n", coverErr.c_str());
        }
    } else {
        std::printf("media: no active session\n");
    }
    return 0;
}
