#include "imaging.h"
#include "storage.h"
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "windowscodecs.lib")

using Microsoft::WRL::ComPtr;
using std::wstring;

namespace {
// WIC byte counts and the DIB header's biSizeImage field are 32-bit.
bool validSize(int w, int h) {
    return w > 0 && h > 0 && uint64_t(w) * h <= UINT_MAX / sizeof(uint32_t);
}

bool validFrame(const Frame& f) {
    return validSize(f.width, f.height) && f.pixels.size() == size_t(f.width) * f.height;
}

bool encodePng(const Frame& f, IStream* stream) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> image;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    const UINT pitch = UINT(f.width) * 4;
    // WritePixels takes a non-const pointer even though it only reads the source.
    BYTE* pixels = reinterpret_cast<BYTE*>(const_cast<uint32_t*>(f.pixels.data()));
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&factory)))
        && SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))
        && SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache))
        && SUCCEEDED(encoder->CreateNewFrame(&image, nullptr))
        && SUCCEEDED(image->Initialize(nullptr))
        && SUCCEEDED(image->SetSize(f.width, f.height))
        && SUCCEEDED(image->SetPixelFormat(&format)) && format == GUID_WICPixelFormat32bppBGRA
        && SUCCEEDED(image->WritePixels(f.height, pitch, pitch * f.height, pixels))
        && SUCCEEDED(image->Commit()) && SUCCEEDED(encoder->Commit())
        && SUCCEEDED(stream->Commit(STGC_DEFAULT));
}

// CF_DIB is a packed header followed by DWORD-aligned, bottom-up BGR rows.
// A 24-bit bitmap avoids inconsistent interpretation of alpha by paste targets.
HGLOBAL makeDib(const Frame& f) {
    const size_t stride = (size_t(f.width) * 3 + 3) & ~size_t(3);
    const size_t bytes = stride * f.height;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(BITMAPINFOHEADER) + bytes);
    if (!mem) return nullptr;
    auto* header = static_cast<BITMAPINFOHEADER*>(GlobalLock(mem));
    if (!header) {
        GlobalFree(mem);
        return nullptr;
    }
    header->biSize = sizeof(*header);
    header->biWidth = f.width;
    header->biHeight = f.height;
    header->biPlanes = 1;
    header->biBitCount = 24;
    header->biCompression = BI_RGB;
    header->biSizeImage = DWORD(bytes);
    BYTE* row = reinterpret_cast<BYTE*>(header + 1);
    for (int y = f.height - 1; y >= 0; --y, row += stride) {
        const uint32_t* src = f.pixels.data() + size_t(y) * f.width;
        for (int x = 0; x < f.width; ++x) {
            const uint32_t p = src[x];
            row[x*3] = BYTE(p);
            row[x*3+1] = BYTE(p >> 8);
            row[x*3+2] = BYTE(p >> 16);
        }
    }
    GlobalUnlock(mem);
    return mem;
}
} // namespace

std::shared_ptr<Frame> captureDesktop(wstring& error) {
    error.clear();
    const int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int w = GetSystemMetrics(SM_CXVIRTUALSCREEN), h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (!validSize(w, h)) {
        error = L"无法获取有效的桌面尺寸";
        return {};
    }
    std::shared_ptr<Frame> result;
    try {
        result = std::make_shared<Frame>();
        result->width = w;
        result->height = h;
        result->pixels.resize(size_t(w) * h);
    } catch (const std::bad_alloc&) {
        error = L"内存不足，无法截取桌面";
        return {};
    }

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC(nullptr);
    HDC dc = screen ? CreateCompatibleDC(screen) : nullptr;
    HBITMAP bmp = dc ? CreateCompatibleBitmap(screen, w, h) : nullptr;
    HGDIOBJ old = bmp ? SelectObject(dc, bmp) : nullptr;
    bool ok = old && BitBlt(dc, 0, 0, w, h, screen, x, y, SRCCOPY | CAPTUREBLT);
    if (old) SelectObject(dc, old);
    if (ok) ok = GetDIBits(dc, bmp, 0, h, result->pixels.data(), &info, DIB_RGB_COLORS) == h;
    if (bmp) DeleteObject(bmp);
    if (dc) DeleteDC(dc);
    if (screen) ReleaseDC(nullptr, screen);
    if (!ok) {
        error = L"无法截取当前桌面，请稍后重试";
        return {};
    }
    for (auto& p : result->pixels) p |= 0xff000000u;
    return result;
}

bool savePng(const Frame& frame, const wstring& folder, const wstring& prefix,
             wstring& filename, wstring& error) {
    filename.clear();
    error.clear();
    if (!validFrame(frame)) {
        error = L"图片数据无效";
        return false;
    }
    if (folder.empty() || prefix.find_first_of(L"\\/:*?\"<>|") != wstring::npos ||
        !localFolder(folder,true)) {
        error = L"无法创建图片目录，请检查程序目录的写入权限";
        return false;
    }
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t stamp[40];
    swprintf_s(stamp, L"_%04u%02u%02u_%02u%02u%02u_%03u", now.wYear, now.wMonth, now.wDay,
               now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
    const auto base = prefix + stamp;
    for (int n = 0; n < 1000; ++n) {
        const auto name = base + (n ? L"_" + std::to_wstring(n) : L"") + L".png";
        const auto path = folder + L"\\" + name;
        ComPtr<IStream> stream;
        // STGM_FAILIFTHERE plus fCreate=TRUE opens a new file exclusively.
        const HRESULT hr = SHCreateStreamOnFileEx(path.c_str(),
            STGM_WRITE | STGM_SHARE_EXCLUSIVE | STGM_FAILIFTHERE, FILE_ATTRIBUTE_NORMAL,
            TRUE, nullptr, &stream);
        if (hr == STG_E_FILEALREADYEXISTS || hr == HRESULT_FROM_WIN32(ERROR_FILE_EXISTS)
            || hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) continue;
        if (FAILED(hr)) break;
        if (!encodePng(frame, stream.Get())) {
            stream.Reset();
            DeleteFileW(path.c_str());
            error = L"PNG 保存失败，请检查可用磁盘空间";
            return false;
        }
        filename = name;
        return true;
    }
    error = L"无法新建图片，请检查程序目录的写入权限";
    return false;
}

bool copyImage(HWND owner, const Frame& frame, wstring& error) {
    error.clear();
    if (!owner || !validFrame(frame)) {
        error = L"图片无法复制";
        return false;
    }
    HGLOBAL dib = makeDib(frame);
    if (!dib) {
        error = L"内存不足，无法复制图片";
        return false;
    }
    for (int i = 0; i < 8; ++i) {
        if (i) Sleep(10);
        if (!OpenClipboard(owner)) continue;
        const bool copied = EmptyClipboard() && SetClipboardData(CF_DIB, dib);
        CloseClipboard();
        if (copied) return true;  // Clipboard now owns the HGLOBAL.
        break;
    }
    GlobalFree(dib);
    error = L"无法写入剪贴板，请稍后重试";
    return false;
}
