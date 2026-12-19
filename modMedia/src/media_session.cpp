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

// 直接按 WinRT 原生 ABI 调 Windows.Media.Control（不依赖 C++/WinRT 头），
// 这样 MinGW-w64 也能编译；WinRT 调用放在临时 MTA 线程里，避免调用方线程的套间问题。

#include "xgmedia/xgmedia.h"

#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <shcore.h>

// MinGW 的 shcore.h 把该声明放在 NTDDI_VERSION >= WIN8 条件里，而默认未定义。
extern "C" HRESULT WINAPI CreateStreamOverRandomAccessStream(IUnknown* randomAccessStream, REFIID riid,
                                                             void** ppv);

#include <objbase.h>
#include <string>
#include <thread>
#include <vector>

namespace xgmedia {

// 这些 COM 接口必须放在具名命名空间里：匿名命名空间中的抽象类会被 GCC
// 视为“不可能有派生类”，从而把虚调用优化成 __cxa_pure_virtual。
namespace detail {

const IID kIidManagerStatics = {
    0x2050C4EE, 0x11A0, 0x57DE, {0xAE, 0xD7, 0xC9, 0x7C, 0x70, 0x33, 0x82, 0x45}};

struct IInspectableAbi : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetIids(ULONG* count, IID** iids) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HSTRING* name) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTrustLevel(INT32* level) = 0;
};

struct IAsyncInfoAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_Id(UINT32* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(INT32* status) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ErrorCode(HRESULT* error) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

struct IAsyncOperationAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(void* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(void** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(void* result) = 0;
};

struct ITimelineAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_StartTime(int64_t* v) = 0;   // idx 6
    virtual HRESULT STDMETHODCALLTYPE get_EndTime(int64_t* v) = 0;     // idx 7
    virtual HRESULT STDMETHODCALLTYPE get_MinSeekTime(int64_t* v) = 0; // idx 8
    virtual HRESULT STDMETHODCALLTYPE get_MaxSeekTime(int64_t* v) = 0; // idx 9
    virtual HRESULT STDMETHODCALLTYPE get_Position(int64_t* v) = 0;    // idx 10
};

struct IControlsAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_IsPlayEnabled(bool* v) = 0;              // idx 6
    virtual HRESULT STDMETHODCALLTYPE get_IsPauseEnabled(bool* v) = 0;             // idx 7
    virtual HRESULT STDMETHODCALLTYPE get_IsStopEnabled(bool* v) = 0;              // idx 8
    virtual HRESULT STDMETHODCALLTYPE get_IsRecordEnabled(bool* v) = 0;            // idx 9
    virtual HRESULT STDMETHODCALLTYPE get_IsFastForwardEnabled(bool* v) = 0;       // idx 10
    virtual HRESULT STDMETHODCALLTYPE get_IsRewindEnabled(bool* v) = 0;            // idx 11
    virtual HRESULT STDMETHODCALLTYPE get_IsNextEnabled(bool* v) = 0;              // idx 12
    virtual HRESULT STDMETHODCALLTYPE get_IsPreviousEnabled(bool* v) = 0;          // idx 13
    virtual HRESULT STDMETHODCALLTYPE get_IsChannelUpEnabled(bool* v) = 0;         // idx 14
    virtual HRESULT STDMETHODCALLTYPE get_IsChannelDownEnabled(bool* v) = 0;       // idx 15
    virtual HRESULT STDMETHODCALLTYPE get_IsPlayPauseToggleEnabled(bool* v) = 0;   // idx 16
};

struct IPlaybackInfoAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_Controls(IControlsAbi** out) = 0; // idx 6
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackStatus(INT32* status) = 0; // idx 7
};

struct IRandomAccessStreamReferenceAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE OpenReadAsync(IAsyncOperationAbi** op) = 0; // idx 6
};

struct IMediaPropsAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_Title(HSTRING* v) = 0;           // idx 6
    virtual HRESULT STDMETHODCALLTYPE get_Subtitle(HSTRING* v) = 0;        // idx 7
    virtual HRESULT STDMETHODCALLTYPE get_AlbumArtist(HSTRING* v) = 0;     // idx 8
    virtual HRESULT STDMETHODCALLTYPE get_Artist(HSTRING* v) = 0;          // idx 9
    virtual HRESULT STDMETHODCALLTYPE get_AlbumTitle(HSTRING* v) = 0;      // idx 10
    virtual HRESULT STDMETHODCALLTYPE get_Thumbnail(IRandomAccessStreamReferenceAbi** v) = 0; // idx 11
};

struct ISessionAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_SourceAppUserModelId(HSTRING* v) = 0;          // idx 6
    virtual HRESULT STDMETHODCALLTYPE TryGetMediaPropertiesAsync(IAsyncOperationAbi** op) = 0; // idx 7
    virtual HRESULT STDMETHODCALLTYPE GetTimelineProperties(ITimelineAbi** out) = 0;     // idx 8
    virtual HRESULT STDMETHODCALLTYPE GetPlaybackInfo(IPlaybackInfoAbi** out) = 0;       // idx 9
    virtual HRESULT STDMETHODCALLTYPE TryPlayAsync(IAsyncOperationAbi** op) = 0;         // idx 10
    virtual HRESULT STDMETHODCALLTYPE TryPauseAsync(IAsyncOperationAbi** op) = 0;        // idx 11
    virtual HRESULT STDMETHODCALLTYPE TryStopAsync(IAsyncOperationAbi** op) = 0;         // idx 12
    virtual HRESULT STDMETHODCALLTYPE TryRecordAsync(IAsyncOperationAbi** op) = 0;       // idx 13
    virtual HRESULT STDMETHODCALLTYPE TryFastForwardAsync(IAsyncOperationAbi** op) = 0;  // idx 14
    virtual HRESULT STDMETHODCALLTYPE TryRewindAsync(IAsyncOperationAbi** op) = 0;       // idx 15
    virtual HRESULT STDMETHODCALLTYPE TrySkipNextAsync(IAsyncOperationAbi** op) = 0;     // idx 16
    virtual HRESULT STDMETHODCALLTYPE TrySkipPreviousAsync(IAsyncOperationAbi** op) = 0; // idx 17
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelUpAsync(IAsyncOperationAbi** op) = 0;   // 18
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelDownAsync(IAsyncOperationAbi** op) = 0; // 19
    virtual HRESULT STDMETHODCALLTYPE TryTogglePlayPauseAsync(IAsyncOperationAbi** op) = 0;   // 20
};

struct IManagerAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSession(ISessionAbi** out) = 0; // idx 6
};

struct IManagerStaticsAbi : IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE RequestAsync(IAsyncOperationAbi** out) = 0; // idx 6
};

} // namespace detail

namespace {

using namespace detail;

template <typename T>
void Release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

std::wstring TakeString(HSTRING h) {
    if (!h) return std::wstring();
    UINT32 len = 0;
    const wchar_t* p = WindowsGetStringRawBuffer(h, &len);
    std::wstring out(p ? p : L"", len);
    WindowsDeleteString(h);
    return out;
}

bool GetPropString(IMediaPropsAbi* props, int which, std::wstring& out) {
    HSTRING h = nullptr;
    HRESULT hr = E_FAIL;
    switch (which) {
    case 0:
        hr = props->get_Title(&h);
        break;
    case 1:
        hr = props->get_Artist(&h);
        break;
    case 2:
        hr = props->get_AlbumTitle(&h);
        break;
    default:
        break;
    }
    if (FAILED(hr)) return false;
    out = TakeString(h);
    return true;
}

// 轮询等待 IAsyncOperation 完成（Completed=1）。
bool WaitAsync(IAsyncOperationAbi* op, int timeoutMs = 3000) {
    if (!op) return false;
    // WinRT 泛型接口 IAsyncOperation<T> 和 IAsyncInfo 是两个独立接口指针，
    // 状态要从 QI 出来的 IAsyncInfo 上读。
    static const IID kIidAsyncInfo = {
        0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
    IAsyncInfoAbi* info = nullptr;
    if (FAILED(op->QueryInterface(kIidAsyncInfo, reinterpret_cast<void**>(&info))) || !info) {
        return false;
    }
    bool done = false;
    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
    for (;;) {
        INT32 status = -1;
        if (FAILED(info->get_Status(&status))) break;
        if (status == 1) {  // Completed
            done = true;
            break;
        }
        if (status == 2 || status == 3) break;  // Canceled / Error
        if (GetTickCount64() >= deadline) break;
        Sleep(1);
    }
    info->Release();
    return done;
}

bool OpenManager(IManagerAbi** manager, std::string* err) {
    HSTRING cls = nullptr;
    const wchar_t* name = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
    if (FAILED(WindowsCreateString(name, static_cast<UINT32>(wcslen(name)), &cls))) {
        if (err) *err = "create winrt class string failed";
        return false;
    }
    IManagerStaticsAbi* factory = nullptr;
    const HRESULT hr =
        RoGetActivationFactory(cls, kIidManagerStatics, reinterpret_cast<void**>(&factory));
    WindowsDeleteString(cls);
    if (FAILED(hr) || !factory) {
        if (err) *err = "SMTC activation failed";
        return false;
    }
    IAsyncOperationAbi* op = nullptr;
    const HRESULT hr2 = factory->RequestAsync(&op);
    factory->Release();
    if (FAILED(hr2) || !op) {
        if (err) *err = "SMTC request failed";
        return false;
    }
    if (!WaitAsync(op) || FAILED(op->GetResults(manager)) || !*manager) {
        Release(op);
        if (err) *err = "SMTC request timed out";
        return false;
    }
    Release(op);
    return true;
}

struct WinrtApartment {
    bool initialized = false;
    WinrtApartment() {
        const HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
        initialized = SUCCEEDED(hr);
    }
    ~WinrtApartment() {
        if (initialized) RoUninitialize();
    }
};

bool GetCurrentMediaImpl(MediaSessionInfo& out, std::string* err) {
    out = MediaSessionInfo{};
    if (err) err->clear();
    WinrtApartment apt;
    if (!apt.initialized) {
        // 线程上已经有别的套间也没关系，RoGetActivationFactory 仍可能可用，继续试
    }
    IManagerAbi* manager = nullptr;
    if (!OpenManager(&manager, err)) return false;

    ISessionAbi* session = nullptr;
    const HRESULT hr = manager->GetCurrentSession(&session);
    manager->Release();
    if (FAILED(hr) || !session) {
        return true;  // 当前没有媒体会话
    }

    out.valid = true;

    HSTRING app = nullptr;
    if (SUCCEEDED(session->get_SourceAppUserModelId(&app))) out.sourceApp = TakeString(app);

    IAsyncOperationAbi* op = nullptr;
    if (SUCCEEDED(session->TryGetMediaPropertiesAsync(&op)) && op) {
        IMediaPropsAbi* props = nullptr;
        if (WaitAsync(op) && SUCCEEDED(op->GetResults(&props)) && props) {
            GetPropString(props, 0, out.title);
            GetPropString(props, 1, out.artist);
            GetPropString(props, 2, out.album);
            props->Release();
        }
        Release(op);
    }

    IPlaybackInfoAbi* pinfo = nullptr;
    if (SUCCEEDED(session->GetPlaybackInfo(&pinfo)) && pinfo) {
        INT32 status = -1;
        if (SUCCEEDED(pinfo->get_PlaybackStatus(&status))) {
            if (status >= 0 && status <= 4) out.state = static_cast<PlaybackState>(status);
        }
        IControlsAbi* ctrl = nullptr;
        if (SUCCEEDED(pinfo->get_Controls(&ctrl)) && ctrl) {
            bool v = false;
            if (SUCCEEDED(ctrl->get_IsPlayEnabled(&v))) out.canPlay = v;
            if (SUCCEEDED(ctrl->get_IsPauseEnabled(&v))) out.canPause = v;
            if (SUCCEEDED(ctrl->get_IsNextEnabled(&v))) out.canNext = v;
            if (SUCCEEDED(ctrl->get_IsPreviousEnabled(&v))) out.canPrevious = v;
            if (SUCCEEDED(ctrl->get_IsPlayPauseToggleEnabled(&v))) out.canTogglePlayPause = v;
            ctrl->Release();
        }
        pinfo->Release();
    }

    ITimelineAbi* tl = nullptr;
    if (SUCCEEDED(session->GetTimelineProperties(&tl)) && tl) {
        int64_t start = 0, end = 0, pos = 0;
        if (SUCCEEDED(tl->get_StartTime(&start)) && SUCCEEDED(tl->get_EndTime(&end)) &&
            SUCCEEDED(tl->get_Position(&pos))) {
            // TimeSpan 单位 100ns
            out.durationMs = (end > start) ? (end - start) / 10000 : 0;
            int64_t rel = pos - start;
            if (rel < 0) rel = 0;
            out.positionMs = rel / 10000;
        }
        tl->Release();
    }

    session->Release();
    return true;
}

bool MediaControlImpl(MediaCommand cmd, std::string* err) {
    if (err) err->clear();
    WinrtApartment apt;
    IManagerAbi* manager = nullptr;
    if (!OpenManager(&manager, err)) return false;
    ISessionAbi* session = nullptr;
    const HRESULT hr = manager->GetCurrentSession(&session);
    manager->Release();
    if (FAILED(hr) || !session) {
        if (err) *err = "no active media session";
        return false;
    }

    IAsyncOperationAbi* op = nullptr;
    switch (cmd) {
    case MediaCommand::TogglePlayPause:
        session->TryTogglePlayPauseAsync(&op);
        break;
    case MediaCommand::Play:
        session->TryPlayAsync(&op);
        break;
    case MediaCommand::Pause:
        session->TryPauseAsync(&op);
        break;
    case MediaCommand::Next:
        session->TrySkipNextAsync(&op);
        break;
    case MediaCommand::Previous:
        session->TrySkipPreviousAsync(&op);
        break;
    }
    session->Release();
    if (!op) {
        if (err) *err = "media command not supported";
        return false;
    }
    bool ok = false;
    if (!WaitAsync(op) || FAILED(op->GetResults(&ok))) {
        Release(op);
        if (err) *err = "media command failed";
        return false;
    }
    Release(op);
    if (!ok && err) *err = "media command rejected";
    return ok;
}

bool ReadThumbnailBytes(IRandomAccessStreamReferenceAbi* ref, std::vector<uint8_t>& bytes,
                        std::string* err) {
    if (!ref) return false;
    IAsyncOperationAbi* op = nullptr;
    if (FAILED(ref->OpenReadAsync(&op)) || !op) {
        if (err) *err = "open thumbnail stream failed";
        return false;
    }
    bool ok = false;
    IUnknown* stream = nullptr;
    if (WaitAsync(op) && SUCCEEDED(op->GetResults(&stream)) && stream) {
        static const IID kIidIStream = {
            0x0000000C, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
        IStream* istream = nullptr;
        if (SUCCEEDED(CreateStreamOverRandomAccessStream(
                reinterpret_cast<IUnknown*>(stream), kIidIStream,
                reinterpret_cast<void**>(&istream))) &&
            istream) {
            uint8_t buf[64 * 1024];
            for (;;) {
                ULONG got = 0;
                const HRESULT hr = istream->Read(buf, sizeof buf, &got);
                if (FAILED(hr) || got == 0) break;
                bytes.insert(bytes.end(), buf, buf + got);
                if (got < sizeof buf) break;
            }
            istream->Release();
            ok = !bytes.empty();
        }
        stream->Release();
    }
    Release(op);
    if (!ok && err) *err = "read thumbnail stream failed";
    return ok;
}

bool GetCurrentMediaThumbnailImpl(Image& out, int maxDim, std::string* err) {
    out = Image{};
    if (err) err->clear();
    WinrtApartment apt;
    IManagerAbi* manager = nullptr;
    if (!OpenManager(&manager, err)) return false;

    ISessionAbi* session = nullptr;
    const HRESULT hr = manager->GetCurrentSession(&session);
    manager->Release();
    if (FAILED(hr) || !session) {
        if (err) *err = "no active media session";
        return false;
    }

    IAsyncOperationAbi* op = nullptr;
    bool ok = false;
    if (SUCCEEDED(session->TryGetMediaPropertiesAsync(&op)) && op) {
        IMediaPropsAbi* props = nullptr;
        if (WaitAsync(op) && SUCCEEDED(op->GetResults(&props)) && props) {
            IRandomAccessStreamReferenceAbi* thumb = nullptr;
            if (SUCCEEDED(props->get_Thumbnail(&thumb)) && thumb) {
                std::vector<uint8_t> bytes;
                if (ReadThumbnailBytes(thumb, bytes, err)) {
                    ok = DecodeImage(bytes.data(), bytes.size(), out, maxDim, err);
                }
                thumb->Release();
            } else if (err) {
                *err = "media has no thumbnail";
            }
            props->Release();
        }
        Release(op);
    }
    session->Release();
    if (!ok && err && err->empty()) *err = "no media thumbnail";
    return ok;
}

} // namespace

bool GetCurrentMedia(MediaSessionInfo& out, std::string* err) {
    MediaSessionInfo result;
    std::string localErr;
    bool ok = false;
    std::thread worker([&] { ok = GetCurrentMediaImpl(result, &localErr); });
    worker.join();
    out = std::move(result);
    if (!ok && err) *err = localErr;
    if (err && ok) err->clear();
    return ok;
}

bool GetCurrentMediaThumbnail(Image& out, int maxDim, std::string* err) {
    Image result;
    std::string localErr;
    bool ok = false;
    std::thread worker(
        [&] { ok = GetCurrentMediaThumbnailImpl(result, maxDim, &localErr); });
    worker.join();
    out = std::move(result);
    if (!ok && err) *err = localErr;
    if (err && ok) err->clear();
    return ok;
}

bool GetCurrentMediaCoverPng(std::vector<uint8_t>& out, int maxDim, std::string* err) {
    if (err) err->clear();
    Image image;
    if (!GetCurrentMediaThumbnail(image, maxDim, err)) return false;
    return EncodePng(image, out, err);
}

bool MediaControl(MediaCommand cmd, std::string* err) {
    bool ok = false;
    std::string localErr;
    std::thread worker([&] { ok = MediaControlImpl(cmd, &localErr); });
    worker.join();
    if (!ok && err) *err = localErr;
    if (err && ok) err->clear();
    return ok;
}

} // namespace xgmedia