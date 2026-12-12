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

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace xgdecode {
namespace {

int ClampInt(size_t n) {
    return n > static_cast<size_t>(std::numeric_limits<int>::max())
               ? std::numeric_limits<int>::max()
               : static_cast<int>(n);
}

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool IsHexSep(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',' || c == ':' || c == '-' ||
           c == '_' || c == '.';
}

const char* kBase32 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

int Base32Val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a';
    if (c >= '2' && c <= '7') return c - '2' + 26;
    return -1;
}

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// 读一个合法 UTF-8 序列的长度；不合法返回 0
size_t Utf8SeqLen(const uint8_t* p, size_t avail) {
    uint8_t c = p[0];
    if (c < 0x80) return 1;
    size_t need = 0;
    uint32_t cp = 0;
    if ((c & 0xE0) == 0xC0) {
        need = 1;
        cp = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        need = 2;
        cp = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        need = 3;
        cp = c & 0x07;
    } else {
        return 0;
    }
    if (need >= avail) return 0;
    for (size_t i = 1; i <= need; ++i) {
        if ((p[i] & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    if (need == 1 && cp < 0x80) return 0;
    if (need == 2 && cp < 0x800) return 0;
    if (need == 3 && cp < 0x10000) return 0;
    if (cp >= 0xD800 && cp <= 0xDFFF) return 0;
    if (cp > 0x10FFFF) return 0;
    return need + 1;
}

} // namespace

// ---------- 文本 ----------

std::wstring ToWide(const std::string& utf8) {
    if (utf8.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), ClampInt(utf8.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), ClampInt(utf8.size()), &out[0], n);
    return out;
}

std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), ClampInt(text.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), ClampInt(text.size()), &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring AnsiToWide(const std::string& text, unsigned codepage) {
    if (text.empty()) return std::wstring();
    UINT cp = codepage ? static_cast<UINT>(codepage) : CP_ACP;
    int n = MultiByteToWideChar(cp, 0, text.data(), ClampInt(text.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(cp, 0, text.data(), ClampInt(text.size()), &out[0], n);
    return out;
}

std::string WideToAnsi(const std::wstring& text, unsigned codepage) {
    if (text.empty()) return std::string();
    UINT cp = codepage ? static_cast<UINT>(codepage) : CP_ACP;
    int n = WideCharToMultiByte(cp, 0, text.data(), ClampInt(text.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(cp, 0, text.data(), ClampInt(text.size()), &out[0], n, nullptr, nullptr);
    return out;
}

std::string ConvertText(const std::string& text, unsigned fromCodepage, unsigned toCodepage) {
    std::wstring w = AnsiToWide(text, fromCodepage);
    return WideToAnsi(w, toCodepage);
}

bool IsValidUtf8(const void* data, size_t len) {
    auto* p = static_cast<const uint8_t*>(data);
    size_t i = 0;
    while (i < len) {
        size_t n = Utf8SeqLen(p + i, len - i);
        if (!n) return false;
        i += n;
    }
    return true;
}

bool IsValidUtf8(const std::string& text) {
    return IsValidUtf8(text.data(), text.size());
}

std::string SanitizeUtf8(const std::string& text) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(text.data());
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        size_t n = Utf8SeqLen(p + i, text.size() - i);
        if (n) {
            out.append(text, i, n);
            i += n;
        } else {
            out.append("\xEF\xBF\xBD");
            ++i;
        }
    }
    return out;
}

std::string HexEncode(const void* data, size_t len, bool upper, char separator) {
    static const char* kLower = "0123456789abcdef";
    static const char* kUpper = "0123456789ABCDEF";
    const char* tab = upper ? kUpper : kLower;
    auto* p = static_cast<const uint8_t*>(data);
    std::string out;
    out.reserve(len * (separator ? 3 : 2));
    for (size_t i = 0; i < len; ++i) {
        if (i && separator) out.push_back(separator);
        out.push_back(tab[p[i] >> 4]);
        out.push_back(tab[p[i] & 0x0F]);
    }
    return out;
}

std::string HexEncode(const std::vector<uint8_t>& data, bool upper, char separator) {
    return HexEncode(data.data(), data.size(), upper, separator);
}

bool HexDecode(const std::string& text, std::vector<uint8_t>& out) {
    out.clear();
    size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
    if (i + 1 < text.size() && text[i] == '0' && (text[i + 1] == 'x' || text[i + 1] == 'X')) i += 2;

    int hi = -1;
    for (; i < text.size(); ++i) {
        char c = text[i];
        if (IsHexSep(c)) continue;
        int v = HexVal(c);
        if (v < 0) return false;
        if (hi < 0) {
            hi = v;
        } else {
            out.push_back(static_cast<uint8_t>((hi << 4) | v));
            hi = -1;
        }
    }
    return hi < 0;
}

std::string Base32Encode(const void* data, size_t len) {
    auto* p = static_cast<const uint8_t*>(data);
    std::string out;
    out.reserve((len * 8 + 4) / 5 + 8);
    uint32_t buf = 0;
    int bits = 0;
    for (size_t i = 0; i < len; ++i) {
        buf = (buf << 8) | p[i];
        bits += 8;
        while (bits >= 5) {
            out.push_back(kBase32[(buf >> (bits - 5)) & 0x1F]);
            bits -= 5;
        }
    }
    if (bits > 0) out.push_back(kBase32[(buf << (5 - bits)) & 0x1F]);
    while (out.size() % 8) out.push_back('=');
    return out;
}

bool Base32Decode(const std::string& text, std::vector<uint8_t>& out) {
    out.clear();
    uint32_t buf = 0;
    int bits = 0;
    for (char c : text) {
        if (c == '=' || std::isspace(static_cast<unsigned char>(c))) continue;
        int v = Base32Val(c);
        if (v < 0) return false;
        buf = (buf << 5) | static_cast<uint32_t>(v);
        bits += 5;
        if (bits >= 8) {
            out.push_back(static_cast<uint8_t>((buf >> (bits - 8)) & 0xFF));
            bits -= 8;
        }
    }
    // 剩余位必须是 0 填充（否则不是合法 base32）
    if (bits > 0 && (buf & ((1u << bits) - 1)) != 0) return false;
    return true;
}

std::string UrlEncode(const std::string& text, bool spaceAsPlus) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size() * 3);
    for (unsigned char c : text) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ' && spaceAsPlus) {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::string UrlDecode(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == '+') {
            out.push_back(' ');
        } else if (c == '%' && i + 2 < text.size()) {
            int h = HexVal(text[i + 1]), l = HexVal(text[i + 2]);
            if (h >= 0 && l >= 0) {
                out.push_back(static_cast<char>((h << 4) | l));
                i += 2;
            } else {
                out.push_back(c);
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string HtmlEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 16);
    for (char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string HtmlUnescape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        if (text[i] != '&') {
            out.push_back(text[i++]);
            continue;
        }
        size_t semi = text.find(';', i + 1);
        if (semi == std::string::npos || semi - i > 12) {
            out.push_back(text[i++]);
            continue;
        }
        std::string ent = text.substr(i + 1, semi - i - 1);
        uint32_t cp = 0;
        bool ok = true;
        if (ent.size() > 2 && ent[0] == '#' && (ent[1] == 'x' || ent[1] == 'X')) {
            cp = 0;
            for (size_t k = 2; k < ent.size(); ++k) {
                int v = HexVal(ent[k]);
                if (v < 0) {
                    ok = false;
                    break;
                }
                cp = cp * 16 + static_cast<uint32_t>(v);
                if (cp > 0x10FFFF) {
                    ok = false;
                    break;
                }
            }
        } else if (ent.size() > 1 && ent[0] == '#') {
            cp = 0;
            for (size_t k = 1; k < ent.size(); ++k) {
                if (ent[k] < '0' || ent[k] > '9') {
                    ok = false;
                    break;
                }
                cp = cp * 10 + static_cast<uint32_t>(ent[k] - '0');
                if (cp > 0x10FFFF) {
                    ok = false;
                    break;
                }
            }
        } else if (ent == "amp") {
            cp = '&';
        } else if (ent == "lt") {
            cp = '<';
        } else if (ent == "gt") {
            cp = '>';
        } else if (ent == "quot") {
            cp = '"';
        } else if (ent == "apos") {
            cp = '\'';
        } else if (ent == "nbsp") {
            cp = 0xA0;
        } else {
            ok = false;
        }
        if (!ok) {
            out.push_back(text[i++]);
            continue;
        }
        AppendUtf8(out, cp);
        i = semi + 1;
    }
    return out;
}

std::string CEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (unsigned char c : text) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\'': out += "\\'"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20 || c >= 0x7F) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\x%02X", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::string CUnescape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        char c = text[i++];
        if (c != '\\' || i >= text.size()) {
            out.push_back(c);
            continue;
        }
        char e = text[i++];
        switch (e) {
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'a': out.push_back('\a'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'v': out.push_back('\v'); break;
            case '\\': out.push_back('\\'); break;
            case '"': out.push_back('"'); break;
            case '\'': out.push_back('\''); break;
            case 'x': {
                uint32_t v = 0;
                int n = 0;
                while (n < 2 && i < text.size()) {
                    int h = HexVal(text[i]);
                    if (h < 0) break;
                    v = v * 16 + static_cast<uint32_t>(h);
                    ++i;
                    ++n;
                }
                out.push_back(static_cast<char>(v));
                break;
            }
            case 'u':
            case 'U': {
                size_t want = (e == 'u') ? 4 : 8;
                uint32_t v = 0;
                size_t k = 0;
                for (; k < want && i < text.size(); ++k, ++i) {
                    int h = HexVal(text[i]);
                    if (h < 0) break;
                    v = v * 16 + static_cast<uint32_t>(h);
                }
                if (k == 0) {
                    out.push_back('\\');
                    out.push_back(e);
                } else {
                    AppendUtf8(out, v);
                }
                break;
            }
            default:
                if (e >= '0' && e <= '7') {
                    uint32_t v = static_cast<uint32_t>(e - '0');
                    int n = 1;
                    while (n < 3 && i < text.size() && text[i] >= '0' && text[i] <= '7') {
                        v = v * 8 + static_cast<uint32_t>(text[i] - '0');
                        ++i;
                        ++n;
                    }
                    out.push_back(static_cast<char>(v));
                } else {
                    out.push_back(e);
                }
                break;
        }
    }
    return out;
}

// ---------- 二进制 ----------

ByteReader::ByteReader(const void* data, size_t size)
    : p_(static_cast<const uint8_t*>(data)), n_(size) {}

const uint8_t* ByteReader::data() const { return p_; }
size_t ByteReader::size() const { return n_; }
size_t ByteReader::pos() const { return at_; }
size_t ByteReader::remaining() const { return n_ - at_; }

bool ByteReader::Seek(size_t pos) {
    if (pos > n_) return false;
    at_ = pos;
    return true;
}

bool ByteReader::Skip(size_t n) {
    if (n > n_ - at_) return false;
    at_ += n;
    return true;
}

bool ByteReader::U8(uint8_t& v) {
    if (at_ + 1 > n_) return false;
    v = p_[at_++];
    return true;
}

#define XGDECODE_UINT(NAME, T, BYTES, EXPR)                     \
    bool ByteReader::NAME(T& v) {                               \
        if (at_ + BYTES > n_) return false;                     \
        uint64_t x = 0;                                         \
        for (int i = 0; i < BYTES; ++i) x = (x << 8) | p_[at_ + i]; \
        v = static_cast<T>(EXPR);                               \
        at_ += BYTES;                                           \
        return true;                                            \
    }

XGDECODE_UINT(U16Le, uint16_t, 2, (x & 0xFF) << 8 | (x >> 8))
XGDECODE_UINT(U16Be, uint16_t, 2, x)
XGDECODE_UINT(U24Le, uint32_t, 3, (x & 0xFF) << 16 | (((x >> 8) & 0xFF) << 8) | (x >> 16))
XGDECODE_UINT(U24Be, uint32_t, 3, x)
XGDECODE_UINT(U32Le, uint32_t, 4, (x & 0xFF) << 24 | (((x >> 8) & 0xFF) << 16) | (((x >> 16) & 0xFF) << 8) | (x >> 24))
XGDECODE_UINT(U32Be, uint32_t, 4, x)

#undef XGDECODE_UINT

bool ByteReader::U64Le(uint64_t& v) {
    if (at_ + 8 > n_) return false;
    uint64_t x = 0;
    for (int i = 7; i >= 0; --i) x = (x << 8) | p_[at_ + i];
    v = x;
    at_ += 8;
    return true;
}

bool ByteReader::U64Be(uint64_t& v) {
    if (at_ + 8 > n_) return false;
    uint64_t x = 0;
    for (int i = 0; i < 8; ++i) x = (x << 8) | p_[at_ + i];
    v = x;
    at_ += 8;
    return true;
}

bool ByteReader::F32Le(float& v) {
    uint32_t bits = 0;
    if (!U32Le(bits)) return false;
    std::memcpy(&v, &bits, sizeof v);
    return true;
}

bool ByteReader::F64Le(double& v) {
    uint64_t bits = 0;
    if (!U64Le(bits)) return false;
    std::memcpy(&v, &bits, sizeof v);
    return true;
}

bool ByteReader::Bytes(size_t n, const uint8_t** out) {
    if (n > n_ - at_) return false;
    if (out) *out = p_ + at_;
    at_ += n;
    return true;
}

bool ByteReader::Copy(size_t n, std::vector<uint8_t>& out) {
    if (n > n_ - at_) return false;
    out.assign(p_ + at_, p_ + at_ + n);
    at_ += n;
    return true;
}

bool ByteReader::Varint(uint64_t& v) {
    uint64_t out = 0;
    int shift = 0;
    for (int i = 0; i < 10; ++i) {
        uint8_t b = 0;
        if (!U8(b)) return false;
        if (shift == 63 && (b & 0x7F) > 1) return false;
        out |= static_cast<uint64_t>(b & 0x7F) << shift;
        if ((b & 0x80) == 0) {
            v = out;
            return true;
        }
        shift += 7;
    }
    return false;
}

void ByteWriter::U8(uint8_t v) { buf_.push_back(v); }

void ByteWriter::U16Le(uint16_t v) {
    buf_.push_back(static_cast<uint8_t>(v & 0xFF));
    buf_.push_back(static_cast<uint8_t>(v >> 8));
}

void ByteWriter::U16Be(uint16_t v) {
    buf_.push_back(static_cast<uint8_t>(v >> 8));
    buf_.push_back(static_cast<uint8_t>(v & 0xFF));
}

void ByteWriter::U24Le(uint32_t v) {
    buf_.push_back(static_cast<uint8_t>(v & 0xFF));
    buf_.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf_.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
}

void ByteWriter::U24Be(uint32_t v) {
    buf_.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf_.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf_.push_back(static_cast<uint8_t>(v & 0xFF));
}

void ByteWriter::U32Le(uint32_t v) {
    for (int i = 0; i < 4; ++i) buf_.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}

void ByteWriter::U32Be(uint32_t v) {
    for (int i = 3; i >= 0; --i) buf_.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}

void ByteWriter::U64Le(uint64_t v) {
    for (int i = 0; i < 8; ++i) buf_.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}

void ByteWriter::U64Be(uint64_t v) {
    for (int i = 7; i >= 0; --i) buf_.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}

void ByteWriter::Bytes(const void* data, size_t n) {
    auto* p = static_cast<const uint8_t*>(data);
    buf_.insert(buf_.end(), p, p + n);
}

void ByteWriter::Varint(uint64_t v) {
    do {
        uint8_t b = static_cast<uint8_t>(v & 0x7F);
        v >>= 7;
        if (v) b |= 0x80;
        buf_.push_back(b);
    } while (v);
}

const std::vector<uint8_t>& ByteWriter::data() const { return buf_; }
size_t ByteWriter::size() const { return buf_.size(); }
void ByteWriter::Clear() { buf_.clear(); }

BitReader::BitReader(const void* data, size_t size)
    : p_(static_cast<const uint8_t*>(data)), bits_(size * 8) {}

bool BitReader::Bit(bool& v) {
    if (at_ >= bits_) return false;
    v = ((p_[at_ / 8] >> (7 - (at_ % 8))) & 1) != 0;
    ++at_;
    return true;
}

bool BitReader::Bits(unsigned count, uint32_t& v) {
    if (count > 32 || count > bits_ - at_) return false;
    uint32_t out = 0;
    for (unsigned i = 0; i < count; ++i) {
        bool b = false;
        Bit(b);
        out = (out << 1) | (b ? 1u : 0u);
    }
    v = out;
    return true;
}

bool BitReader::SkipBits(size_t count) {
    if (count > bits_ - at_) return false;
    at_ += count;
    return true;
}

size_t BitReader::BitsLeft() const { return bits_ - at_; }
bool BitReader::Aligned() const { return at_ % 8 == 0; }

std::string HexDump(const void* data, size_t len, size_t width, uint64_t base) {
    if (width == 0) width = 16;
    auto* p = static_cast<const uint8_t*>(data);
    std::string out;
    char line[160];
    for (size_t off = 0; off < len; off += width) {
        size_t n = std::min(width, len - off);
        int used = std::snprintf(line, sizeof line, "%08llX  ",
                                 static_cast<unsigned long long>(base + off));
        for (size_t i = 0; i < width; ++i) {
            if (i < n)
                used += std::snprintf(line + used, sizeof line - used, "%02X ", p[off + i]);
            else
                used += std::snprintf(line + used, sizeof line - used, "   ");
            if (i + 1 == width / 2) used += std::snprintf(line + used, sizeof line - used, " ");
        }
        used += std::snprintf(line + used, sizeof line - used, " |");
        for (size_t i = 0; i < n; ++i) {
            unsigned char c = p[off + i];
            line[used++] = (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '.';
        }
        line[used++] = '|';
        line[used++] = '\n';
        line[used] = 0;
        out += line;
    }
    return out;
}

// ---------- 反混淆 ----------

std::vector<uint8_t> XorBytes(const void* data, size_t len, const void* key, size_t keyLen) {
    std::vector<uint8_t> out(static_cast<const uint8_t*>(data),
                             static_cast<const uint8_t*>(data) + len);
    if (keyLen) XorBytesInPlace(out.data(), out.size(), key, keyLen);
    return out;
}

void XorBytesInPlace(void* data, size_t len, const void* key, size_t keyLen) {
    if (!keyLen) return;
    auto* p = static_cast<uint8_t*>(data);
    auto* k = static_cast<const uint8_t*>(key);
    for (size_t i = 0; i < len; ++i) p[i] ^= k[i % keyLen];
}

// XOR 自动猜密钥时用：字母/数字/空格权重高，其它可打印字符只算一点点
double EnglishScore(const uint8_t* p, size_t n) {
    if (!n) return 0.0;
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        uint8_t c = p[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ') {
            sum += 1.0;
        } else if (c == '\t' || c == '\n' || c == '\r' || (c >= 0x20 && c < 0x7F)) {
            sum += 0.35;
        }
    }
    return sum / static_cast<double>(n);
}

bool XorSingleByte(const void* data, size_t len, std::vector<uint8_t>& out, uint8_t& key) {
    if (!len) return false;
    auto* p = static_cast<const uint8_t*>(data);
    double best = -1.0;
    uint8_t bestKey = 0;
    std::vector<uint8_t> tmp(len);
    for (int k = 0; k < 256; ++k) {
        for (size_t i = 0; i < len; ++i) tmp[i] = static_cast<uint8_t>(p[i] ^ k);
        double score = EnglishScore(tmp.data(), tmp.size());
        if (score > best) {
            best = score;
            bestKey = static_cast<uint8_t>(k);
        }
    }
    out.resize(len);
    for (size_t i = 0; i < len; ++i) out[i] = static_cast<uint8_t>(p[i] ^ bestKey);
    key = bestKey;
    return best >= 0.7;
}

std::vector<uint8_t> Rc4(const void* key, size_t keyLen, const void* data, size_t len) {
    std::vector<uint8_t> out;
    if (!keyLen) return out;
    auto* k = static_cast<const uint8_t*>(key);
    uint8_t s[256];
    for (int i = 0; i < 256; ++i) s[i] = static_cast<uint8_t>(i);
    int j = 0;
    for (int i = 0; i < 256; ++i) {
        j = (j + s[i] + k[i % keyLen]) & 0xFF;
        std::swap(s[i], s[j]);
    }
    auto* p = static_cast<const uint8_t*>(data);
    out.resize(len);
    int a = 0, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + 1) & 0xFF;
        b = (b + s[a]) & 0xFF;
        std::swap(s[a], s[b]);
        out[i] = static_cast<uint8_t>(p[i] ^ s[(s[a] + s[b]) & 0xFF]);
    }
    return out;
}

double TextScore(const void* data, size_t len) {
    if (!len) return 0.0;
    auto* p = static_cast<const uint8_t*>(data);
    double sum = 0.0;
    size_t i = 0;
    while (i < len) {
        uint8_t c = p[i];
        if ((c >= 0x20 && c < 0x7F) || c == '\t' || c == '\n' || c == '\r') {
            sum += 1.0;
            ++i;
        } else if (c < 0x20 || c == 0x7F) {
            ++i;
        } else {
            size_t n = Utf8SeqLen(p + i, len - i);
            if (n) {
                sum += 0.7 * static_cast<double>(n);
                i += n;
            } else {
                ++i;
            }
        }
    }
    return sum / static_cast<double>(len);
}

bool LooksLikeText(const void* data, size_t len) {
    return len > 0 && TextScore(data, len) >= 0.6;
}

} // namespace xgdecode
