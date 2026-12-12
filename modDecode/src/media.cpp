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

#include "xgdecode/xgdecode.h"

#include <windows.h>
#include <objbase.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace xgdecode {
namespace {

bool In(const uint8_t* p, size_t n, size_t off, size_t len) {
    return off <= n && len <= n - off;
}

uint16_t R16Le(const uint8_t* p, size_t off) {
    return static_cast<uint16_t>(p[off] | (p[off + 1] << 8));
}

uint16_t R16Be(const uint8_t* p, size_t off) {
    return static_cast<uint16_t>((p[off] << 8) | p[off + 1]);
}

uint32_t R24Le(const uint8_t* p, size_t off) {
    return static_cast<uint32_t>(p[off]) | (static_cast<uint32_t>(p[off + 1]) << 8) |
           (static_cast<uint32_t>(p[off + 2]) << 16);
}

uint32_t R24Be(const uint8_t* p, size_t off) {
    return (static_cast<uint32_t>(p[off]) << 16) | (static_cast<uint32_t>(p[off + 1]) << 8) |
           static_cast<uint32_t>(p[off + 2]);
}

uint32_t R32Le(const uint8_t* p, size_t off) {
    return static_cast<uint32_t>(p[off]) | (static_cast<uint32_t>(p[off + 1]) << 8) |
           (static_cast<uint32_t>(p[off + 2]) << 16) | (static_cast<uint32_t>(p[off + 3]) << 24);
}

uint32_t R32Be(const uint8_t* p, size_t off) {
    return (static_cast<uint32_t>(p[off]) << 24) | (static_cast<uint32_t>(p[off + 1]) << 16) |
           (static_cast<uint32_t>(p[off + 2]) << 8) | static_cast<uint32_t>(p[off + 3]);
}

uint64_t R64Be(const uint8_t* p, size_t off) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[off + i];
    return v;
}

bool Tag(const uint8_t* p, size_t n, size_t off, const char* tag, size_t len) {
    return In(p, n, off, len) && std::memcmp(p + off, tag, len) == 0;
}

void PutW(std::string& s, const char* p, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (!p[i]) break;
        s.push_back(p[i]);
    }
}

int ClampDim(uint64_t v) {
    if (v > 1000000ull) return 0;
    return static_cast<int>(v);
}

// ---------- 图片 ----------

bool ProbePng(const uint8_t* p, size_t n, MediaInfo& info) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!In(p, n, 0, 8) || std::memcmp(p, sig, 8) != 0) return false;
    info.kind = MediaKind::Image;
    info.format = "png";
    if (In(p, n, 12, 13) && std::memcmp(p + 12, "IHDR", 4) == 0) {
        info.width = ClampDim(R32Be(p, 16));
        info.height = ClampDim(R32Be(p, 20));
        info.bitDepth = p[24];
        uint8_t color = p[25];
        info.hasAlpha = color == 4 || color == 6;
    }
    return true;
}

bool ProbeJpeg(const uint8_t* p, size_t n, MediaInfo& info) {
    if (!In(p, n, 0, 3) || p[0] != 0xFF || p[1] != 0xD8 || p[2] != 0xFF) return false;
    info.kind = MediaKind::Image;
    info.format = "jpeg";
    size_t i = 2;
    while (i + 4 <= n) {
        if (p[i] != 0xFF) {
            ++i;
            continue;
        }
        uint8_t m = p[i + 1];
        if (m == 0xFF) {
            ++i;
            continue;
        }
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
            i += 2;
            continue;
        }
        if (m == 0xD9 || m == 0xDA) break;
        uint16_t len = R16Be(p, i + 2);
        if (len < 2) break;
        const bool sof = (m >= 0xC0 && m <= 0xC3) || (m >= 0xC5 && m <= 0xC7) ||
                         (m >= 0xC9 && m <= 0xCB) || (m >= 0xCD && m <= 0xCF);
        if (sof && len >= 7 && i + 9 <= n) {
            info.height = R16Be(p, i + 5);
            info.width = R16Be(p, i + 7);
            info.bitDepth = p[i + 4];
            break;
        }
        i += 2 + len;
    }
    return true;
}

bool ProbeGif(const uint8_t* p, size_t n, MediaInfo& info) {
    if (!Tag(p, n, 0, "GIF8", 4)) return false;
    info.kind = MediaKind::Image;
    info.format = "gif";
    if (In(p, n, 6, 4)) {
        info.width = R16Le(p, 6);
        info.height = R16Le(p, 8);
    }
    return true;
}

bool ProbeBmp(const uint8_t* p, size_t n, MediaInfo& info) {
    if (!Tag(p, n, 0, "BM", 2) || !In(p, n, 14, 40)) return false;
    uint32_t dib = R32Le(p, 14);
    if (dib < 12 || dib > 256) return false;
    info.kind = MediaKind::Image;
    info.format = "bmp";
    if (dib >= 40) {
        int32_t w = static_cast<int32_t>(R32Le(p, 18));
        int32_t h = static_cast<int32_t>(R32Le(p, 22));
        info.width = w < 0 ? -w : w;
        info.height = h < 0 ? -h : h;
        uint16_t bpp = R16Le(p, 28);
        info.bitDepth = bpp;
        info.hasAlpha = bpp == 32;
    } else {
        info.width = R16Le(p, 18);
        info.height = R16Le(p, 20);
    }
    return true;
}

bool ProbeWebp(const uint8_t* p, size_t n, MediaInfo& info) {
    if (!Tag(p, n, 0, "RIFF", 4) || !Tag(p, n, 8, "WEBP", 4) || !In(p, n, 12, 8)) return false;
    info.kind = MediaKind::Image;
    info.format = "webp";
    if (Tag(p, n, 12, "VP8 ", 4) && In(p, n, 20, 10) && p[23] == 0x9D && p[24] == 0x01 && p[25] == 0x2A) {
        info.width = R16Le(p, 26) & 0x3FFF;
        info.height = R16Le(p, 28) & 0x3FFF;
    } else if (Tag(p, n, 12, "VP8L", 4) && In(p, n, 20, 5) && p[20] == 0x2F) {
        uint32_t bits = R32Le(p, 21);
        info.width = static_cast<int>((bits & 0x3FFF) + 1);
        info.height = static_cast<int>(((bits >> 14) & 0x3FFF) + 1);
        info.hasAlpha = ((bits >> 28) & 1) != 0;
    } else if (Tag(p, n, 12, "VP8X", 4) && In(p, n, 20, 10)) {
        uint8_t flags = p[20];
        info.width = static_cast<int>(R24Le(p, 24) + 1);
        info.height = static_cast<int>(R24Le(p, 27) + 1);
        info.hasAlpha = (flags & 0x10) != 0;
    }
    return true;
}

bool ProbeTiff(const uint8_t* p, size_t n, MediaInfo& info) {
    bool le = Tag(p, n, 0, "II*\0", 4);
    bool be = Tag(p, n, 0, "MM\0*", 4);
    if (!le && !be) return false;
    info.kind = MediaKind::Image;
    info.format = "tiff";
    if (!In(p, n, 4, 4)) return true;
    uint32_t ifd = le ? R32Le(p, 4) : R32Be(p, 4);
    if (!In(p, n, ifd, 2)) return true;
    uint16_t count = le ? R16Le(p, ifd) : R16Be(p, ifd);
    size_t at = static_cast<size_t>(ifd) + 2;
    for (uint16_t i = 0; i < count; ++i, at += 12) {
        if (!In(p, n, at, 12)) break;
        uint16_t tag = le ? R16Le(p, at) : R16Be(p, at);
        uint16_t type = le ? R16Le(p, at + 2) : R16Be(p, at + 2);
        if (tag != 0x0100 && tag != 0x0101) continue;
        uint32_t v = 0;
        if (type == 3) {
            v = le ? R16Le(p, at + 8) : R16Be(p, at + 8);
        } else if (type == 4) {
            v = le ? R32Le(p, at + 8) : R32Be(p, at + 8);
        } else {
            continue;
        }
        if (tag == 0x0100)
            info.width = ClampDim(v);
        else
            info.height = ClampDim(v);
    }
    return true;
}

bool ProbeIco(const uint8_t* p, size_t n, MediaInfo& info) {
    if (!In(p, n, 0, 6) || p[0] || p[1] || p[2] != 1 || p[3] != 0) return false;
    info.kind = MediaKind::Image;
    info.format = "ico";
    if (In(p, n, 6, 2)) {
        info.width = p[6] ? p[6] : 256;
        info.height = p[7] ? p[7] : 256;
    }
    return true;
}

// ---------- MP4 ----------

struct Mp4State {
    uint32_t timescale = 0;
    uint64_t duration = 0;
    int width = 0;
    int height = 0;
    std::string codec;
};

void ParseMp4Boxes(const uint8_t* p, size_t n, size_t off, size_t end, Mp4State& st, int depth) {
    if (depth > 8) return;
    while (off + 8 <= end) {
        uint64_t size = R32Be(p, off);
        char type[5] = {static_cast<char>(p[off + 4]), static_cast<char>(p[off + 5]),
                        static_cast<char>(p[off + 6]), static_cast<char>(p[off + 7]), 0};
        size_t hdr = 8;
        if (size == 1) {
            if (off + 16 > end) return;
            size = R64Be(p, off + 8);
            hdr = 16;
        } else if (size == 0) {
            size = end - off;
        }
        if (size < hdr || size > end - off) return;
        size_t body = off + hdr;
        size_t bend = off + static_cast<size_t>(size);

        const std::string t(type);
        if (t == "moov" || t == "trak" || t == "mdia" || t == "minf" || t == "stbl") {
            ParseMp4Boxes(p, n, body, bend, st, depth + 1);
        } else if (t == "mvhd" && body + 4 <= bend) {
            uint8_t ver = p[body];
            if (ver == 1) {
                if (body + 32 <= bend) {
                    st.timescale = R32Be(p, body + 20);
                    st.duration = R64Be(p, body + 24);
                }
            } else if (body + 20 <= bend) {
                st.timescale = R32Be(p, body + 12);
                st.duration = R32Be(p, body + 16);
            }
        } else if (t == "tkhd" && body + 4 <= bend) {
            uint8_t ver = p[body];
            size_t woff = (ver == 1) ? 88 : 76;
            if (body + woff + 8 <= bend) {
                uint32_t w = R32Be(p, body + woff);
                uint32_t h = R32Be(p, body + woff + 4);
                st.width = static_cast<int>(w >> 16);
                st.height = static_cast<int>(h >> 16);
            }
        } else if (t == "stsd" && body + 16 <= bend) {
            if (st.codec.empty())
                st.codec.assign(reinterpret_cast<const char*>(p + body + 12), 4);
        }
        off = bend;
    }
}

bool ProbeMp4(const uint8_t* p, size_t n, MediaInfo& info) {
    bool hasFtyp = Tag(p, n, 4, "ftyp", 4);
    size_t start = 0;
    if (!hasFtyp) {
        // 从文件尾部读的时候没有 ftyp：找 moov 盒子的起点
        size_t i = 4;
        while (i + 8 <= n) {
            if (p[i] == 'm' && p[i + 1] == 'o' && p[i + 2] == 'o' && p[i + 3] == 'v') {
                start = i - 4;
                break;
            }
            ++i;
        }
        if (i + 8 > n) return false;
    }
    info.kind = MediaKind::Video;
    info.format = "mp4";
    if (hasFtyp && In(p, n, 8, 4)) {
        std::string brand(reinterpret_cast<const char*>(p + 8), 4);
        if (brand == "qt  ") info.format = "mov";
        if (brand == "avif" || brand == "avis") {
            info.kind = MediaKind::Image;
            info.format = "avif";
        }
        if (brand == "M4A " || brand == "M4B ") info.kind = MediaKind::Audio;
    }

    Mp4State st;
    bool found = false;
    size_t off = start;
    while (off + 8 <= n) {
        uint64_t size = R32Be(p, off);
        size_t hdr = 8;
        if (size == 1) {
            if (off + 16 > n) break;
            size = R64Be(p, off + 8);
            hdr = 16;
        } else if (size == 0) {
            size = n - off;
        }
        if (size < hdr || size > n - off) break;
        if (std::memcmp(p + off + 4, "moov", 4) == 0) {
            ParseMp4Boxes(p, n, off + hdr, off + static_cast<size_t>(size), st, 0);
            found = true;
            break;
        }
        off += static_cast<size_t>(size);
    }
    if (!hasFtyp && !found) return false;

    if (st.width > 0) info.width = st.width;
    if (st.height > 0) info.height = st.height;
    if (st.timescale && st.duration)
        info.durationMs = static_cast<double>(st.duration) * 1000.0 / static_cast<double>(st.timescale);
    info.codec = st.codec;
    if (info.kind == MediaKind::Video && (st.codec == "mp4a" || st.codec == "soun")) info.kind = MediaKind::Audio;
    return true;
}

// ---------- Matroska / WebM ----------

int VintLen(uint8_t b) {
    for (int i = 1; i <= 8; ++i)
        if (b & (0x80 >> (i - 1))) return i;
    return 0;
}

bool ReadVint(const uint8_t* p, size_t n, size_t off, uint64_t& v, size_t& used, bool keepMarker) {
    if (off >= n) return false;
    int len = VintLen(p[off]);
    if (!len || off + static_cast<size_t>(len) > n) return false;
    uint64_t x = keepMarker ? p[off] : (p[off] & (0xFFu >> len));
    for (int i = 1; i < len; ++i) x = (x << 8) | p[off + i];
    v = x;
    used = static_cast<size_t>(len);
    return true;
}

bool AllOnes(uint64_t v, int len) {
    if (len >= 8) return false;
    return v == ((1ull << (7 * len)) - 1);
}

struct MkvState {
    uint64_t scale = 1000000;
    double duration = 0.0;
    int width = 0, height = 0, channels = 0, rate = 0;
    bool video = false, audio = false;
    std::string codec;
    std::string docType;
};

void WalkTrack(const uint8_t* p, size_t n, size_t off, size_t end, MkvState& st) {
    int type = 0;
    std::string codec;
    int w = 0, h = 0, ch = 0, rate = 0;
    while (off < end) {
        uint64_t id = 0, size = 0;
        size_t idLen = 0, szLen = 0;
        if (!ReadVint(p, n, off, id, idLen, true) || !ReadVint(p, n, off + idLen, size, szLen, false)) return;
        size_t body = off + idLen + szLen;
        if (size > end - body) size = end - body;
        size_t bend = body + static_cast<size_t>(size);
        switch (id) {
            case 0x83:
                if (size >= 1) type = p[body];
                break;
            case 0x86:
                codec.assign(reinterpret_cast<const char*>(p + body), static_cast<size_t>(size));
                while (!codec.empty() && codec.back() == 0) codec.pop_back();
                break;
            case 0xE0:
                WalkTrack(p, n, body, bend, st);
                w = st.width;
                h = st.height;
                break;
            case 0xE1:
                WalkTrack(p, n, body, bend, st);
                ch = st.channels;
                rate = st.rate;
                break;
            case 0xB0:
                if (size <= 4) {
                    uint32_t v = 0;
                    for (size_t i = 0; i < size; ++i) v = (v << 8) | p[body + i];
                    w = static_cast<int>(v);
                }
                break;
            case 0xBA:
                if (size <= 4) {
                    uint32_t v = 0;
                    for (size_t i = 0; i < size; ++i) v = (v << 8) | p[body + i];
                    h = static_cast<int>(v);
                }
                break;
            case 0x9F:
                if (size <= 4) {
                    uint32_t v = 0;
                    for (size_t i = 0; i < size; ++i) v = (v << 8) | p[body + i];
                    ch = static_cast<int>(v);
                }
                break;
            case 0xB5:
                if (size == 4 || size == 8) {
                    uint64_t bits = 0;
                    for (size_t i = 0; i < size; ++i) bits = (bits << 8) | p[body + i];
                    if (size == 4) {
                        uint32_t b32 = static_cast<uint32_t>(bits);
                        float f = 0;
                        std::memcpy(&f, &b32, 4);
                        rate = static_cast<int>(f);
                    } else {
                        double d = 0;
                        std::memcpy(&d, &bits, 8);
                        rate = static_cast<int>(d);
                    }
                }
                break;
            default:
                break;
        }
        off = bend;
    }
    st.width = w ? w : st.width;
    st.height = h ? h : st.height;
    st.channels = ch ? ch : st.channels;
    st.rate = rate ? rate : st.rate;
    if (type == 1) st.video = true;
    if (type == 2) st.audio = true;
    if (!codec.empty()) st.codec = codec;
}

void WalkMkv(const uint8_t* p, size_t n, size_t off, size_t end, MkvState& st, int depth) {
    if (depth > 8) return;
    while (off < end) {
        uint64_t id = 0, size = 0;
        size_t idLen = 0, szLen = 0;
        if (!ReadVint(p, n, off, id, idLen, true) || !ReadVint(p, n, off + idLen, size, szLen, false)) return;
        size_t body = off + idLen + szLen;
        bool unknown = AllOnes(size, static_cast<int>(szLen));
        if (body > end) return;
        if (unknown || size > end - body) size = end - body;
        size_t bend = body + static_cast<size_t>(size);
        switch (id) {
            case 0x18538067:   // Segment
            case 0x1549A966:   // Info
            case 0x1654AE6B:   // Tracks
                WalkMkv(p, n, body, bend, st, depth + 1);
                break;
            case 0xAE:         // TrackEntry
                WalkTrack(p, n, body, bend, st);
                break;
            case 0x2AD7B1: {   // TimecodeScale
                uint64_t v = 0;
                for (size_t i = 0; i < size && i < 8; ++i) v = (v << 8) | p[body + i];
                if (v) st.scale = v;
                break;
            }
            case 0x4489: {     // Duration（float）
                if (size == 4) {
                    uint32_t b = static_cast<uint32_t>(R32Be(p, body));
                    float f = 0;
                    std::memcpy(&f, &b, 4);
                    st.duration = f;
                } else if (size == 8) {
                    uint64_t b = R64Be(p, body);
                    std::memcpy(&st.duration, &b, 8);
                }
                break;
            }
            case 0x4282:       // DocType
                st.docType.assign(reinterpret_cast<const char*>(p + body), static_cast<size_t>(size));
                while (!st.docType.empty() && st.docType.back() == 0) st.docType.pop_back();
                break;
            default:
                break;
        }
        off = bend;
    }
}

bool ProbeMkv(const uint8_t* p, size_t n, MediaInfo& info) {
    static const uint8_t magic[4] = {0x1A, 0x45, 0xDF, 0xA3};
    if (!In(p, n, 0, 4) || std::memcmp(p, magic, 4) != 0) return false;

    MkvState st;
    uint64_t id = 0, size = 0;
    size_t idLen = 0, szLen = 0;
    if (ReadVint(p, n, 0, id, idLen, true) && ReadVint(p, n, idLen, size, szLen, false)) {
        size_t body = idLen + szLen;
        WalkMkv(p, n, body, n, st, 0);
    }
    info.format = (st.docType == "webm") ? "webm" : "mkv";
    info.kind = st.audio && !st.video ? MediaKind::Audio : MediaKind::Video;
    info.width = st.width;
    info.height = st.height;
    info.channels = st.channels;
    info.sampleRate = st.rate;
    info.codec = st.codec;
    if (st.scale && st.duration > 0) info.durationMs = st.duration * static_cast<double>(st.scale) / 1e6;
    return true;
}

// ---------- AVI / WAV ----------

bool ProbeAvi(const uint8_t* p, size_t n, MediaInfo& info) {
    info.format = "avi";
    info.kind = MediaKind::Video;
    uint32_t usec = 0, frames = 0;
    size_t off = 12;
    while (off + 8 <= n) {
        uint32_t size = R32Le(p, off + 4);
        size_t body = off + 8;
        if (size > n - body) break;
        if (std::memcmp(p + off, "LIST", 4) == 0 && size >= 4 &&
            std::memcmp(p + body, "hdrl", 4) == 0) {
            size_t sub = body + 4;
            size_t subEnd = body + size;
            while (sub + 8 <= subEnd) {
                uint32_t ssize = R32Le(p, sub + 4);
                size_t sbody = sub + 8;
                if (ssize > subEnd - sbody) break;
                if (std::memcmp(p + sub, "avih", 4) == 0 && ssize >= 40) {
                    usec = R32Le(p, sbody);
                    frames = R32Le(p, sbody + 16);
                    info.width = static_cast<int>(R32Le(p, sbody + 32));
                    info.height = static_cast<int>(R32Le(p, sbody + 36));
                } else if (std::memcmp(p + sub, "strh", 4) == 0 && ssize >= 8) {
                    if (std::memcmp(p + sbody, "vids", 4) == 0 && info.codec.empty())
                        info.codec.assign(reinterpret_cast<const char*>(p + sbody + 4), 4);
                }
                sub += 8 + ssize + (ssize & 1);
            }
        }
        off += 8 + size + (size & 1);
    }
    if (usec && frames)
        info.durationMs = static_cast<double>(usec) * static_cast<double>(frames) / 1000.0;
    return true;
}

bool ProbeWav(const uint8_t* p, size_t n, MediaInfo& info) {
    info.format = "wav";
    info.kind = MediaKind::Audio;
    uint32_t byteRate = 0, dataSize = 0, rate = 0;
    uint16_t channels = 0, bits = 0;
    size_t off = 12;
    while (off + 8 <= n) {
        uint32_t size = R32Le(p, off + 4);
        size_t body = off + 8;
        if (size > n - body) break;
        if (std::memcmp(p + off, "fmt ", 4) == 0 && size >= 16) {
            channels = R16Le(p, body + 2);
            rate = R32Le(p, body + 4);
            byteRate = R32Le(p, body + 8);
            bits = R16Le(p, body + 14);
        } else if (std::memcmp(p + off, "data", 4) == 0) {
            dataSize = size;
            break;
        }
        off += 8 + size + (size & 1);
    }
    info.channels = channels;
    info.sampleRate = static_cast<int>(rate);
    info.bitDepth = bits;
    if (byteRate && dataSize)
        info.durationMs = static_cast<double>(dataSize) * 1000.0 / static_cast<double>(byteRate);
    return true;
}

// ---------- FLV ----------

bool AmfNumber(const uint8_t* p, size_t n, size_t& at, double& v) {
    if (at >= n || p[at] != 0x00) return false;
    if (at + 9 > n) return false;
    uint64_t bits = R64Be(p, at + 1);
    std::memcpy(&v, &bits, 8);
    at += 9;
    return true;
}

void AmfSkipValue(const uint8_t* p, size_t n, size_t& at, int depth);

void AmfSkipValue(const uint8_t* p, size_t n, size_t& at, int depth) {
    if (at >= n || depth > 4) return;
    uint8_t type = p[at++];
    switch (type) {
        case 0x00:
            at += 8;
            break;
        case 0x01:
            at += 1;
            break;
        case 0x02: {
            if (at + 2 > n) return;
            uint16_t len = R16Be(p, at);
            at += 2 + len;
            break;
        }
        case 0x03:
        case 0x08: {
            at += 4;   // ECMA array count（不可信，按结束标记走）
            break;
        }
        case 0x0A: {
            uint32_t cnt = at + 4 <= n ? R32Be(p, at) : 0;
            at += 4;
            for (uint32_t i = 0; i < cnt && at < n; ++i) {
                if (at + 2 > n) return;
                uint16_t len = R16Be(p, at);
                at += 2 + len;
                AmfSkipValue(p, n, at, depth + 1);
            }
            break;
        }
        default:
            break;
    }
}

bool ParseFlvMeta(const uint8_t* p, size_t n, MediaInfo& info) {
    size_t at = 0;
    if (at >= n || p[at] != 0x02) return false;
    ++at;
    if (at + 2 > n) return false;
    uint16_t len = R16Be(p, at);
    at += 2 + len;
    if (at >= n || p[at] != 0x08) return false;
    ++at;
    at += 4;
    while (at + 3 <= n) {
        if (p[at] == 0x00 && p[at + 1] == 0x00 && p[at + 2] == 0x09) return true;
        if (p[at] != 0x02) return false;
        ++at;
        if (at + 2 > n) return false;
        uint16_t klen = R16Be(p, at);
        at += 2;
        if (at + klen > n) return false;
        std::string key(reinterpret_cast<const char*>(p + at), klen);
        at += klen;
        if (key == "width" || key == "height" || key == "duration") {
            double v = 0;
            size_t save = at;
            if (AmfNumber(p, n, at, v)) {
                if (key == "width")
                    info.width = static_cast<int>(v);
                else if (key == "height")
                    info.height = static_cast<int>(v);
                else
                    info.durationMs = v * 1000.0;
                continue;
            }
            at = save;
        }
        AmfSkipValue(p, n, at, 0);
    }
    return true;
}

bool ProbeFlv(const uint8_t* p, size_t n, MediaInfo& info) {
    if (!In(p, n, 0, 9) || p[0] != 'F' || p[1] != 'L' || p[2] != 'V') return false;
    info.format = "flv";
    info.kind = MediaKind::Video;   // 先按视频报；有纯音频会继续看 tag
    size_t off = 9;
    bool sawAudio = false, sawVideo = false;
    while (off + 11 <= n) {
        uint8_t type = p[off];
        uint32_t size = R24Be(p, off + 1);
        size_t body = off + 11;
        if (size > n - body) break;
        if (type == 18) {
            ParseFlvMeta(p + body, size, info);
        } else if (type == 9) {
            sawVideo = true;
        } else if (type == 8) {
            sawAudio = true;
        }
        off = body + size + 4;
    }
    if (sawAudio && !sawVideo) info.kind = MediaKind::Audio;
    return true;
}

// ---------- MP3 / FLAC / OGG ----------

bool ProbeMp3(const uint8_t* p, size_t n, MediaInfo& info) {
    bool id3 = Tag(p, n, 0, "ID3", 3);
    bool sync = In(p, n, 0, 2) && p[0] == 0xFF && (p[1] & 0xE0) == 0xE0;
    if (!id3 && !sync) return false;

    info.kind = MediaKind::Audio;
    info.format = "mp3";
    size_t off = 0;
    if (id3 && In(p, n, 0, 10)) {
        uint32_t sz = (static_cast<uint32_t>(p[6] & 0x7F) << 21) | (static_cast<uint32_t>(p[7] & 0x7F) << 14) |
                      (static_cast<uint32_t>(p[8] & 0x7F) << 7) | static_cast<uint32_t>(p[9] & 0x7F);
        off = 10 + sz;
    }
    size_t scan = off;
    while (scan + 4 <= n && !(p[scan] == 0xFF && (p[scan + 1] & 0xE0) == 0xE0)) ++scan;
    if (scan + 4 > n) return true;   // 只有 ID3 或半个帧头也认

    uint8_t b1 = p[scan + 1], b2 = p[scan + 2];
    int ver = (b1 >> 3) & 3;      // 3 = MPEG1, 2 = MPEG2, 0 = MPEG2.5
    int layer = (b1 >> 1) & 3;    // 1 = Layer3, 2 = Layer2, 3 = Layer1
    int brIdx = (b2 >> 4) & 0xF;
    int srIdx = (b2 >> 2) & 3;
    if (ver == 1 || layer == 0 || brIdx == 0 || brIdx == 15 || srIdx == 3) return true;

    static const int kBitrateV1[3][16] = {
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0},   // Layer3
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},       // Layer2（v1）
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0},  // Layer1
    };
    static const int kBitrateV2[3][16] = {
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0},
    };
    const int* br = (ver == 3 ? kBitrateV1 : kBitrateV2)[layer - 1];
    static const int kRateV1[3] = {44100, 48000, 32000};
    static const int kRateV2[3] = {22050, 24000, 16000};
    static const int kRateV25[3] = {11025, 12000, 8000};
    int rate = ver == 3 ? kRateV1[srIdx] : (ver == 2 ? kRateV2[srIdx] : kRateV25[srIdx]);
    int bitrate = br[brIdx];
    if (!bitrate || !rate) return true;

    info.kind = MediaKind::Audio;
    info.format = "mp3";
    info.sampleRate = rate;
    info.channels = (((p[scan + 3] >> 6) & 3) == 3) ? 1 : 2;
    info.bitDepth = 16;
    info.durationMs = static_cast<double>(n - scan) * 8.0 / (static_cast<double>(bitrate) * 1000.0) * 1000.0;
    return true;
}

bool ProbeFlac(const uint8_t* p, size_t n, MediaInfo& info) {
    if (!Tag(p, n, 0, "fLaC", 4)) return false;
    info.kind = MediaKind::Audio;
    info.format = "flac";
    info.bitDepth = 16;
    // 第一个 block 是 STREAMINFO（4 字节头 + 34 字节）
    if (In(p, n, 4, 38) && (p[4] & 0x7F) == 0) {
        const uint8_t* s = p + 8;
        uint64_t x = 0;
        for (int i = 10; i < 18; ++i) x = (x << 8) | s[i];
        uint64_t total = x & ((1ull << 36) - 1);
        int bps = static_cast<int>((x >> 36) & 0x1F) + 1;
        int channels = static_cast<int>((x >> 41) & 0x07) + 1;
        int rate = static_cast<int>((x >> 44) & 0xFFFFF);
        info.bitDepth = bps;
        info.channels = channels;
        info.sampleRate = rate;
        if (rate && total)
            info.durationMs = static_cast<double>(total) * 1000.0 / static_cast<double>(rate);
    }
    return true;
}

bool ProbeOgg(const uint8_t* p, size_t n, MediaInfo& info) {
    if (!Tag(p, n, 0, "OggS", 4) || !In(p, n, 0, 27)) return false;
    info.kind = MediaKind::Audio;
    info.format = "ogg";
    uint8_t segs = p[26];
    size_t body = 27 + segs;
    if (!In(p, n, body, 16)) return true;
    if (std::memcmp(p + body, "\x01vorbis", 7) == 0) {
        info.codec = "vorbis";
        info.channels = p[body + 11];
        info.sampleRate = static_cast<int>(R32Le(p, body + 12));
        info.bitDepth = 16;
    } else if (std::memcmp(p + body, "OpusHead", 8) == 0) {
        info.codec = "opus";
        info.channels = p[body + 9];
        info.sampleRate = static_cast<int>(R32Le(p, body + 12));
        info.bitDepth = 16;
    }
    return true;
}

// ---------- WIC ----------

template <class T>
class Com {
public:
    Com() = default;
    ~Com() {
        if (p_) p_->Release();
    }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;

    T** put() { return &p_; }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }

private:
    T* p_ = nullptr;
};

void SetErr(std::string* err, const char* what, HRESULT hr = S_OK) {
    if (!err) return;
    *err = what;
    if (hr != S_OK) {
        char buf[48];
        std::snprintf(buf, sizeof buf, " (hr=0x%08lX)", static_cast<unsigned long>(hr));
        *err += buf;
    }
}

bool Fail(std::string* err, const char* what, HRESULT hr) {
    SetErr(err, what, hr);
    return false;
}

struct CoScope {
    bool uninit = false;
    CoScope() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        uninit = SUCCEEDED(hr);
    }
    ~CoScope() {
        if (uninit) CoUninitialize();
    }
};

bool CreateFactory(Com<IWICImagingFactory>& factory, std::string* err) {
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IWICImagingFactory, reinterpret_cast<void**>(factory.put()));
    if (FAILED(hr)) return Fail(err, "CoCreateInstance(WIC) failed", hr);
    return true;
}

bool ConvertToRgba(IWICImagingFactory* factory, IWICBitmapSource* src, int maxDim, Image& out,
                   std::string* err) {
    UINT w = 0, h = 0;
    HRESULT hr = src->GetSize(&w, &h);
    if (FAILED(hr) || !w || !h) return Fail(err, "image has no size", hr);

    Com<IWICFormatConverter> conv;
    hr = factory->CreateFormatConverter(conv.put());
    if (FAILED(hr)) return Fail(err, "CreateFormatConverter failed", hr);
    hr = conv->Initialize(src, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                          WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return Fail(err, "format conversion to RGBA failed", hr);

    IWICBitmapSource* finalSrc = conv.get();
    Com<IWICBitmapScaler> scaler;
    if (maxDim > 0 && (static_cast<int>(w) > maxDim || static_cast<int>(h) > maxDim)) {
        double s = static_cast<double>(maxDim) / static_cast<double>(std::max(w, h));
        UINT nw = static_cast<UINT>(std::max(1.0, std::floor(w * s + 0.5)));
        UINT nh = static_cast<UINT>(std::max(1.0, std::floor(h * s + 0.5)));
        hr = factory->CreateBitmapScaler(scaler.put());
        if (FAILED(hr)) return Fail(err, "CreateBitmapScaler failed", hr);
        hr = scaler->Initialize(conv.get(), nw, nh, WICBitmapInterpolationModeFant);
        if (FAILED(hr)) return Fail(err, "scaler initialize failed", hr);
        w = nw;
        h = nh;
        finalSrc = scaler.get();
    }

    out.width = static_cast<int>(w);
    out.height = static_cast<int>(h);
    out.rgba.resize(static_cast<size_t>(w) * h * 4);
    hr = finalSrc->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.rgba.size()), out.rgba.data());
    if (FAILED(hr)) return Fail(err, "CopyPixels failed", hr);
    return true;
}

} // namespace

// ---------- 媒体探测 ----------

bool ProbeMedia(const void* data, size_t len, MediaInfo& info) {
    info = MediaInfo();
    if (!data || len < 4) return false;
    auto* p = static_cast<const uint8_t*>(data);

    if (ProbePng(p, len, info)) return true;
    if (ProbeJpeg(p, len, info)) return true;
    if (ProbeGif(p, len, info)) return true;
    if (ProbeBmp(p, len, info)) return true;
    if (Tag(p, len, 0, "RIFF", 4) && In(p, len, 8, 4)) {
        if (std::memcmp(p + 8, "WEBP", 4) == 0 && ProbeWebp(p, len, info)) return true;
        if (std::memcmp(p + 8, "AVI ", 4) == 0 && ProbeAvi(p, len, info)) return true;
        if (std::memcmp(p + 8, "WAVE", 4) == 0 && ProbeWav(p, len, info)) return true;
    }
    if (ProbeMp4(p, len, info)) return true;
    if (ProbeMkv(p, len, info)) return true;
    if (ProbeFlv(p, len, info)) return true;
    if (ProbeFlac(p, len, info)) return true;
    if (ProbeOgg(p, len, info)) return true;
    if (ProbeTiff(p, len, info)) return true;
    if (ProbeIco(p, len, info)) return true;
    if (ProbeMp3(p, len, info)) return true;
    return false;
}

bool ProbeMediaFile(const std::wstring& path, MediaInfo& info, std::string* err) {
    std::ifstream f(std::filesystem::path(path), std::ios::binary);
    if (!f) {
        if (err) *err = "cannot open file";
        return false;
    }
    f.seekg(0, std::ios::end);
    std::streamoff size = f.tellg();
    if (size <= 0) {
        if (err) *err = "empty file";
        return false;
    }
    const size_t kHead = 8u << 20;
    std::vector<uint8_t> buf(static_cast<size_t>(std::min<std::streamoff>(size, kHead)));
    f.seekg(0, std::ios::beg);
    f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    buf.resize(static_cast<size_t>(f.gcount()));

    if (ProbeMedia(buf.data(), buf.size(), info)) {
        const bool needTail = info.format == "mp4" || info.format == "mov";
        if (!needTail || (info.width > 0 && info.durationMs > 0)) return true;
    }

    // MP4 的 moov 常在尾部：再读一段尾巴
    if (size > static_cast<std::streamoff>(kHead)) {
        const size_t kTail = 16u << 20;
        size_t tailLen = static_cast<size_t>(std::min<std::streamoff>(size, kTail));
        std::vector<uint8_t> tail(tailLen);
        f.seekg(size - static_cast<std::streamoff>(tailLen), std::ios::beg);
        f.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tailLen));
        tail.resize(static_cast<size_t>(f.gcount()));
        MediaInfo t;
        if (ProbeMedia(tail.data(), tail.size(), t)) {
            if (t.format == info.format || info.format.empty()) {
                if (t.width) info.width = t.width;
                if (t.height) info.height = t.height;
                if (t.durationMs) info.durationMs = t.durationMs;
                if (!t.codec.empty()) info.codec = t.codec;
                if (info.format.empty()) info = t;
            }
        }
    }
    return info.kind != MediaKind::Unknown;
}

// ---------- WIC 解码 / 编码 ----------

bool DecodeImage(const void* data, size_t len, Image& out, int maxDim, std::string* err) {
    out = Image();
    if (!data || !len) {
        if (err) *err = "empty input";
        return false;
    }
    CoScope co;
    Com<IWICImagingFactory> factory;
    if (!CreateFactory(factory, err)) return false;

    Com<IWICStream> stream;
    HRESULT hr = factory->CreateStream(stream.put());
    if (FAILED(hr)) return Fail(err, "CreateStream failed", hr);
    hr = stream->InitializeFromMemory(const_cast<BYTE*>(static_cast<const BYTE*>(data)),
                                      static_cast<DWORD>(len));
    if (FAILED(hr)) return Fail(err, "InitializeFromMemory failed", hr);

    Com<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand,
                                          decoder.put());
    if (FAILED(hr)) return Fail(err, "no decoder for this image", hr);
    Com<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, frame.put());
    if (FAILED(hr)) return Fail(err, "GetFrame failed", hr);
    return ConvertToRgba(factory.get(), frame.get(), maxDim, out, err);
}

bool DecodeImageFile(const std::wstring& path, Image& out, int maxDim, std::string* err) {
    out = Image();
    CoScope co;
    Com<IWICImagingFactory> factory;
    if (!CreateFactory(factory, err)) return false;

    Com<IWICBitmapDecoder> decoder;
    HRESULT hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                    WICDecodeMetadataCacheOnDemand, decoder.put());
    if (FAILED(hr)) return Fail(err, "cannot decode file", hr);
    Com<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, frame.put());
    if (FAILED(hr)) return Fail(err, "GetFrame failed", hr);
    return ConvertToRgba(factory.get(), frame.get(), maxDim, out, err);
}

bool EncodePng(const Image& image, std::vector<uint8_t>& out, std::string* err) {
    out.clear();
    if (image.width <= 0 || image.height <= 0 ||
        image.rgba.size() != static_cast<size_t>(image.width) * image.height * 4) {
        if (err) *err = "invalid image buffer";
        return false;
    }
    CoScope co;
    Com<IWICImagingFactory> factory;
    if (!CreateFactory(factory, err)) return false;

    Com<IStream> stream;
    HRESULT hr = CreateStreamOnHGlobal(nullptr, TRUE, stream.put());
    if (FAILED(hr)) return Fail(err, "CreateStreamOnHGlobal failed", hr);

    Com<IWICBitmapEncoder> encoder;
    hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put());
    if (FAILED(hr)) return Fail(err, "CreateEncoder(PNG) failed", hr);
    hr = encoder->Initialize(stream.get(), WICBitmapEncoderNoCache);
    if (FAILED(hr)) return Fail(err, "encoder Initialize failed", hr);

    Com<IWICBitmapFrameEncode> frame;
    Com<IPropertyBag2> props;
    hr = encoder->CreateNewFrame(frame.put(), props.put());
    if (FAILED(hr)) return Fail(err, "CreateNewFrame failed", hr);
    hr = frame->Initialize(props.get());
    if (FAILED(hr)) return Fail(err, "frame Initialize failed", hr);
    hr = frame->SetSize(static_cast<UINT>(image.width), static_cast<UINT>(image.height));
    if (FAILED(hr)) return Fail(err, "SetSize failed", hr);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    hr = frame->SetPixelFormat(&fmt);
    if (FAILED(hr)) return Fail(err, "SetPixelFormat failed", hr);

    std::vector<uint8_t> bgra(image.rgba.size());
    for (size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
        bgra[i + 0] = image.rgba[i + 2];
        bgra[i + 1] = image.rgba[i + 1];
        bgra[i + 2] = image.rgba[i + 0];
        bgra[i + 3] = image.rgba[i + 3];
    }
    const UINT stride = static_cast<UINT>(image.width) * 4;
    hr = frame->WritePixels(static_cast<UINT>(image.height), stride,
                            static_cast<UINT>(bgra.size()), bgra.data());
    if (FAILED(hr)) return Fail(err, "WritePixels failed", hr);
    hr = frame->Commit();
    if (FAILED(hr)) return Fail(err, "frame Commit failed", hr);
    hr = encoder->Commit();
    if (FAILED(hr)) return Fail(err, "encoder Commit failed", hr);

    STATSTG stat{};
    hr = stream->Stat(&stat, STATFLAG_NONAME);
    if (FAILED(hr)) return Fail(err, "stream Stat failed", hr);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    out.resize(static_cast<size_t>(stat.cbSize.QuadPart));
    ULONG read = 0;
    hr = stream->Read(out.data(), static_cast<ULONG>(out.size()), &read);
    if (FAILED(hr)) return Fail(err, "stream Read failed", hr);
    out.resize(read);
    return true;
}

} // namespace xgdecode
