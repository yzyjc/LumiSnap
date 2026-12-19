#include <windows.h>
#include <cassert>
#include <cstdio>
#include <string>
void getKnownTime(SYSTEMTIME* t) {
    *t={2026,12,1,16,7,8,9,4};
}
HDC fakeDesktop{};
int retries{};
bool busy=false;
HGLOBAL lastClipboard{};
HDC fakeDC(HWND h) { assert(!h); return fakeDesktop; }
int fakeRelease(HWND h,HDC dc) {assert(!h&&dc==fakeDesktop); return 1;}
int fakeMetrics(int index) {
    switch (index) {
    case SM_XVIRTUALSCREEN: return -53;
    case SM_YVIRTUALSCREEN: return -31;
    case SM_CXVIRTUALSCREEN: return 131;
    case SM_CYVIRTUALSCREEN: return 72;
    default: assert(!"bad metric"); return 0;
    }
}
BOOL fakeOpen(HWND window) {assert(window); return ++retries>3 && !busy;}
BOOL fakeEmpty() { assert(!lastClipboard);return TRUE;}
HANDLE fakeSet(UINT fmt, HANDLE data) { assert(fmt==CF_DIB); lastClipboard=data;return data;}
BOOL fakeClose() { return TRUE; }
#define GetLocalTime getKnownTime
#define GetDC fakeDC
#define ReleaseDC fakeRelease
#define GetSystemMetrics fakeMetrics
#define OpenClipboard fakeOpen
#define EmptyClipboard fakeEmpty
#define SetClipboardData fakeSet
#define CloseClipboard fakeClose
#include "imaging.cpp"
#undef GetLocalTime
#undef GetDC
#undef ReleaseDC
#undef GetSystemMetrics
#undef OpenClipboard
#undef EmptyClipboard
#undef SetClipboardData
#undef CloseClipboard

void testSyntheticCapture() {
    fakeDesktop=CreateCompatibleDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth=131; bi.bmiHeader.biHeight=-72;
    bi.bmiHeader.biPlanes=1; bi.bmiHeader.biBitCount=32; bi.bmiHeader.biCompression=BI_RGB;
    void* buf=nullptr;
    auto bmp=CreateDIBSection(fakeDesktop,&bi,DIB_RGB_COLORS,&buf,nullptr,0);
    assert(fakeDesktop && bmp && buf);
    auto old=SelectObject(fakeDesktop,bmp);
    assert(SetViewportOrgEx(fakeDesktop,53,31,nullptr));
    uint32_t *p=static_cast<uint32_t*>(buf);
    for(unsigned int i=0;i<131*72;++i) p[i]=i*349;
    wstring error;
    auto f=captureDesktop(error);
    assert(f && error.empty() && f->width==131 && f->height==72);
    for(unsigned int i=0;i<131*72;++i) assert(f->pixels[i]==(0xff000000|p[i]));
    SelectObject(fakeDesktop,old);
    DeleteObject(bmp);
    DeleteDC(fakeDesktop);
    fakeDesktop=nullptr;
    assert(!captureDesktop(error) && !error.empty());
    assert(copyImage(HWND(1),*f,error) && error.empty() && retries==4 && lastClipboard);
    GlobalFree(lastClipboard);
    lastClipboard=nullptr;
    busy=true;
    assert(!copyImage(HWND(1),*f,error) && !error.empty() && !lastClipboard);
    puts("PASS / synthetic desktop source, negative origin, alpha, unavailable screen, fake busy clipboard");
}

void verifyDIB(const Frame& f) {
    HGLOBAL dib=makeDib(f); assert(dib);
    auto* h=static_cast<BITMAPINFOHEADER*>(GlobalLock(dib));
    assert(h && h->biWidth==f.width && h->biHeight==f.height && h->biBitCount==24 && h->biCompression==BI_RGB);
    int pitch=(3*f.width+3)/4*4;
    assert(h->biSizeImage==DWORD(pitch*f.height));
    auto* bytes=reinterpret_cast<const BYTE*>(h+1);
    for (int y=0; y<f.height; ++y) {
        int offset=(f.height-1-y)*pitch;
        for (int x=0; x<f.width; ++x) {
            const BYTE* b=bytes+offset+x*3;
            assert((b[0] | (b[1]<<8) | (b[2]<<16) | 0xff000000u)==f.pixels[y*f.width+x]);
        }
        for(int i=f.width*3;i<pitch;++i) assert(bytes[offset+i]==0);
    }
    GlobalUnlock(dib); GlobalFree(dib);
}
void verifyPng(const Frame& f, const std::wstring& path) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    assert(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))));
    assert(SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder)));
    assert(SUCCEEDED(decoder->GetFrame(0,&frame)));
    UINT w,h; assert(SUCCEEDED(frame->GetSize(&w,&h)) && w==UINT(f.width) && h==UINT(f.height));
    std::vector<uint32_t> decoded(w*h);
    assert(SUCCEEDED(frame->CopyPixels(nullptr,4*w,w*h*4,reinterpret_cast<BYTE*>(decoded.data()))));
    assert(decoded==f.pixels);
}
int wmain(){
    assert(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));
    testSyntheticCapture();
    wchar_t buf[1024];
    GetCurrentDirectoryW(_countof(buf),buf);
    wstring folder=wstring(buf)+L"\\保存测试 "+std::to_wstring(GetTickCount64());
    wstring name,error;
    assert(!savePng({},folder,L"test",name,error) && !error.empty() && name.empty());
    Frame a{3,2,{0xff0000ff,0xffff0000,0xff00ff00,0xff334455,0xff004466,0xffddccff}};
    assert(!savePng(a,folder,L"..\\test",name,error));
    assert(!copyImage(nullptr,a,error));
    assert(savePng(a,folder,L"图",name,error) && error.empty());
    assert(name==L"图_20261216_070809_004.png");
    wstring first=folder+L"\\"+name;
    verifyPng(a,first);
    for(int i=1;i<=9;++i){
        Frame b{i,3,std::vector<uint32_t>(i*3)};
        for(int j=0;j<i*3;++j) b.pixels[j]=0xff000000|(j*71u*i*3729u);
        verifyDIB(b);
        assert(savePng(b,folder,L"图",name,error));
        assert(name==L"图_20261216_070809_004_"+std::to_wstring(i)+L".png");
        verifyPng(b,folder+L"\\"+name);
    }
    verifyPng(a,first);
    assert(!savePng(a,first,L"x",name,error));
    Frame large{3840,2160,std::vector<uint32_t>(3840*2160,0xffff2244u)};
    verifyDIB(large);
    assert(savePng(large,folder,L"4K",name,error));
    verifyPng(large,folder+L"\\"+name);
    puts("PASS / PNG roundtrip, forced duplicate timestamps, Unicode, 4K, DIB stride/orientation and invalid inputs");
    CoUninitialize();
}

