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

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// XGMEDIA —— 多媒体工具箱（Windows / C++17 / 静态库）
//
// 五块，按需取用：
//   * 文本：UTF-8 / UTF-16 / 任意代码页互转，hex、base32、URL、HTML 实体、C 转义；
//   * 二进制：带边界检查的 ByteReader/ByteWriter、LEB128、MSB 位读、HexDump；
//   * 反混淆：XOR（定长密钥 / 自动猜单字节）、RC4、可打印度打分；
//   * 文件头与图片：按文件头识别图片/视频/音频，读出宽高、时长、声道、编码；
//     图片经 WIC 解码成 RGBA、RGBA 编成 PNG；
//   * 系统音频与媒体：WASAPI 枚举渲染设备、读写音量/静音；SMTC 读取系统当前媒体会话
//     （标题/歌手/专辑/播放状态/进度）并做播放控制。
//
// 刻意不做：视频帧解码（交给 Media Foundation / ffmpeg）。

namespace xgmedia {

// ---------- 文本 ----------

// UTF-8 <-> UTF-16（非法字节按 U+FFFD 处理，不抛异常）
std::wstring ToWide(const std::string& utf8);
std::string ToUtf8(const std::wstring& text);

// 代码页转换；codepage = 0 表示 CP_ACP
std::wstring AnsiToWide(const std::string& text, unsigned codepage = 0);
std::string WideToAnsi(const std::wstring& text, unsigned codepage = 0);
std::string ConvertText(const std::string& text, unsigned fromCodepage, unsigned toCodepage);

bool IsValidUtf8(const void* data, size_t len);
bool IsValidUtf8(const std::string& text);

// 把非法 UTF-8 序列逐个替换成 U+FFFD，其余字节原样保留
std::string SanitizeUtf8(const std::string& text);

// separator = 0 表示不加分隔符；否则每字节之间插入该字符
std::string HexEncode(const void* data, size_t len, bool upper = false, char separator = '\0');
std::string HexEncode(const std::vector<uint8_t>& data, bool upper = false, char separator = '\0');
// 容忍空白与 `, : - _` 分隔符，允许开头的 0x；长度必须凑成整字节
bool HexDecode(const std::string& text, std::vector<uint8_t>& out);

// RFC 4648 base32（大写字母表，带 `=` 填充）；解码大小写不敏感、忽略空白与填充
std::string Base32Encode(const void* data, size_t len);
bool Base32Decode(const std::string& text, std::vector<uint8_t>& out);

// application/x-www-form-urlencoded；只保留 A-Za-z0-9-_.~
std::string UrlEncode(const std::string& text, bool spaceAsPlus = false);
std::string UrlDecode(const std::string& text);

std::string HtmlEscape(const std::string& text);
std::string HtmlUnescape(const std::string& text);

// C 字符串转义：\\ \" \n \r \t 与不可打印字节的 \xNN
std::string CEscape(const std::string& text);
// 认 \n \r \t \a \b \f \v \\ \" \' \0 \xNN \NNN(八进制) \uXXXX \UXXXXXXXX
std::string CUnescape(const std::string& text);

// ---------- 二进制 ----------

class ByteReader {
public:
    ByteReader(const void* data, size_t size);

    const uint8_t* data() const;
    size_t size() const;
    size_t pos() const;
    size_t remaining() const;

    bool Seek(size_t pos);
    bool Skip(size_t n);

    bool U8(uint8_t& v);
    bool U16Le(uint16_t& v);
    bool U16Be(uint16_t& v);
    bool U24Le(uint32_t& v);
    bool U24Be(uint32_t& v);
    bool U32Le(uint32_t& v);
    bool U32Be(uint32_t& v);
    bool U64Le(uint64_t& v);
    bool U64Be(uint64_t& v);
    bool F32Le(float& v);
    bool F64Le(double& v);

    // 零拷贝取一段；越界返回 false
    bool Bytes(size_t n, const uint8_t** out);
    bool Copy(size_t n, std::vector<uint8_t>& out);

    // LEB128，最多 10 字节；溢出或越界返回 false
    bool Varint(uint64_t& v);

private:
    const uint8_t* p_ = nullptr;
    size_t n_ = 0;
    size_t at_ = 0;
};

class ByteWriter {
public:
    void U8(uint8_t v);
    void U16Le(uint16_t v);
    void U16Be(uint16_t v);
    void U24Le(uint32_t v);
    void U24Be(uint32_t v);
    void U32Le(uint32_t v);
    void U32Be(uint32_t v);
    void U64Le(uint64_t v);
    void U64Be(uint64_t v);
    void Bytes(const void* data, size_t n);
    void Varint(uint64_t v);

    const std::vector<uint8_t>& data() const;
    size_t size() const;
    void Clear();

private:
    std::vector<uint8_t> buf_;
};

// 高位在前（网络序）的位读取
class BitReader {
public:
    BitReader(const void* data, size_t size);

    bool Bit(bool& v);
    bool Bits(unsigned count, uint32_t& v);   // count <= 32
    bool SkipBits(size_t count);

    size_t BitsLeft() const;
    bool Aligned() const;

private:
    const uint8_t* p_ = nullptr;
    size_t bits_ = 0;
    size_t at_ = 0;
};

// 16 字节一行，带偏移、十六进制与 ASCII
std::string HexDump(const void* data, size_t len, size_t width = 16, uint64_t base = 0);

// ---------- 反混淆 ----------

std::vector<uint8_t> XorBytes(const void* data, size_t len, const void* key, size_t keyLen);
void XorBytesInPlace(void* data, size_t len, const void* key, size_t keyLen);

// 试 256 个单字节密钥，按可打印度挑最好的；分数低于 0.75 时返回 false
bool XorSingleByte(const void* data, size_t len, std::vector<uint8_t>& out, uint8_t& key);

std::vector<uint8_t> Rc4(const void* key, size_t keyLen, const void* data, size_t len);

// 0..1：可打印 ASCII 与合法 UTF-8 越多越接近 1
double TextScore(const void* data, size_t len);
bool LooksLikeText(const void* data, size_t len);

// ---------- 文件头与图片 ----------

enum class MediaKind {
    Unknown,
    Image,
    Video,
    Audio,
};

struct MediaInfo {
    MediaKind kind = MediaKind::Unknown;
    std::string format;       // png / jpeg / gif / bmp / webp / tiff / ico / mp4 / mkv / avi / flv / mp3 / wav / flac / ogg ...
    int width = 0;
    int height = 0;
    double durationMs = 0.0;  // 拿不到就是 0
    int channels = 0;
    int sampleRate = 0;
    int bitDepth = 0;
    bool hasAlpha = false;
    std::string codec;        // avc1 / hvc1 / vp09 / av01 / V_VP9 / aac ...
};

// 只看头部（MP4 的 moov 在尾部时会自动找）
bool ProbeMedia(const void* data, size_t len, MediaInfo& info);
bool ProbeMediaFile(const std::wstring& path, MediaInfo& info, std::string* err = nullptr);

struct Image {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;   // width * height * 4
};

// 经 WIC 解码成 RGBA；maxDim > 0 时按比例缩到最长边不超过它
bool DecodeImage(const void* data, size_t len, Image& out, int maxDim = 0, std::string* err = nullptr);
bool DecodeImageFile(const std::wstring& path, Image& out, int maxDim = 0, std::string* err = nullptr);

// RGBA -> PNG（WIC 编码）
bool EncodePng(const Image& image, std::vector<uint8_t>& out, std::string* err = nullptr);

// ---------- 音频（WASAPI） ----------

struct AudioDevice {
    std::wstring id;        // IMMDevice id（设备实例路径）
    std::wstring name;      // 友好名称
    bool isDefault = false; // 是否是默认渲染设备
    bool muted = false;
    float volume = 0.0f;    // 0..1
};

// 枚举当前活动的渲染（播放）设备，默认设备排在前面并带 isDefault。
// 机器没有音频输出设备时成功返回空列表。
bool ListAudioDevices(std::vector<AudioDevice>& out, std::string* err = nullptr);
bool GetDefaultAudioDevice(AudioDevice& out, std::string* err = nullptr);

// deviceId 传空字符串表示默认渲染设备。
bool GetAudioVolume(const std::wstring& deviceId, float& level, bool* muted = nullptr,
                    std::string* err = nullptr);
bool SetAudioVolume(const std::wstring& deviceId, float level, std::string* err = nullptr);
bool SetAudioMuted(const std::wstring& deviceId, bool muted, std::string* err = nullptr);

// ---------- 系统媒体会话（SMTC） ----------

enum class PlaybackState {
    Closed = 0,
    Changing = 1,
    Stopped = 2,
    Playing = 3,
    Paused = 4,
    Unknown = -1,
};

struct MediaSessionInfo {
    bool valid = false;          // 当前有媒体会话
    std::wstring sourceApp;      // 源应用 AUMID
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    PlaybackState state = PlaybackState::Unknown;
    int64_t positionMs = 0;      // 当前播放位置
    int64_t durationMs = 0;      // 总时长（拿不到为 0）
    bool canPlay = false;
    bool canPause = false;
    bool canNext = false;
    bool canPrevious = false;
    bool canTogglePlayPause = false;
};

// 读取系统当前媒体会话（Windows.Media.Control，WinRT 原生 ABI 调用，不依赖 C++/WinRT）。
// 没有会话时返回 true 且 valid=false；系统不支持 SMTC 时返回 false，err 带原因。
bool GetCurrentMedia(MediaSessionInfo& out, std::string* err = nullptr);

// 当前媒体会话的封面缩略图（RGBA 顶朝下，可缩放）与 PNG 编码；无会话或无封面返回 false。
bool GetCurrentMediaThumbnail(Image& out, int maxDim = 256, std::string* err = nullptr);
bool GetCurrentMediaCoverPng(std::vector<uint8_t>& out, int maxDim = 512,
                             std::string* err = nullptr);

enum class MediaCommand {
    TogglePlayPause,
    Play,
    Pause,
    Next,
    Previous,
};

// 向当前媒体会话发控制命令；会话不存在或命令被拒绝返回 false。
bool MediaControl(MediaCommand cmd, std::string* err = nullptr);

} // namespace xgmedia