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
#include <shellapi.h>
#include <shlobj.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace xgsystem {
namespace {

std::string WinError(const char* what) {
    return std::string(what) + " (" + std::to_string(static_cast<unsigned long>(GetLastError())) +
           ")";
}

bool OpenClipboardRetry(std::string* err, const char* what) {
    for (int i = 0; i < 20; ++i) {
        if (OpenClipboard(nullptr)) return true;
        Sleep(5);
    }
    if (err) *err = WinError(what);
    return false;
}

void SetErr(std::string* err, const std::string& msg) {
    if (err) *err = msg;
}

} // namespace

bool SetClipboardText(const std::wstring& text, std::string* err) {
    if (err) err->clear();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem) {
        SetErr(err, WinError("global alloc failed"));
        return false;
    }
    void* dst = GlobalLock(mem);
    if (!dst) {
        GlobalFree(mem);
        SetErr(err, WinError("global lock failed"));
        return false;
    }
    std::memcpy(dst, text.c_str(), bytes);
    GlobalUnlock(mem);

    if (!OpenClipboardRetry(err, "open clipboard failed")) {
        GlobalFree(mem);
        return false;
    }
    bool ok = false;
    if (!EmptyClipboard()) {
        SetErr(err, WinError("empty clipboard failed"));
    } else if (!SetClipboardData(CF_UNICODETEXT, mem)) {
        SetErr(err, WinError("set clipboard data failed"));
    } else {
        mem = nullptr;  // 系统接管
        ok = true;
    }
    CloseClipboard();
    if (mem) GlobalFree(mem);
    return ok;
}

bool GetClipboardText(std::wstring& out, std::string* err) {
    out.clear();
    if (err) err->clear();
    if (!OpenClipboardRetry(err, "open clipboard failed")) return false;
    bool ok = false;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        SetErr(err, "clipboard has no text");
    } else {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        if (!h) {
            SetErr(err, WinError("get clipboard data failed"));
        } else {
            const auto* p = static_cast<const wchar_t*>(GlobalLock(h));
            if (!p) {
                SetErr(err, WinError("global lock failed"));
            } else {
                const SIZE_T cap = GlobalSize(h) / sizeof(wchar_t);
                size_t n = 0;
                while (n < cap && p[n] != L'\0') ++n;
                out.assign(p, n);
                GlobalUnlock(h);
                ok = true;
            }
        }
    }
    CloseClipboard();
    return ok;
}

bool SetClipboardImage(const ClipboardImage& image, std::string* err) {
    if (err) err->clear();
    if (image.width <= 0 || image.height <= 0 ||
        image.rgba.size() != static_cast<size_t>(image.width) * image.height * 4) {
        SetErr(err, "invalid image (width/height/rgba size mismatch)");
        return false;
    }
    const size_t pixels = static_cast<size_t>(image.width) * image.height * 4;
    const size_t total = sizeof(BITMAPV5HEADER) + pixels;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, total);
    if (!mem) {
        SetErr(err, WinError("global alloc failed"));
        return false;
    }
    auto* base = static_cast<uint8_t*>(GlobalLock(mem));
    if (!base) {
        GlobalFree(mem);
        SetErr(err, WinError("global lock failed"));
        return false;
    }

    BITMAPV5HEADER hdr{};
    hdr.bV5Size = sizeof(BITMAPV5HEADER);
    hdr.bV5Width = image.width;
    hdr.bV5Height = image.height;  // 正数：底朝上
    hdr.bV5Planes = 1;
    hdr.bV5BitCount = 32;
    hdr.bV5Compression = BI_BITFIELDS;
    hdr.bV5SizeImage = static_cast<DWORD>(pixels);
    hdr.bV5RedMask = 0x00FF0000;
    hdr.bV5GreenMask = 0x0000FF00;
    hdr.bV5BlueMask = 0x000000FF;
    hdr.bV5AlphaMask = 0xFF000000;
    hdr.bV5CSType = 0x57696E20;  // "Win "（LCS_WINDOWS_COLOR_SPACE）
    hdr.bV5Intent = LCS_GM_IMAGES;
    std::memcpy(base, &hdr, sizeof hdr);

    uint8_t* dst = base + sizeof hdr;
    for (int y = image.height - 1; y >= 0; --y) {
        const uint8_t* src = image.rgba.data() + static_cast<size_t>(y) * image.width * 4;
        for (int x = 0; x < image.width; ++x) {
            dst[0] = src[2];
            dst[1] = src[1];
            dst[2] = src[0];
            dst[3] = src[3];
            dst += 4;
            src += 4;
        }
    }
    GlobalUnlock(mem);

    if (!OpenClipboardRetry(err, "open clipboard failed")) {
        GlobalFree(mem);
        return false;
    }
    bool ok = false;
    if (!EmptyClipboard()) {
        SetErr(err, WinError("empty clipboard failed"));
    } else if (!SetClipboardData(CF_DIBV5, mem)) {
        SetErr(err, WinError("set clipboard data failed"));
    } else {
        mem = nullptr;
        ok = true;
    }
    CloseClipboard();
    if (mem) GlobalFree(mem);
    return ok;
}

bool GetClipboardImage(ClipboardImage& out, std::string* err) {
    out = ClipboardImage{};
    if (err) err->clear();
    if (!OpenClipboardRetry(err, "open clipboard failed")) return false;

    bool ok = false;
    UINT fmt = 0;
    if (IsClipboardFormatAvailable(CF_DIBV5)) {
        fmt = CF_DIBV5;
    } else if (IsClipboardFormatAvailable(CF_DIB)) {
        fmt = CF_DIB;
    }
    if (fmt == 0) {
        SetErr(err, "clipboard has no image");
        CloseClipboard();
        return false;
    }

    HANDLE h = GetClipboardData(fmt);
    if (!h) {
        SetErr(err, WinError("get clipboard data failed"));
    } else {
        const SIZE_T memSize = GlobalSize(h);
        const auto* data = static_cast<const uint8_t*>(GlobalLock(h));
        if (!data) {
            SetErr(err, WinError("global lock failed"));
        } else if (memSize < sizeof(BITMAPINFOHEADER)) {
            SetErr(err, "clipboard image header truncated");
        } else {
            BITMAPINFOHEADER bi{};
            std::memcpy(&bi, data, sizeof bi);
            const int width = static_cast<int>(bi.biWidth);
            const int rawHeight = static_cast<int>(bi.biHeight);
            const int height = rawHeight < 0 ? -rawHeight : rawHeight;
            const bool topDown = rawHeight < 0;
            const uint16_t bpp = bi.biBitCount;
            const DWORD compression = bi.biCompression;
            const size_t headerSize = bi.biSize;

            if (width <= 0 || height <= 0 || headerSize < sizeof(BITMAPINFOHEADER) ||
                headerSize > memSize) {
                SetErr(err, "invalid clipboard image header");
            } else if (!((bpp == 32) || (bpp == 24)) ||
                       !((compression == BI_RGB) || (bpp == 32 && compression == BI_BITFIELDS))) {
                SetErr(err, "unsupported clipboard image pixel format");
            } else {
                const size_t stride =
                    bpp == 32 ? static_cast<size_t>(width) * 4
                              : ((static_cast<size_t>(width) * 3 + 3) & ~static_cast<size_t>(3));
                // 40 字节头 + BI_BITFIELDS 时掩码紧跟在头后面；V4/V5 的掩码已经在头里
                size_t pixOffset = headerSize;
                if (bpp == 32 && compression == BI_BITFIELDS &&
                    headerSize < sizeof(BITMAPV4HEADER)) {
                    pixOffset += 12;
                }
                if (pixOffset > memSize || stride * static_cast<size_t>(height) > memSize - pixOffset) {
                    SetErr(err, "clipboard image pixel data truncated");
                } else {
                    ClipboardImage img;
                    img.width = width;
                    img.height = height;
                    img.rgba.resize(static_cast<size_t>(width) * height * 4);
                    bool anyAlpha = false;
                    for (int y = 0; y < height; ++y) {
                        const int srcRow = topDown ? y : (height - 1 - y);
                        const uint8_t* row = data + pixOffset + static_cast<size_t>(srcRow) * stride;
                        uint8_t* dstRow = img.rgba.data() + static_cast<size_t>(y) * width * 4;
                        for (int x = 0; x < width; ++x) {
                            const uint8_t* px = row + static_cast<size_t>(x) * (bpp / 8);
                            dstRow[x * 4 + 0] = px[2];
                            dstRow[x * 4 + 1] = px[1];
                            dstRow[x * 4 + 2] = px[0];
                            const uint8_t a = bpp == 32 ? px[3] : 255;
                            dstRow[x * 4 + 3] = a;
                            if (a != 0) anyAlpha = true;
                        }
                    }
                    if (bpp == 32 && !anyAlpha) {
                        // 很多程序写 CF_DIB 时 alpha 全 0，当成不透明
                        for (size_t i = 3; i < img.rgba.size(); i += 4) img.rgba[i] = 255;
                    }
                    out = std::move(img);
                    ok = true;
                }
            }
        }
        GlobalUnlock(h);
    }
    CloseClipboard();
    return ok;
}

bool SetClipboardFiles(const std::vector<std::wstring>& paths, std::string* err) {
    if (err) err->clear();
    if (paths.empty()) {
        SetErr(err, "no files");
        return false;
    }
    std::vector<wchar_t> list;
    for (const auto& p : paths) {
        if (p.empty()) continue;
        list.insert(list.end(), p.begin(), p.end());
        list.push_back(L'\0');
    }
    if (list.empty()) {
        SetErr(err, "no valid paths");
        return false;
    }
    list.push_back(L'\0');

    const size_t bytes = sizeof(DROPFILES) + list.size() * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!mem) {
        SetErr(err, WinError("global alloc failed"));
        return false;
    }
    auto* base = static_cast<uint8_t*>(GlobalLock(mem));
    if (!base) {
        GlobalFree(mem);
        SetErr(err, WinError("global lock failed"));
        return false;
    }
    auto* df = reinterpret_cast<DROPFILES*>(base);
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    std::memcpy(base + sizeof(DROPFILES), list.data(), list.size() * sizeof(wchar_t));
    GlobalUnlock(mem);

    if (!OpenClipboardRetry(err, "open clipboard failed")) {
        GlobalFree(mem);
        return false;
    }
    bool ok = false;
    if (!EmptyClipboard()) {
        SetErr(err, WinError("empty clipboard failed"));
    } else if (!SetClipboardData(CF_HDROP, mem)) {
        SetErr(err, WinError("set clipboard data failed"));
    } else {
        mem = nullptr;
        ok = true;
    }
    CloseClipboard();
    if (mem) GlobalFree(mem);
    return ok;
}

bool GetClipboardFiles(std::vector<std::wstring>& out, std::string* err) {
    out.clear();
    if (err) err->clear();
    if (!OpenClipboardRetry(err, "open clipboard failed")) return false;
    bool ok = false;
    if (!IsClipboardFormatAvailable(CF_HDROP)) {
        SetErr(err, "clipboard has no files");
    } else {
        HANDLE h = GetClipboardData(CF_HDROP);
        HDROP drop = static_cast<HDROP>(h);
        if (!drop) {
            SetErr(err, WinError("get clipboard data failed"));
        } else {
            const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            if (count == 0) {
                SetErr(err, "clipboard file list is empty");
            } else {
                out.reserve(count);
                for (UINT i = 0; i < count; ++i) {
                    const UINT len = DragQueryFileW(drop, i, nullptr, 0);
                    std::wstring path(len, L'\0');
                    if (len > 0) DragQueryFileW(drop, i, &path[0], len + 1);
                    out.push_back(std::move(path));
                }
                ok = true;
            }
        }
    }
    CloseClipboard();
    return ok;
}

bool ClearClipboard(std::string* err) {
    if (err) err->clear();
    if (!OpenClipboardRetry(err, "open clipboard failed")) return false;
    const BOOL ok = EmptyClipboard();
    if (!ok) SetErr(err, WinError("empty clipboard failed"));
    CloseClipboard();
    return ok != FALSE;
}

// ---------------- ClipboardWatcher ----------------

namespace {

constexpr wchar_t kClipWindowClass[] = L"XGSystem.ClipboardWatcher";
constexpr UINT_PTR kClipTimer = 1;
constexpr UINT kClipDebounceMs = 100;
constexpr UINT kClipStopMessage = WM_APP + 0x6E;

} // namespace

struct ClipboardWatcher::Impl {
    std::thread thread;
    std::mutex mu;
    std::condition_variable cv;
    HWND hwnd = nullptr;
    bool ready = false;
    std::atomic<bool> running{false};
    std::function<void()> callback;

    ~Impl() { Stop(); }

    void Stop() {
        if (thread.joinable()) {
            HWND w = nullptr;
            {
                std::lock_guard<std::mutex> lk(mu);
                w = hwnd;
            }
            if (w) PostMessageW(w, kClipStopMessage, 0, 0);
            thread.join();
        }
        running = false;
    }

    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_CLIPBOARDUPDATE: {
            SetTimer(hwnd, kClipTimer, kClipDebounceMs, nullptr);
            return 0;
        }
        case WM_TIMER: {
            if (wp == kClipTimer) {
                KillTimer(hwnd, kClipTimer);
                if (self && self->callback) self->callback();
            }
            return 0;
        }
        case kClipStopMessage: {
            RemoveClipboardFormatListener(hwnd);
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY: {
            if (self) self->hwnd = nullptr;
            PostQuitMessage(0);
            return 0;
        }
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
    }

    void Run() {
        HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = &Impl::Proc;
        wc.hInstance = instance;
        wc.lpszClassName = kClipWindowClass;
        RegisterClassExW(&wc);

        // 不显示的顶层窗口即可；消息专用窗口（HWND_MESSAGE）收不到部分通知
        HWND w = CreateWindowExW(0, kClipWindowClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                 instance, this);
        if (w) AddClipboardFormatListener(w);
        running = true;
        {
            std::lock_guard<std::mutex> lk(mu);
            hwnd = w;
            ready = true;
        }
        cv.notify_all();
        if (!w) {
            running = false;
            return;
        }

        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        running = false;
    }
};

ClipboardWatcher::ClipboardWatcher() noexcept : impl_(new Impl()) {}
ClipboardWatcher::~ClipboardWatcher() { Stop(); }

bool ClipboardWatcher::Start(std::function<void()> onChange) {
    Stop();
    if (!onChange) return false;
    impl_.reset(new Impl());
    impl_->callback = std::move(onChange);
    impl_->thread = std::thread([this] { impl_->Run(); });

    std::unique_lock<std::mutex> lk(impl_->mu);
    impl_->cv.wait_for(lk, std::chrono::seconds(3), [this] { return impl_->ready; });
    return impl_->hwnd != nullptr;
}

void ClipboardWatcher::Stop() {
    if (!impl_) return;
    impl_->Stop();
    impl_.reset();
}

bool ClipboardWatcher::Running() const { return impl_ && impl_->running.load(); }

} // namespace xgsystem