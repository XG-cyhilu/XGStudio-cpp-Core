# XGDECODE

解码工具箱，四层互不依赖：

| 层 | 能干什么 |
|---|---|
| 文本 | UTF-8 / UTF-16 / 任意代码页互转；hex、base32、URL、HTML 实体、C 转义；UTF-8 校验与修复 |
| 二进制 | 带边界检查的 `ByteReader` / `ByteWriter`、LEB128、MSB 位读、`HexDump` |
| 反混淆 | XOR（定长密钥 / 自动猜单字节）、RC4、可打印度打分 |
| 媒体 | 按文件头识别图片/视频/音频并读宽高、时长、声道、采样率、编码；图片经 WIC 解码成 RGBA、可缩放，也能把 RGBA 编成 PNG |

```cpp
#include <xgdecode/xgdecode.h>

std::wstring w = xgdecode::ToWide(u8"中文 🙂");
std::string hex = xgdecode::HexEncode(bytes, /*upper=*/true, ' ');
bool ok = xgdecode::HexDecode("0x41 42:43", out);

xgdecode::MediaInfo info;
xgdecode::ProbeMediaFile(L"D:\\a.mp4", info);   // format/width/height/durationMs/codec

xgdecode::Image img;
xgdecode::DecodeImage(pngBytes, pngSize, img, /*maxDim=*/512);
```

## 媒体探测能读到什么

| 格式 | 读出的字段 |
|---|---|
| PNG / GIF / BMP / WebP / TIFF / ICO | 宽高、位深、是否带 alpha |
| JPEG | 宽高、精度（扫 SOF 段） |
| MP4 / MOV | 宽高（tkhd）、时长（mvhd）、首个 sample entry 的编码（avc1/hvc1/vp09/av01/mp4a…） |
| MKV / WebM | 宽高、时长（Info/Duration × TimecodeScale）、CodecID、音频声道/采样率 |
| AVI | 宽高、时长（avih 的每帧微秒 × 帧数）、视频 fourcc |
| FLV | 有无音/视频轨、onMetaData 里的 width/height/duration |
| MP3 | 采样率、声道、码率（时长按码率估算，VBR 会偏） |
| WAV | 声道、采样率、位深、时长（data 大小 / byteRate） |
| FLAC | 声道、采样率、位深、时长（STREAMINFO 的总采样数） |
| OGG | Vorbis / Opus 的声道与采样率（时长不读，要扫尾页 granule） |

`ProbeMediaFile` 先读头部 8 MB；MP4 的 `moov` 在尾部时会再读最后 16 MB 并就地找 `moov`。
网络流或超长文件请自己切一段头部再调 `ProbeMedia`。

## 图片解码 / 编码

- 解码走 Windows Imaging Component（WIC），支持系统装了解码器的所有格式（PNG/JPEG/GIF/BMP/TIFF/WebP/HEIF…）。
- 统一转成 `32bppRGBA`；`maxDim > 0` 时按最长边等比缩放（`WICBitmapInterpolationModeFant`）。
- `EncodePng` 只写 32bpp PNG，适合截图、缩略图、测试素材。
- WIC 需要 COM：函数内部会 `CoInitializeEx(COINIT_APARTMENTTHREADED)`，线程已经初始化过就直接用，
  调用方不需要额外准备。

## 边界

- 视频**只解析容器头**，不解码帧。要抽帧/转码请走 Media Foundation 或 ffmpeg，这里不重复造。
- AVIF/HEIC 只按 `ftyp` 认出来，宽高需要解析 `ispe`，暂未做。
- MP3 没有逐帧累计，时长是「剩余字节 × 8 / 码率」的估算。
- 文本转换失败时不抛异常：非法 UTF-8 交给系统按 U+FFFD 处理，`SanitizeUtf8` 则是自己逐字节修。
- `HexDecode` 只容忍空白与 `, : - _ .`，别的一律判非法，避免把日志里的杂字符悄悄吃掉。

## 构建与测试

```powershell
cmake -S . -B build -A x64 -DCPPLOCLIB_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release -R xgt_decode --output-on-failure
```

`xgt_decode` 覆盖：UTF-8 往返/非法序列/修复、hex/base32/URL/HTML/C 转义、ByteReader/Writer/varint/位读、
XOR 自动猜密钥与 RC4 标准向量、十余种媒体头的宽高与时长、WIC 的 PNG 编码→探测→解码→缩放→文件解码。
全部在本机内存/临时目录完成，不出网。
