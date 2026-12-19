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

#include "xgmedia/xgmedia.h"

#include "../test_util.h"

#include <cmath>
#include <cstring>
#include <fstream>

namespace {

using Bytes = std::vector<uint8_t>;

void Put16Le(Bytes& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
}

void Put16Be(Bytes& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v));
}

void Put32Be(Bytes& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v >> 24));
    b.push_back(static_cast<uint8_t>(v >> 16));
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v));
}

void Put32Le(Bytes& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v >> 16));
    b.push_back(static_cast<uint8_t>(v >> 24));
}

void PutTag(Bytes& b, const char* tag) { b.insert(b.end(), tag, tag + 4); }

void Box(Bytes& out, const char* type, const Bytes& body) {
    Put32Be(out, static_cast<uint32_t>(8 + body.size()));
    PutTag(out, type);
    out.insert(out.end(), body.begin(), body.end());
}

Bytes MakeMp4() {
    Bytes mvhd(100, 0);
    mvhd[0] = 0;                       // version 0
    mvhd[14] = 0x03;
    mvhd[15] = 0xE8;                   // timescale 1000 @12
    mvhd[18] = 0x09;
    mvhd[19] = 0xC4;                   // duration 2500 @16

    Bytes tkhd(84, 0);
    tkhd[76] = 0x07;
    tkhd[77] = 0x80;                   // width 1920.0 @76
    tkhd[80] = 0x04;
    tkhd[81] = 0x38;                   // height 1080.0 @80

    Bytes stsd(24, 0);
    stsd[7] = 1;                       // entry count @4
    stsd[11] = 16;                     // entry size @8
    stsd[12] = 'a'; stsd[13] = 'v'; stsd[14] = 'c'; stsd[15] = '1';

    Bytes stbl, minf, mdia, trak, moov;
    Box(stbl, "stsd", stsd);
    Box(minf, "stbl", stbl);
    Box(mdia, "minf", minf);
    Box(trak, "tkhd", tkhd);
    trak.insert(trak.end(), mdia.begin(), mdia.end());
    Box(moov, "mvhd", mvhd);
    Bytes trakBox;
    Box(trakBox, "trak", trak);
    moov.insert(moov.end(), trakBox.begin(), trakBox.end());

    Bytes out;
    Bytes ftyp{'i', 's', 'o', 'm', 0, 0, 0, 0, 'i', 's', 'o', 'm', 'm', 'p', '4', '2'};
    Box(out, "ftyp", ftyp);
    Box(out, "moov", moov);
    return out;
}

void EbmlId(Bytes& b, uint32_t id) {
    if (id > 0xFFFFFF) {
        b.push_back(static_cast<uint8_t>(id >> 24));
        b.push_back(static_cast<uint8_t>(id >> 16));
        b.push_back(static_cast<uint8_t>(id >> 8));
        b.push_back(static_cast<uint8_t>(id));
    } else if (id > 0xFFFF) {
        b.push_back(static_cast<uint8_t>(id >> 16));
        b.push_back(static_cast<uint8_t>(id >> 8));
        b.push_back(static_cast<uint8_t>(id));
    } else if (id > 0xFF) {
        b.push_back(static_cast<uint8_t>(id >> 8));
        b.push_back(static_cast<uint8_t>(id));
    } else {
        b.push_back(static_cast<uint8_t>(id));
    }
}

void EbmlSize(Bytes& b, uint64_t size) {
    int len = 1;
    while (len < 8 && size >= (1ull << (7 * len))) ++len;
    for (int i = len - 1; i >= 0; --i) {
        uint8_t x = static_cast<uint8_t>((size >> (8 * i)) & 0xFF);
        if (i == len - 1) x |= static_cast<uint8_t>(0x80 >> (len - 1));
        b.push_back(x);
    }
}

void Ebml(Bytes& out, uint32_t id, const Bytes& body) {
    EbmlId(out, id);
    EbmlSize(out, body.size());
    out.insert(out.end(), body.begin(), body.end());
}

void EbmlUint(Bytes& out, uint32_t id, uint64_t v) {
    Bytes body;
    for (int i = 7; i >= 0; --i) {
        uint8_t x = static_cast<uint8_t>((v >> (8 * i)) & 0xFF);
        if (body.empty() && x == 0 && i > 0) continue;
        body.push_back(x);
    }
    Ebml(out, id, body);
}

Bytes MakeMkv() {
    Bytes video;
    EbmlUint(video, 0xB0, 1280);
    EbmlUint(video, 0xBA, 720);
    Bytes entry;
    EbmlUint(entry, 0x83, 1);
    Ebml(entry, 0x86, Bytes{'V', '_', 'V', 'P', '9'});
    Ebml(entry, 0xE0, video);
    Bytes tracks, info, seg;
    Ebml(tracks, 0xAE, entry);
    EbmlUint(info, 0x2AD7B1, 1000000);
    Bytes dur;
    double seconds = 3500.0;
    uint64_t bits = 0;
    std::memcpy(&bits, &seconds, 8);
    for (int i = 7; i >= 0; --i) dur.push_back(static_cast<uint8_t>((bits >> (8 * i)) & 0xFF));
    Ebml(info, 0x4489, dur);          // 3500.0
    Ebml(seg, 0x1549A966, info);
    Ebml(seg, 0x1654AE6B, tracks);

    Bytes out;
    Bytes header;
    Ebml(header, 0x4282, Bytes{'m', 'a', 't', 'r', 'o', 's', 'k', 'a'});
    Ebml(out, 0x1A45DFA3, header);
    Ebml(out, 0x18538067, seg);
    return out;
}

Bytes MakeAvi() {
    Bytes avih(56, 0);
    auto set32 = [](Bytes& b, size_t off, uint32_t v) {
        b[off] = static_cast<uint8_t>(v);
        b[off + 1] = static_cast<uint8_t>(v >> 8);
        b[off + 2] = static_cast<uint8_t>(v >> 16);
        b[off + 3] = static_cast<uint8_t>(v >> 24);
    };
    set32(avih, 0, 40000);    // 每帧微秒
    set32(avih, 16, 25);      // 帧数
    set32(avih, 32, 640);
    set32(avih, 36, 480);

    Bytes strh(56, 0);
    strh[0] = 'v'; strh[1] = 'i'; strh[2] = 'd'; strh[3] = 's';
    strh[4] = 'H'; strh[5] = '2'; strh[6] = '6'; strh[7] = '4';

    Bytes hdrl;
    PutTag(hdrl, "avih");
    Put32Le(hdrl, static_cast<uint32_t>(avih.size()));
    hdrl.insert(hdrl.end(), avih.begin(), avih.end());
    PutTag(hdrl, "strh");
    Put32Le(hdrl, static_cast<uint32_t>(strh.size()));
    hdrl.insert(hdrl.end(), strh.begin(), strh.end());

    Bytes list;
    PutTag(list, "hdrl");
    list.insert(list.end(), hdrl.begin(), hdrl.end());

    Bytes body;
    PutTag(body, "AVI ");
    PutTag(body, "LIST");
    Put32Le(body, static_cast<uint32_t>(list.size()));
    body.insert(body.end(), list.begin(), list.end());

    Bytes out;
    PutTag(out, "RIFF");
    Put32Le(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

Bytes MakeWav() {
    Bytes fmt;
    Put16Le(fmt, 1);          // PCM
    Put16Le(fmt, 2);          // 2 声道
    Put32Le(fmt, 44100);
    Put32Le(fmt, 176400);     // byteRate
    Put16Le(fmt, 4);
    Put16Le(fmt, 16);

    Bytes body;
    PutTag(body, "WAVE");
    PutTag(body, "fmt ");
    Put32Le(body, static_cast<uint32_t>(fmt.size()));
    body.insert(body.end(), fmt.begin(), fmt.end());
    PutTag(body, "data");
    Put32Le(body, 176400);
    body.insert(body.end(), 176400, 0);

    Bytes out;
    PutTag(out, "RIFF");
    Put32Le(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

Bytes MakeFlac() {
    Bytes out{'f', 'L', 'a', 'C'};
    Bytes info(34, 0);
    uint64_t x = (44100ull << 44) | (1ull << 41) | (15ull << 36) | 44100ull;
    for (int i = 0; i < 8; ++i) info[10 + i] = static_cast<uint8_t>((x >> (8 * (7 - i))) & 0xFF);
    out.push_back(0);         // STREAMINFO，非最后一块
    out.push_back(0);
    out.push_back(0);
    out.push_back(34);
    out.insert(out.end(), info.begin(), info.end());
    return out;
}

Bytes MakeOgg() {
    Bytes out;
    out.insert(out.end(), {'O', 'g', 'g', 'S', 0, 2});
    for (int i = 0; i < 8; ++i) out.push_back(0);   // granule
    for (int i = 0; i < 4; ++i) out.push_back(0);   // serial
    for (int i = 0; i < 4; ++i) out.push_back(0);   // seq
    for (int i = 0; i < 4; ++i) out.push_back(0);   // crc
    out.push_back(1);                                // 1 个 segment
    out.push_back(30);
    Bytes pkt;
    pkt.insert(pkt.end(), {1, 'v', 'o', 'r', 'b', 'i', 's'});
    Put32Le(pkt, 0);
    pkt.push_back(2);                                // channels
    Put32Le(pkt, 44100);
    out.insert(out.end(), pkt.begin(), pkt.end());
    return out;
}

Bytes MakeJpeg() {
    Bytes out{0xFF, 0xD8};
    out.insert(out.end(), {0xFF, 0xE0, 0x00, 0x10});
    out.insert(out.end(), {'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0});
    out.insert(out.end(), {0xFF, 0xC0, 0x00, 0x11, 0x08});
    Put16Be(out, 480);
    Put16Be(out, 640);
    out.push_back(3);
    out.insert(out.end(), 9, 0);
    return out;
}

Bytes MakeWebp() {
    Bytes chunk{0x10, 0, 0, 0};
    chunk.push_back(0x2B);                        // 300 - 1（24 位 LE）
    chunk.push_back(0x01);
    chunk.push_back(0x00);
    chunk.push_back(0xC7);                        // 200 - 1
    chunk.push_back(0x00);
    chunk.push_back(0x00);

    Bytes body{'W', 'E', 'B', 'P', 'V', 'P', '8', 'X'};
    Put32Le(body, static_cast<uint32_t>(chunk.size()));
    body.insert(body.end(), chunk.begin(), chunk.end());

    Bytes out;
    PutTag(out, "RIFF");
    Put32Le(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

Bytes MakeTiff() {
    Bytes out{'I', 'I', 0x2A, 0x00};
    Put32Le(out, 8);
    Put16Le(out, 2);
    Put16Le(out, 0x0100);
    Put16Le(out, 3);
    Put32Le(out, 1);
    Put16Le(out, 640);
    Put16Le(out, 0);
    Put16Le(out, 0x0101);
    Put16Le(out, 3);
    Put32Le(out, 1);
    Put16Le(out, 480);
    Put16Le(out, 0);
    Put32Le(out, 0);
    return out;
}

} // namespace

int main() {
    // ---------- 文本 ----------
    {
        const std::string s = "中文 🙂 mixed";
        XGT_CHECK(xgmedia::ToUtf8(xgmedia::ToWide(s)) == s);
        XGT_CHECK(xgmedia::IsValidUtf8(s));
        XGT_CHECK(!xgmedia::IsValidUtf8(std::string("\xFF", 1)));
        XGT_CHECK(!xgmedia::IsValidUtf8(std::string("\xC0\xAF", 2)));   // overlong
        XGT_CHECK(xgmedia::IsValidUtf8(std::string("\xE4\xB8\xAD", 3)));

        std::string bad = "a";
        bad.push_back(static_cast<char>(0xFF));
        bad += "b";
        std::string fixed = xgmedia::SanitizeUtf8(bad);
        XGT_CHECK(fixed.size() == 1 + 3 + 1);
        XGT_CHECK(fixed.find("\xEF\xBF\xBD") != std::string::npos);
    }

    {
        Bytes data{0x00, 0x7F, 0xAB, 0xFF};
        XGT_CHECK(xgmedia::HexEncode(data, false) == "007fabff");
        XGT_CHECK(xgmedia::HexEncode(data, true, ' ') == "00 7F AB FF");

        Bytes back;
        XGT_CHECK(xgmedia::HexDecode("0x00 7f:AB-ff", back));
        XGT_CHECK(back == data);
        XGT_CHECK(!xgmedia::HexDecode("ABC", back));
        XGT_CHECK(!xgmedia::HexDecode("zz", back));
    }

    {
        struct {
            const char* plain;
            const char* b32;
        } kVec[] = {{"", ""},        {"f", "MY======"},       {"fo", "MZXQ===="},
                    {"foo", "MZXW6==="}, {"foob", "MZXW6YQ="},  {"fooba", "MZXW6YTB"},
                    {"foobar", "MZXW6YTBOI======"}};
        for (const auto& v : kVec) {
            std::string got = xgmedia::Base32Encode(v.plain, std::strlen(v.plain));
            XGT_CHECK(got == v.b32);
            Bytes out;
            XGT_CHECK(xgmedia::Base32Decode(got, out));
            XGT_CHECK(std::string(out.begin(), out.end()) == v.plain);
        }
    }

    {
        XGT_CHECK(xgmedia::UrlEncode("a b/中") == "a%20b%2F%E4%B8%AD");
        XGT_CHECK(xgmedia::UrlDecode("a%20b%2F%E4%B8%AD") == "a b/中");
        XGT_CHECK(xgmedia::UrlEncode("a b", true) == "a+b");
        XGT_CHECK(xgmedia::UrlDecode("a+b") == "a b");

        std::string esc = xgmedia::HtmlEscape("<a href=\"x\">&'");
        XGT_CHECK(esc == "&lt;a href=&quot;x&quot;&gt;&amp;&#39;");
        XGT_CHECK(xgmedia::HtmlUnescape(esc) == "<a href=\"x\">&'");
        XGT_CHECK(xgmedia::HtmlUnescape("&#20013;&#x6587;") == "中文");

        const std::string raw = "a\n\t\"\\";
        XGT_CHECK(xgmedia::CUnescape(xgmedia::CEscape(raw)) == raw);
        XGT_CHECK(xgmedia::CUnescape("\\x41\\u4E2D\\101") == "A中A");
    }

    // ---------- 二进制 ----------
    {
        Bytes raw{0x01, 0x02, 0x03, 0x04};
        xgmedia::ByteReader r(raw.data(), raw.size());
        uint16_t a = 0, b = 0;
        uint32_t c = 0;
        XGT_CHECK(r.U16Le(a) && a == 0x0201);
        r.Seek(0);
        XGT_CHECK(r.U16Be(b) && b == 0x0102);
        r.Seek(0);
        XGT_CHECK(r.U32Le(c) && c == 0x04030201);
        uint8_t tmp8 = 0;
        XGT_CHECK(!r.U8(tmp8));

        Bytes vb{0xAC, 0x02};
        xgmedia::ByteReader vread(vb.data(), vb.size());
        uint64_t vi = 0;
        XGT_CHECK(vread.Varint(vi) && vi == 300);

        xgmedia::ByteWriter w;
        w.U16Le(0x0201);
        w.U32Be(0x04030201);
        w.Varint(300);
        XGT_CHECK(w.size() == 2 + 4 + 2);
        XGT_CHECK(w.data()[0] == 0x01 && w.data()[1] == 0x02);
        XGT_CHECK(w.data()[2] == 0x04 && w.data()[3] == 0x03);
        XGT_CHECK(w.data()[6] == 0xAC && w.data()[7] == 0x02);

        uint8_t bitByte = 0xB2;
        xgmedia::BitReader bits(&bitByte, 1);
        uint32_t nibble = 0;
        XGT_CHECK(bits.Bits(4, nibble) && nibble == 0xB);
        XGT_CHECK(bits.Bits(4, nibble) && nibble == 0x2);
        XGT_CHECK(bits.BitsLeft() == 0);

        Bytes dumpData{0x41, 0x42, 0x00, 0x7F};
        std::string dump = xgmedia::HexDump(dumpData.data(), dumpData.size());
        XGT_CHECK(dump.find("00000000") != std::string::npos);
        XGT_CHECK(dump.find("AB.") != std::string::npos);
    }

    // ---------- 反混淆 ----------
    {
        const std::string plain = "The quick brown fox jumps over the lazy dog";
        Bytes enc = xgmedia::XorBytes(plain.data(), plain.size(), "\x5A", 1);
        XGT_CHECK(std::string(enc.begin(), enc.end()) != plain);

        Bytes dec;
        uint8_t key = 0;
        XGT_CHECK(xgmedia::XorSingleByte(enc.data(), enc.size(), dec, key));
        XGT_CHECK(key == 0x5A);
        XGT_CHECK(std::string(dec.begin(), dec.end()) == plain);

        // RC4 标准向量
        const std::string k = "Key", p = "Plaintext";
        Bytes ct = xgmedia::Rc4(k.data(), k.size(), p.data(), p.size());
        const uint8_t expect[] = {0xBB, 0xF3, 0x16, 0xE8, 0xD9, 0x40, 0xAF, 0x0A, 0xD3};
        XGT_CHECK(ct.size() == sizeof expect);
        XGT_CHECK(std::memcmp(ct.data(), expect, sizeof expect) == 0);
        Bytes rt = xgmedia::Rc4(k.data(), k.size(), ct.data(), ct.size());
        XGT_CHECK(std::string(rt.begin(), rt.end()) == p);

        XGT_CHECK(xgmedia::TextScore(plain.data(), plain.size()) > 0.95);
        XGT_CHECK(xgmedia::LooksLikeText(plain.data(), plain.size()));
        Bytes noise{0x00, 0x01, 0x02, 0x03, 0x1B, 0x7F, 0x80, 0xFF};
        XGT_CHECK(!xgmedia::LooksLikeText(noise.data(), noise.size()));
    }

    // ---------- 媒体头 ----------
    {
        Bytes gif{'G', 'I', 'F', '8', '9', 'a'};
        Put16Le(gif, 16);
        Put16Le(gif, 9);
        gif.insert(gif.end(), {0, 0, 0});
        xgmedia::MediaInfo info;
        XGT_CHECK(xgmedia::ProbeMedia(gif.data(), gif.size(), info));
        XGT_CHECK(info.kind == xgmedia::MediaKind::Image);
        XGT_CHECK(info.format == "gif" && info.width == 16 && info.height == 9);

        Bytes bmp{'B', 'M'};
        Put32Le(bmp, 54 + 8 * 6 * 4);
        Put32Le(bmp, 0);
        Put32Le(bmp, 54);
        Put32Le(bmp, 40);
        Put32Le(bmp, 8);
        Put32Le(bmp, static_cast<uint32_t>(-6));
        Put16Le(bmp, 1);
        Put16Le(bmp, 32);
        bmp.insert(bmp.end(), 24, 0);   // 补足到 54 字节头
        XGT_CHECK(xgmedia::ProbeMedia(bmp.data(), bmp.size(), info));
        XGT_CHECK(info.format == "bmp" && info.width == 8 && info.height == 6 && info.hasAlpha);

        Bytes jpg = MakeJpeg();
        XGT_CHECK(xgmedia::ProbeMedia(jpg.data(), jpg.size(), info));
        XGT_CHECK(info.format == "jpeg" && info.width == 640 && info.height == 480);

        Bytes webp = MakeWebp();
        XGT_CHECK(xgmedia::ProbeMedia(webp.data(), webp.size(), info));
        XGT_CHECK(info.format == "webp" && info.width == 300 && info.height == 200);
        XGT_CHECK(info.hasAlpha);

        Bytes tif = MakeTiff();
        XGT_CHECK(xgmedia::ProbeMedia(tif.data(), tif.size(), info));
        XGT_CHECK(info.format == "tiff" && info.width == 640 && info.height == 480);

        Bytes ico{0, 0, 1, 0, 1, 0, 32, 24, 0, 0, 1, 0, 32, 0};
        XGT_CHECK(xgmedia::ProbeMedia(ico.data(), ico.size(), info));
        XGT_CHECK(info.format == "ico" && info.width == 32 && info.height == 24);
    }

    {
        Bytes mp4 = MakeMp4();
        xgmedia::MediaInfo info;
        XGT_CHECK(xgmedia::ProbeMedia(mp4.data(), mp4.size(), info));
        XGT_CHECK(info.format == "mp4");
        XGT_CHECK(info.width == 1920 && info.height == 1080);
        XGT_CHECK(std::fabs(info.durationMs - 2500.0) < 1.0);
        XGT_CHECK(info.codec == "avc1");

        Bytes mkv = MakeMkv();
        XGT_CHECK(xgmedia::ProbeMedia(mkv.data(), mkv.size(), info));
        XGT_CHECK(info.format == "mkv" && info.kind == xgmedia::MediaKind::Video);
        XGT_CHECK(info.width == 1280 && info.height == 720);
        XGT_CHECK(std::fabs(info.durationMs - 3500.0) < 1.0);
        XGT_CHECK(info.codec == "V_VP9");

        Bytes avi = MakeAvi();
        XGT_CHECK(xgmedia::ProbeMedia(avi.data(), avi.size(), info));
        XGT_CHECK(info.format == "avi" && info.width == 640 && info.height == 480);
        XGT_CHECK(std::fabs(info.durationMs - 1000.0) < 1.0);

        Bytes wav = MakeWav();
        XGT_CHECK(xgmedia::ProbeMedia(wav.data(), wav.size(), info));
        XGT_CHECK(info.format == "wav" && info.kind == xgmedia::MediaKind::Audio);
        XGT_CHECK(info.sampleRate == 44100 && info.channels == 2);
        XGT_CHECK(std::fabs(info.durationMs - 1000.0) < 1.0);

        Bytes flac = MakeFlac();
        XGT_CHECK(xgmedia::ProbeMedia(flac.data(), flac.size(), info));
        XGT_CHECK(info.format == "flac" && info.sampleRate == 44100);
        XGT_CHECK(info.channels == 2 && info.bitDepth == 16);
        XGT_CHECK(std::fabs(info.durationMs - 1000.0) < 1.0);

        Bytes ogg = MakeOgg();
        XGT_CHECK(xgmedia::ProbeMedia(ogg.data(), ogg.size(), info));
        XGT_CHECK(info.format == "ogg" && info.codec == "vorbis");
        XGT_CHECK(info.sampleRate == 44100 && info.channels == 2);

        Bytes mp3{'I', 'D', '3', 3, 0, 0, 0, 0, 0, 0, 0xFF, 0xFB, 0x90, 0x64, 0, 0, 0, 0};
        XGT_CHECK(xgmedia::ProbeMedia(mp3.data(), mp3.size(), info));
        XGT_CHECK(info.format == "mp3" && info.sampleRate == 44100 && info.channels == 2);

        Bytes flv{'F', 'L', 'V', 1, 5, 0, 0, 0, 9};
        XGT_CHECK(xgmedia::ProbeMedia(flv.data(), flv.size(), info));
        XGT_CHECK(info.format == "flv" && info.kind == xgmedia::MediaKind::Video);

        XGT_CHECK(!xgmedia::ProbeMedia("hello", 5, info));
        XGT_CHECK(info.kind == xgmedia::MediaKind::Unknown);
    }

    // ---------- WIC 图片解码 / 编码 ----------
    {
        xgmedia::Image img;
        img.width = 8;
        img.height = 6;
        img.rgba.resize(8 * 6 * 4);
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 8; ++x) {
                size_t i = (static_cast<size_t>(y) * 8 + x) * 4;
                img.rgba[i + 0] = static_cast<uint8_t>(x * 30);
                img.rgba[i + 1] = static_cast<uint8_t>(y * 40);
                img.rgba[i + 2] = 0x80;
                img.rgba[i + 3] = 0xFF;
            }
        }

        Bytes png;
        std::string err;
        XGT_CHECK_MSG(xgmedia::EncodePng(img, png, &err), err.c_str());
        XGT_CHECK(png.size() > 8);
        XGT_CHECK(png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G');

        xgmedia::MediaInfo info;
        XGT_CHECK(xgmedia::ProbeMedia(png.data(), png.size(), info));
        XGT_CHECK(info.format == "png" && info.width == 8 && info.height == 6);

        xgmedia::Image got;
        XGT_CHECK_MSG(xgmedia::DecodeImage(png.data(), png.size(), got, 0, &err), err.c_str());
        XGT_CHECK(got.width == 8 && got.height == 6 && got.rgba.size() == 8u * 6u * 4u);
        XGT_CHECK(got.rgba[0] == img.rgba[0] && got.rgba[3] == 0xFF);

        xgmedia::Image small;
        XGT_CHECK_MSG(xgmedia::DecodeImage(png.data(), png.size(), small, 4, &err), err.c_str());
        XGT_CHECK(small.width == 4 && small.height == 3);

        err.clear();
        XGT_CHECK(!xgmedia::DecodeImage("not an image", 12, got, 0, &err));
        XGT_CHECK(!err.empty());

        std::wstring dir = xgt::TempDir(L"decode");
        std::wstring file = dir + L"\\a.png";
        {
            std::ofstream f(std::filesystem::path(file), std::ios::binary);
            f.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
        }
        xgmedia::Image fromFile;
        XGT_CHECK_MSG(xgmedia::DecodeImageFile(file, fromFile, 0, &err), err.c_str());
        XGT_CHECK(fromFile.width == 8 && fromFile.height == 6);

        xgmedia::MediaInfo finfo;
        XGT_CHECK_MSG(xgmedia::ProbeMediaFile(file, finfo, &err), err.c_str());
        XGT_CHECK(finfo.format == "png" && finfo.width == 8 && finfo.height == 6);
        xgt::DropDir(dir);
    }

    // 音频：设备枚举 + 默认设备音量读取（写回原值，不改变用户设置）
    {
        std::string err;
        std::vector<xgmedia::AudioDevice> devices;
        XGT_CHECK_MSG(xgmedia::ListAudioDevices(devices, &err), err.c_str());
        int defaultCount = 0;
        for (const auto& d : devices) {
            XGT_CHECK(!d.id.empty());
            XGT_CHECK(!d.name.empty());
            XGT_CHECK(d.volume >= 0.0f && d.volume <= 1.0f);
            if (d.isDefault) ++defaultCount;
        }
        XGT_CHECK(defaultCount <= 1);

        xgmedia::AudioDevice def;
        if (xgmedia::GetDefaultAudioDevice(def, &err)) {
            XGT_CHECK(def.isDefault);
            XGT_CHECK(!def.id.empty());
            float level = 0.0f;
            bool muted = false;
            XGT_CHECK_MSG(xgmedia::GetAudioVolume(L"", level, &muted, &err), err.c_str());
            XGT_CHECK(level >= 0.0f && level <= 1.0f);
            XGT_CHECK_MSG(xgmedia::SetAudioVolume(L"", level, &err), err.c_str());
            float again = 0.0f;
            XGT_CHECK_MSG(xgmedia::GetAudioVolume(def.id, again, nullptr, &err), err.c_str());
            const float diff = again > level ? again - level : level - again;
            XGT_CHECK(diff < 0.02f);
            XGT_CHECK_MSG(xgmedia::SetAudioMuted(def.id, muted, &err), err.c_str());
        } else {
            // 没有音频输出设备的机器：空列表也必须能正常返回
            XGT_CHECK(devices.empty());
        }
        float bad = 0.0f;
        bool badMuted = false;
        XGT_CHECK(!xgmedia::GetAudioVolume(L"XG-no-such-device", bad, &badMuted, &err));
        XGT_CHECK(!err.empty());
    }

    // 系统媒体会话：无会话时应成功返回 valid=false（系统不支持时失败并给 err）
    {
        std::string err;
        xgmedia::MediaSessionInfo now;
        if (xgmedia::GetCurrentMedia(now, &err)) {
            if (now.valid) {
                XGT_CHECK(now.state != xgmedia::PlaybackState::Unknown);
                XGT_CHECK(now.positionMs >= 0);
                XGT_CHECK(now.durationMs >= 0);
            }
        } else {
            XGT_CHECK(!err.empty());
        }

        // 封面缩略图：没有会话/封面时允许失败，但错误信息不能为空
        xgmedia::Image cover;
        if (xgmedia::GetCurrentMediaThumbnail(cover, 64, &err)) {
            XGT_CHECK(cover.width > 0 && cover.height > 0);
            XGT_CHECK(cover.width <= 64 && cover.height <= 64);
            XGT_CHECK(cover.rgba.size() ==
                      static_cast<size_t>(cover.width) * static_cast<size_t>(cover.height) * 4u);
            std::string coverErr;
            std::vector<uint8_t> coverPng;
            if (xgmedia::GetCurrentMediaCoverPng(coverPng, 64, &coverErr)) {
                XGT_CHECK(coverPng.size() > 8 && coverPng[1] == 'P' && coverPng[2] == 'N' &&
                          coverPng[3] == 'G');
            }
        } else {
            XGT_CHECK(!err.empty());
        }
    }

    XGT_FINISH("media");
}
