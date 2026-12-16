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

#include "xgshell/xgshell.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <knownfolders.h>
#include <wincodec.h>

#include <cstdio>
#include <cwchar>
#include <iterator>
#include <list>
#include <map>
#include <mutex>
#include <unordered_map>

namespace xgshell {

namespace {

constexpr UINT kActivateMsg = WM_APP + 7;

// 等价于 MSVC 的 wcsncpy_s(dst, src, _TRUNCATE)：截断并保证 0 结尾。
void CopyFixed(wchar_t* dst, size_t cap, const std::wstring& src) {
    if (cap == 0) return;
    std::wcsncpy(dst, src.c_str(), cap - 1);
    dst[cap - 1] = L'\0';
}

bool RegSetSz(HKEY root, const std::wstring& sub, const std::wstring& name,
              const std::wstring& value) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) !=
        ERROR_SUCCESS)
        return false;
    bool ok = RegSetValueExW(k, name.empty() ? nullptr : name.c_str(), 0, REG_SZ,
                             (const BYTE*)value.c_str(),
                             (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}

bool RegGetSz(HKEY root, const std::wstring& sub, const std::wstring& name,
              std::wstring* out) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    wchar_t buf[1024];
    DWORD type = 0, sz = sizeof(buf);
    bool ok = RegQueryValueExW(k, name.empty() ? nullptr : name.c_str(), nullptr, &type,
                               (BYTE*)buf, &sz) == ERROR_SUCCESS && type == REG_SZ;
    RegCloseKey(k);
    if (ok && out) *out = buf;
    return ok;
}

std::wstring JoinCommand(const std::wstring& exe, const std::wstring& args) {
    std::wstring cmd = QuoteArg(exe);
    if (!args.empty()) cmd += L" " + args;
    return cmd;
}

struct ClassReg {
    std::mutex mu;
    std::map<std::wstring, std::function<void()>> callbacks;
};

ClassReg& Registry() {
    static ClassReg reg;
    return reg;
}

LRESULT CALLBACK MsgWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == kActivateMsg) {
        wchar_t key[256] = {};
        GetWindowTextW(hwnd, key, 255);
        std::function<void()> cb;
        {
            ClassReg& reg = Registry();
            std::lock_guard<std::mutex> lk(reg.mu);
            auto it = reg.callbacks.find(key);
            if (it != reg.callbacks.end()) cb = it->second;
        }
        if (cb) cb();
        return 0;
    }
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

std::wstring ClassNameForKey(const std::wstring& key) {
    return L"XGShellActivate_" + key;
}

HWND FindMessageWindow(const std::wstring& key) {
    return FindWindowExW(HWND_MESSAGE, nullptr, ClassNameForKey(key).c_str(), nullptr);
}

struct ComInit {
    bool owned = false;
    ComInit() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        owned = SUCCEEDED(hr);
    }
    ~ComInit() {
        if (owned) CoUninitialize();
    }
};

} // namespace

// ---------------- SingleInstance ----------------

SingleInstance::SingleInstance(const std::wstring& key) : key_(key) {
    std::wstring name = L"Local\\xgshell." + key + L".single";
    mutex_ = CreateMutexW(nullptr, FALSE, name.c_str());
    primary_ = mutex_ != nullptr && GetLastError() != ERROR_ALREADY_EXISTS;
}

SingleInstance::~SingleInstance() {
    StopListen();
    if (mutex_) {
        if (primary_) ReleaseMutex((HANDLE)mutex_);
        CloseHandle((HANDLE)mutex_);
        mutex_ = nullptr;
    }
}

bool SingleInstance::Listen(std::function<void()> onActivate) {
    if (hwnd_) return true;
    if (!onActivate) return false;

    {
        ClassReg& reg = Registry();
        std::lock_guard<std::mutex> lk(reg.mu);
        reg.callbacks[key_] = std::move(onActivate);
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MsgWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = ClassNameForKey(key_).c_str();
    RegisterClassExW(&wc);   // 重复注册返回失败，忽略即可

    hwnd_ = CreateWindowExW(0, wc.lpszClassName, key_.c_str(), 0, 0, 0, 0, 0,
                            HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    return hwnd_ != nullptr;
}

bool SingleInstance::ActivateExisting() const {
    HWND target = FindMessageWindow(key_);
    if (!target) return false;
    return PostMessageW(target, kActivateMsg, 0, 0) != FALSE;
}

void SingleInstance::StopListen() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    ClassReg& reg = Registry();
    std::lock_guard<std::mutex> lk(reg.mu);
    reg.callbacks.erase(key_);
}

// ---------------- 命令行 ----------------

std::vector<std::wstring> ParseCommandLine(const wchar_t* cmdLine) {
    std::vector<std::wstring> out;
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(cmdLine ? cmdLine : GetCommandLineW(), &argc);
    if (!argv) return out;
    out.reserve((size_t)argc);
    for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
    LocalFree(argv);
    return out;
}

std::wstring QuoteArg(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    if (arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    for (auto it = arg.begin();;) {
        size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') { ++it; ++backslashes; }
        if (it == arg.end()) {
            out.append(backslashes * 2, L'\\');
            break;
        } else if (*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(*it);
            ++it;
        } else {
            out.append(backslashes, L'\\');
            out.push_back(*it);
            ++it;
        }
    }
    out.push_back(L'"');
    return out;
}

// ---------------- 关联注册 ----------------

bool RegisterProtocol(const std::wstring& protocol, const std::wstring& progId,
                      const std::wstring& exePath, const std::wstring& description,
                      const std::wstring& argsTemplate) {
    if (protocol.empty() || progId.empty() || exePath.empty()) return false;
    const std::wstring cls = L"Software\\Classes\\";

    std::wstring prog = cls + progId;
    RegSetSz(HKEY_CURRENT_USER, prog, L"", description.empty() ? progId : description);
    std::wstring args = argsTemplate.empty() ? L"%1" : argsTemplate;
    RegSetSz(HKEY_CURRENT_USER, prog + L"\\shell\\open\\command", L"", JoinCommand(exePath, args));

    std::wstring proto = cls + protocol;
    RegSetSz(HKEY_CURRENT_USER, proto, L"", description.empty() ? progId : description);
    RegSetSz(HKEY_CURRENT_USER, proto, L"URL Protocol", L"");
    RegSetSz(HKEY_CURRENT_USER, proto + L"\\DefaultIcon", L"", QuoteArg(exePath) + L",0");
    RegSetSz(HKEY_CURRENT_USER, proto + L"\\shell\\open\\command", L"", JoinCommand(exePath, args));

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

bool RegisterFileAssociation(const std::wstring& ext, const std::wstring& progId,
                             const std::wstring& exePath, const std::wstring& description,
                             const std::wstring& iconPath) {
    if (ext.empty() || progId.empty() || exePath.empty()) return false;
    std::wstring dotExt = ext[0] == L'.' ? ext : L"." + ext;
    const std::wstring cls = L"Software\\Classes\\";

    std::wstring prog = cls + progId;
    RegSetSz(HKEY_CURRENT_USER, prog, L"", description.empty() ? progId : description);
    RegSetSz(HKEY_CURRENT_USER, prog + L"\\shell\\open\\command", L"",
             JoinCommand(exePath, L"%1"));
    RegSetSz(HKEY_CURRENT_USER, prog + L"\\DefaultIcon", L"",
             QuoteArg(iconPath.empty() ? exePath : iconPath) + L",0");

    RegSetSz(HKEY_CURRENT_USER, cls + dotExt, L"", progId);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

bool UnregisterAssociation(const std::wstring& name) {
    if (name.empty()) return false;
    bool ok = RegDeleteTreeW(HKEY_CURRENT_USER, (L"Software\\Classes\\" + name).c_str()) ==
              ERROR_SUCCESS;
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

bool QueryAssociationRegistered(const std::wstring& name) {
    return RegGetSz(HKEY_CURRENT_USER, L"Software\\Classes\\" + name, L"", nullptr);
}

// ---------------- 快捷方式 ----------------

bool CreateShortcut(const Shortcut& sc) {
    if (sc.linkPath.empty() || sc.target.empty()) return false;
    ComInit com;
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, (void**)&link)))
        return false;

    bool ok = false;
    link->SetPath(sc.target.c_str());
    if (!sc.arguments.empty()) link->SetArguments(sc.arguments.c_str());
    if (!sc.workDir.empty()) link->SetWorkingDirectory(sc.workDir.c_str());
    if (!sc.description.empty()) link->SetDescription(sc.description.c_str());
    if (!sc.iconPath.empty()) link->SetIconLocation(sc.iconPath.c_str(), sc.iconIndex);
    link->SetShowCmd(sc.showCommand);

    IPersistFile* file = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&file))) {
        ok = SUCCEEDED(file->Save(sc.linkPath.c_str(), TRUE));
        file->Release();
    }
    link->Release();
    return ok;
}

bool ReadShortcut(const std::wstring& linkPath, Shortcut& out) {
    ComInit com;
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, (void**)&link)))
        return false;
    IPersistFile* file = nullptr;
    if (FAILED(link->QueryInterface(IID_IPersistFile, (void**)&file))) {
        link->Release();
        return false;
    }
    bool ok = SUCCEEDED(file->Load(linkPath.c_str(), STGM_READ));
    if (ok) {
        wchar_t buf[MAX_PATH * 2];
        out.linkPath = linkPath;
        if (SUCCEEDED(link->GetPath(buf, MAX_PATH * 2, nullptr, 0))) out.target = buf;
        if (SUCCEEDED(link->GetArguments(buf, MAX_PATH * 2))) out.arguments = buf;
        if (SUCCEEDED(link->GetWorkingDirectory(buf, MAX_PATH * 2))) out.workDir = buf;
        if (SUCCEEDED(link->GetDescription(buf, MAX_PATH * 2))) out.description = buf;
        int idx = 0;
        if (SUCCEEDED(link->GetIconLocation(buf, MAX_PATH * 2, &idx))) {
            out.iconPath = buf;
            out.iconIndex = idx;
        }
    }
    file->Release();
    link->Release();
    return ok;
}

// ---------------- 开机自启 ----------------

namespace {
const std::wstring kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
}

bool SetAutoStart(const std::wstring& appName, const std::wstring& exePath,
                  const std::wstring& arguments) {
    if (appName.empty() || exePath.empty()) return false;
    return RegSetSz(HKEY_CURRENT_USER, kRunKey, appName, JoinCommand(exePath, arguments));
}

bool RemoveAutoStart(const std::wstring& appName) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey.c_str(), 0, KEY_WRITE, &k) != ERROR_SUCCESS)
        return false;
    bool ok = RegDeleteValueW(k, appName.c_str()) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}

bool QueryAutoStart(const std::wstring& appName, std::wstring* command) {
    return RegGetSz(HKEY_CURRENT_USER, kRunKey, appName, command);
}

// ---------------- 托盘 ----------------

namespace {
NOTIFYICONDATAW MakeNid(HWND hwnd, unsigned id) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = id;
    return nid;
}
} // namespace

TrayIcon::TrayIcon() = default;

TrayIcon::~TrayIcon() { Remove(); }

bool TrayIcon::Add(HWND hwnd, void* hicon, const std::wstring& tooltip, unsigned callbackMsg) {
    if (!hwnd) return false;
    hwnd_ = hwnd;
    NOTIFYICONDATAW nid = MakeNid(hwnd_, id_);
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = callbackMsg;
    nid.hIcon = (HICON)hicon;
    CopyFixed(nid.szTip, std::size(nid.szTip), tooltip);
    added_ = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    return added_;
}

bool TrayIcon::Update(void* hicon, const std::wstring& tooltip) {
    if (!added_) return false;
    NOTIFYICONDATAW nid = MakeNid(hwnd_, id_);
    nid.uFlags = NIF_ICON | NIF_TIP;
    nid.hIcon = (HICON)hicon;
    CopyFixed(nid.szTip, std::size(nid.szTip), tooltip);
    return Shell_NotifyIconW(NIM_MODIFY, &nid) != FALSE;
}

bool TrayIcon::ShowBalloon(const std::wstring& title, const std::wstring& text, unsigned flags) {
    if (!added_) return false;
    NOTIFYICONDATAW nid = MakeNid(hwnd_, id_);
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = flags ? flags : NIIF_INFO;
    CopyFixed(nid.szInfoTitle, std::size(nid.szInfoTitle), title);
    CopyFixed(nid.szInfo, std::size(nid.szInfo), text);
    return Shell_NotifyIconW(NIM_MODIFY, &nid) != FALSE;
}

void TrayIcon::Remove() {
    if (!added_) return;
    NOTIFYICONDATAW nid = MakeNid(hwnd_, id_);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    added_ = false;
}

// ---------------- 已知文件夹 ----------------

std::wstring KnownFolder(Folder id) {
    const GUID* guid = nullptr;
    switch (id) {
    case Folder::Desktop: guid = &FOLDERID_Desktop; break;
    case Folder::Documents: guid = &FOLDERID_Documents; break;
    case Folder::Downloads: guid = &FOLDERID_Downloads; break;
    case Folder::Pictures: guid = &FOLDERID_Pictures; break;
    case Folder::Music: guid = &FOLDERID_Music; break;
    case Folder::Videos: guid = &FOLDERID_Videos; break;
    case Folder::LocalAppData: guid = &FOLDERID_LocalAppData; break;
    case Folder::RoamingAppData: guid = &FOLDERID_RoamingAppData; break;
    case Folder::ProgramData: guid = &FOLDERID_ProgramData; break;
    case Folder::StartMenu: guid = &FOLDERID_StartMenu; break;
    case Folder::StartMenuPrograms: guid = &FOLDERID_Programs; break;
    case Folder::Startup: guid = &FOLDERID_Startup; break;
    case Folder::Public: guid = &FOLDERID_Public; break;
    case Folder::Temp: {
        wchar_t buf[MAX_PATH * 2] = {};
        if (!GetTempPathW(MAX_PATH * 2, buf)) return {};
        return buf;
    }
    default: return {};
    }
    wchar_t* raw = nullptr;
    if (FAILED(SHGetKnownFolderPath(*guid, 0, nullptr, &raw))) return {};
    std::wstring out = raw;
    CoTaskMemFree(raw);
    return out;
}

std::wstring AppendPath(const std::wstring& base, const std::wstring& leaf) {
    if (base.empty()) return leaf;
    if (leaf.empty()) return base;
    std::wstring out = base;
    if (out.back() != L'\\' && out.back() != L'/') out.push_back(L'\\');
    out += leaf;
    return out;
}

// ---------------- Shell 动作 ----------------

bool OpenUrl(const std::wstring& url) {
    if (url.empty()) return false;
    return (INT_PTR)ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr,
                                 SW_SHOWNORMAL) > 32;
}

bool OpenFile(const std::wstring& path) {
    if (path.empty()) return false;
    return (INT_PTR)ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr,
                                 SW_SHOWNORMAL) > 32;
}

bool RevealInExplorer(const std::wstring& path) {
    if (path.empty()) return false;
    PIDLIST_ABSOLUTE item = nullptr;
    if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr))) return false;
    bool ok = SUCCEEDED(SHOpenFolderAndSelectItems(item, 0, nullptr, 0));
    ILFree(item);
    return ok;
}

bool OpenFolder(const std::wstring& path) {
    if (path.empty()) return false;
    return (INT_PTR)ShellExecuteW(nullptr, L"open", L"explorer.exe", path.c_str(), nullptr,
                                 SW_SHOWNORMAL) > 32;
}

// ---------------- 权限 ----------------

bool IsElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elev{};
    DWORD sz = sizeof(elev);
    bool ok = GetTokenInformation(token, TokenElevation, &elev, sz, &sz) != FALSE && elev.TokenIsElevated;
    CloseHandle(token);
    return ok;
}

bool RelaunchElevated(const std::wstring& args) {
    wchar_t exe[MAX_PATH * 2] = {};
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH * 2)) return false;
    HINSTANCE h = ShellExecuteW(nullptr, L"runas", exe, args.empty() ? nullptr : args.c_str(),
                                nullptr, SW_SHOWNORMAL);
    return (INT_PTR)h > 32;   // 用户取消授权会返回 SE_ERR_ACCESSDENIED(5)
}

// ---------------- 图标提取 ----------------

namespace {

template <class T>
struct ComPtr {
    T* p = nullptr;
    ~ComPtr() {
        if (p) p->Release();
    }
    T* operator->() const { return p; }
    T* get() const { return p; }
    T** put() { return &p; }
};

void ComFail(std::string* err, const char* what, HRESULT hr) {
    if (!err) return;
    char buf[32];
    std::snprintf(buf, sizeof buf, " (0x%08lx)", static_cast<unsigned long>(hr));
    *err = what ? what : "";
    *err += buf;
}

// shell 给的是预乘 alpha，PNG 要直通 alpha
void Unpremultiply(std::vector<uint8_t>& bgra) {
    for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
        const uint32_t a = bgra[i + 3];
        if (a == 0 || a == 255) continue;
        bgra[i + 0] = static_cast<uint8_t>((bgra[i + 0] * 255u) / a);
        bgra[i + 1] = static_cast<uint8_t>((bgra[i + 1] * 255u) / a);
        bgra[i + 2] = static_cast<uint8_t>((bgra[i + 2] * 255u) / a);
    }
}

bool EncodePng(const uint8_t* bgra, int width, int height, std::vector<uint8_t>& out,
               std::string* err) {
    out.clear();
    ComInit com;   // WIC 工厂要求本线程初始化过 COM
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(factory.put()));
    if (FAILED(hr)) {
        ComFail(err, "CoCreateInstance(WIC) failed", hr);
        return false;
    }

    ComPtr<IStream> stream;
    hr = CreateStreamOnHGlobal(nullptr, TRUE, stream.put());
    if (FAILED(hr)) {
        ComFail(err, "CreateStreamOnHGlobal failed", hr);
        return false;
    }

    ComPtr<IWICBitmapEncoder> encoder;
    hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put());
    if (FAILED(hr)) {
        ComFail(err, "CreateEncoder(PNG) failed", hr);
        return false;
    }
    hr = encoder->Initialize(stream.get(), WICBitmapEncoderNoCache);
    if (FAILED(hr)) {
        ComFail(err, "encoder Initialize failed", hr);
        return false;
    }

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    hr = encoder->CreateNewFrame(frame.put(), props.put());
    if (FAILED(hr)) {
        ComFail(err, "CreateNewFrame failed", hr);
        return false;
    }
    hr = frame->Initialize(props.get());
    if (FAILED(hr)) {
        ComFail(err, "frame Initialize failed", hr);
        return false;
    }
    hr = frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height));
    if (FAILED(hr)) {
        ComFail(err, "SetSize failed", hr);
        return false;
    }
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    hr = frame->SetPixelFormat(&fmt);
    if (FAILED(hr)) {
        ComFail(err, "SetPixelFormat failed", hr);
        return false;
    }
    const UINT stride = static_cast<UINT>(width) * 4;
    hr = frame->WritePixels(static_cast<UINT>(height), stride,
                            static_cast<UINT>(height) * stride, const_cast<BYTE*>(bgra));
    if (FAILED(hr)) {
        ComFail(err, "WritePixels failed", hr);
        return false;
    }
    hr = frame->Commit();
    if (FAILED(hr)) {
        ComFail(err, "frame Commit failed", hr);
        return false;
    }
    hr = encoder->Commit();
    if (FAILED(hr)) {
        ComFail(err, "encoder Commit failed", hr);
        return false;
    }

    STATSTG stat{};
    hr = stream->Stat(&stat, STATFLAG_NONAME);
    if (FAILED(hr)) {
        ComFail(err, "stream Stat failed", hr);
        return false;
    }
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    out.resize(static_cast<size_t>(stat.cbSize.QuadPart));
    ULONG read = 0;
    hr = stream->Read(out.data(), static_cast<ULONG>(out.size()), &read);
    if (FAILED(hr)) {
        ComFail(err, "stream Read failed", hr);
        return false;
    }
    out.resize(read);
    return true;
}

// HBITMAP -> 顶朝下的 BGRA 缓冲
bool BitmapToBgra(HBITMAP bmp, int* width, int* height, std::vector<uint8_t>& out,
                  std::string* err) {
    BITMAP info{};
    if (!GetObjectW(bmp, sizeof info, &info) || info.bmWidth <= 0 || info.bmHeight <= 0) {
        if (err) *err = "GetObject(HBITMAP) failed";
        return false;
    }
    const int w = info.bmWidth;
    const int h = info.bmHeight;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;   // 负数 = 顶朝下
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    out.assign(static_cast<size_t>(w) * h * 4, 0);
    HDC dc = GetDC(nullptr);
    if (!dc) {
        if (err) *err = "GetDC failed";
        return false;
    }
    const int lines = GetDIBits(dc, bmp, 0, static_cast<UINT>(h), out.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    if (lines != h) {
        if (err) *err = "GetDIBits failed";
        return false;
    }
    *width = w;
    *height = h;
    return true;
}

// HICON -> BGRA（画进一块 32 位 DIB，透明底）
bool HiconToBgra(HICON icon, int size, std::vector<uint8_t>& out, int* width, int* height,
                 std::string* err) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    HDC screen = GetDC(nullptr);
    if (!screen) {
        if (err) *err = "GetDC failed";
        return false;
    }
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC mem = CreateCompatibleDC(screen);
    if (!dib || !mem || !bits) {
        if (dib) DeleteObject(dib);
        if (mem) DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        if (err) *err = "CreateDIBSection failed";
        return false;
    }
    HGDIOBJ old = SelectObject(mem, dib);
    PatBlt(mem, 0, 0, size, size, BLACKNESS);   // 全 0 = 全透明
    const BOOL drawn = DrawIconEx(mem, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
    SelectObject(mem, old);
    if (drawn) {
        out.assign(static_cast<const uint8_t*>(bits),
                   static_cast<const uint8_t*>(bits) + static_cast<size_t>(size) * size * 4);
        *width = size;
        *height = size;
    }
    DeleteObject(dib);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    if (!drawn) {
        if (err) *err = "DrawIconEx failed";
        return false;
    }
    return true;
}

bool CheckSize(int size, std::string* err) {
    if (size <= 0 || size > 1024) {
        if (err) *err = "size must be 1..1024";
        return false;
    }
    return true;
}

} // namespace

namespace {

// BGRA -> RGBA（原地换通道），顺手把预乘还原成直通
void BgraToRgbaInPlace(std::vector<uint8_t>& px) {
    for (size_t i = 0; i + 3 < px.size(); i += 4) {
        const uint8_t b = px[i + 0];
        const uint8_t r = px[i + 2];
        px[i + 0] = r;
        px[i + 2] = b;
    }
}

// 文件 -> 预乘 BGRA（先试 shell，再退 ExtractIconEx）
bool BuildFileBgra(const std::wstring& path, int size, std::vector<uint8_t>& bgra, int* width,
                   int* height, std::string* err) {
    ComInit com;
    ComPtr<IShellItemImageFactory> factory;
    HRESULT hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(factory.put()));
    if (SUCCEEDED(hr)) {
        SIZE want{size, size};
        HBITMAP bmp = nullptr;
        hr = factory->GetImage(want, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bmp);
        if (SUCCEEDED(hr) && bmp) {
            const bool ok = BitmapToBgra(bmp, width, height, bgra, err);
            DeleteObject(bmp);
            if (ok) return true;
        }
    }

    // shell 不管的场景（没有 explorer、路径不是 shell 项）退回按序号取
    HICON icon = nullptr;
    const UINT got = ExtractIconExW(path.c_str(), 0, &icon, nullptr, 1);
    if (got == 0 || !icon) {
        if (err) *err = "no icon in file";
        return false;
    }
    const bool ok = HiconToBgra(icon, size, bgra, width, height, err);
    DestroyIcon(icon);
    return ok;
}

} // namespace

bool ExtractFileIcon(const std::wstring& path, int size, IconImage& out, std::string* err) {
    out = IconImage{};
    if (path.empty()) {
        if (err) *err = "path is empty";
        return false;
    }
    if (!CheckSize(size, err)) return false;

    std::vector<uint8_t> bgra;
    int w = 0;
    int h = 0;
    if (!BuildFileBgra(path, size, bgra, &w, &h, err)) return false;

    Unpremultiply(bgra);
    if (!EncodePng(bgra.data(), w, h, out.png, err)) return false;
    out.width = w;
    out.height = h;
    return true;
}

bool ExtractIconAt(const std::wstring& path, int index, int size, IconImage& out,
                   std::string* err) {
    out = IconImage{};
    if (path.empty()) {
        if (err) *err = "path is empty";
        return false;
    }
    if (!CheckSize(size, err)) return false;

    ComInit com;
    HICON icon = nullptr;
    const UINT got = ExtractIconExW(path.c_str(), index < 0 ? 0 : index, &icon, nullptr, 1);
    if (got == 0 || !icon) {
        if (err) *err = "no icon in file";
        return false;
    }

    std::vector<uint8_t> bgra;
    int w = 0;
    int h = 0;
    const bool ok = HiconToBgra(icon, size, bgra, &w, &h, err);
    DestroyIcon(icon);
    if (!ok) return false;

    Unpremultiply(bgra);
    if (!EncodePng(bgra.data(), w, h, out.png, err)) return false;
    out.width = w;
    out.height = h;
    return true;
}

bool HiconToRgba(void* hicon, int size, IconRgba& out, std::string* err) {
    out = IconRgba{};
    if (!hicon) {
        if (err) *err = "hicon is null";
        return false;
    }
    if (!CheckSize(size, err)) return false;

    std::vector<uint8_t> bgra;
    int w = 0;
    int h = 0;
    if (!HiconToBgra(static_cast<HICON>(hicon), size, bgra, &w, &h, err)) return false;

    Unpremultiply(bgra);
    BgraToRgbaInPlace(bgra);
    out.width = w;
    out.height = h;
    out.rgba = std::move(bgra);
    return true;
}

bool ExtractFileIconRgba(const std::wstring& path, int size, IconRgba& out, std::string* err) {
    out = IconRgba{};
    if (path.empty()) {
        if (err) *err = "path is empty";
        return false;
    }
    if (!CheckSize(size, err)) return false;

    std::vector<uint8_t> bgra;
    int w = 0;
    int h = 0;
    if (!BuildFileBgra(path, size, bgra, &w, &h, err)) return false;

    Unpremultiply(bgra);
    BgraToRgbaInPlace(bgra);
    out.width = w;
    out.height = h;
    out.rgba = std::move(bgra);
    return true;
}

bool WindowIconRgba(void* hwnd, int size, IconRgba& out, std::string* err) {
    out = IconRgba{};
    if (!hwnd) {
        if (err) *err = "hwnd is null";
        return false;
    }
    if (!CheckSize(size, err)) return false;

    HWND w = static_cast<HWND>(hwnd);
    HICON icon = nullptr;
    // 进程可能正忙，用带超时的发送，别把调用方挂住
    DWORD_PTR result = 0;
    if (SendMessageTimeoutW(w, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 200, &result) &&
        result) {
        icon = reinterpret_cast<HICON>(result);
    }
    if (!icon &&
        SendMessageTimeoutW(w, WM_GETICON, ICON_SMALL, 0, SMTO_ABORTIFHUNG, 200, &result) &&
        result) {
        icon = reinterpret_cast<HICON>(result);
    }
    if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(w, GCLP_HICON));
    if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(w, GCLP_HICONSM));
    if (!icon) {
        if (err) *err = "window has no icon";
        return false;
    }
    // 这里不 DestroyIcon：图标属于窗口，不是我们创建的
    return HiconToRgba(icon, size, out, err);
}

int CountIcons(const std::wstring& path) {
    if (path.empty()) return 0;
    ComInit com;
    const UINT n = ExtractIconExW(path.c_str(), -1, nullptr, nullptr, 0);
    return static_cast<int>(n);
}

// ---------------- 缩略图 ----------------

bool ExtractFileThumbnailRgba(const std::wstring& path, int width, int height, IconRgba& out,
                              std::string* err) {
    out = IconRgba{};
    if (path.empty()) {
        if (err) *err = "path is empty";
        return false;
    }
    if (!CheckSize(width, err) || !CheckSize(height, err)) return false;

    ComInit com;
    ComPtr<IShellItemImageFactory> factory;
    HRESULT hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(factory.put()));
    if (FAILED(hr) || !factory.get()) {
        ComFail(err, "SHCreateItemFromParsingName", hr);
        return false;
    }
    SIZE want{width, height};
    HBITMAP bmp = nullptr;
    hr = factory->GetImage(want, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bmp);
    if (FAILED(hr) || !bmp) {
        if (err) *err = "no thumbnail";
        return false;
    }

    std::vector<uint8_t> bgra;
    int w = 0;
    int h = 0;
    const bool ok = BitmapToBgra(bmp, &w, &h, bgra, err);
    DeleteObject(bmp);
    if (!ok) return false;

    Unpremultiply(bgra);
    BgraToRgbaInPlace(bgra);
    out.width = w;
    out.height = h;
    out.rgba = std::move(bgra);
    return true;
}

// ---------------- 图标缓存 ----------------

struct IconCache::Impl {
    using Entry = std::pair<std::wstring, IconRgba>;
    std::mutex mu;
    size_t capacity = 0;
    uint64_t hits = 0;
    uint64_t misses = 0;
    std::list<Entry> lru;   // front = 最近使用
    std::unordered_map<std::wstring, std::list<Entry>::iterator> index;

    static std::wstring Key(const std::wstring& path, int size) {
        std::wstring k = path;
        k.push_back(L'\n');
        k += std::to_wstring(size);
        return k;
    }

    // 调用方必须持有 mu
    void TrimLocked() {
        while (lru.size() > capacity) {
            auto it = std::prev(lru.end());
            index.erase(it->first);
            lru.erase(it);
        }
    }
};

IconCache::IconCache(size_t capacity) : impl_(new Impl()) { impl_->capacity = capacity; }

IconCache::~IconCache() = default;

void IconCache::SetCapacity(size_t capacity) {
    std::lock_guard<std::mutex> lk(impl_->mu);
    impl_->capacity = capacity;
    impl_->TrimLocked();
}

size_t IconCache::Capacity() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->capacity;
}

size_t IconCache::Size() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->lru.size();
}

void IconCache::Clear() {
    std::lock_guard<std::mutex> lk(impl_->mu);
    impl_->lru.clear();
    impl_->index.clear();
}

uint64_t IconCache::Hits() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->hits;
}

uint64_t IconCache::Misses() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->misses;
}

bool IconCache::Get(const std::wstring& path, int size, IconRgba& out, std::string* err) {
    if (path.empty()) {
        if (err) *err = "path is empty";
        return false;
    }
    if (!CheckSize(size, err)) return false;

    const std::wstring key = Impl::Key(path, size);
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        auto it = impl_->index.find(key);
        if (it != impl_->index.end()) {
            impl_->lru.splice(impl_->lru.begin(), impl_->lru, it->second);
            out = it->second->second;
            ++impl_->hits;
            return true;
        }
        ++impl_->misses;
    }

    IconRgba fresh;
    if (!ExtractFileIconRgba(path, size, fresh, err)) return false;

    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->capacity > 0) {
            // 提取期间可能已被别的线程放进去了，先去掉旧的再放最前面
            auto it = impl_->index.find(key);
            if (it != impl_->index.end()) {
                impl_->lru.erase(it->second);
                impl_->index.erase(it);
            }
            impl_->lru.emplace_front(key, fresh);
            impl_->index[key] = impl_->lru.begin();
            impl_->TrimLocked();
        }
    }
    out = std::move(fresh);
    return true;
}

// ---------------- 任务栏 ----------------

struct Taskbar::Impl {
    ComInit com;   // 必须活到接口释放之后（析构顺序：先释放 list，再 CoUninitialize）
    ITaskbarList3* list = nullptr;

    Impl() {
        HRESULT hr = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&list));
        if (SUCCEEDED(hr) && list) {
            if (FAILED(list->HrInit())) {
                list->Release();
                list = nullptr;
            }
        } else {
            list = nullptr;
        }
    }

    ~Impl() {
        if (list) list->Release();
    }
};

Taskbar::Taskbar() : impl_(new Impl()) {}
Taskbar::~Taskbar() = default;

bool Taskbar::Valid() const { return impl_ && impl_->list != nullptr; }

bool Taskbar::SetProgress(void* hwnd, uint64_t completed, uint64_t total) {
    if (!impl_->list || !hwnd) return false;
    HWND h = static_cast<HWND>(hwnd);
    if (total == 0) {
        impl_->list->SetProgressState(h, TBPF_NOPROGRESS);
        return true;
    }
    if (completed > total) completed = total;
    return SUCCEEDED(impl_->list->SetProgressValue(h, completed, total));
}

bool Taskbar::SetProgressState(void* hwnd, TaskbarState state) {
    if (!impl_->list || !hwnd) return false;
    return SUCCEEDED(impl_->list->SetProgressState(
        static_cast<HWND>(hwnd), static_cast<TBPFLAG>(static_cast<int>(state))));
}

bool Taskbar::SetOverlayIcon(void* hwnd, void* hicon, const std::wstring& tooltip) {
    if (!impl_->list || !hwnd) return false;
    return SUCCEEDED(impl_->list->SetOverlayIcon(
        static_cast<HWND>(hwnd), static_cast<HICON>(hicon), tooltip.empty() ? nullptr : tooltip.c_str()));
}

bool Taskbar::ClearOverlayIcon(void* hwnd) {
    if (!impl_->list || !hwnd) return false;
    return SUCCEEDED(impl_->list->SetOverlayIcon(static_cast<HWND>(hwnd), nullptr, nullptr));
}

bool Taskbar::SetThumbnailTooltip(void* hwnd, const std::wstring& tip) {
    if (!impl_->list || !hwnd) return false;
    return SUCCEEDED(impl_->list->SetThumbnailTooltip(static_cast<HWND>(hwnd),
                                                    tip.empty() ? nullptr : tip.c_str()));
}

} // namespace xgshell
