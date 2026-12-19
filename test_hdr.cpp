// Synthetic HDR tests. Neither DXGI nor the desktop is opened.
#include "imaging.h"
#include <d3d11.h>
#include <dxgi1_6.h>
#include <cstdio>
#include <stdexcept>
#define CHECK(expr) do{if(!(expr))throw std::runtime_error(#expr);}while(0)

namespace fake {
bool hdr=false,missingWhite=false,legacy=false;
unsigned captures=0,libraries=0;
LONG sizes(UINT32,UINT32* paths,UINT32* modes) {
    *paths=3;*modes=3;return ERROR_SUCCESS;
}
LONG topology(UINT32,UINT32*,DISPLAYCONFIG_PATH_INFO* paths,UINT32*,DISPLAYCONFIG_MODE_INFO*,void*) {
    for(UINT i=0;i<3;++i) {
        paths[i].targetInfo.id=100+i;
        paths[i].sourceInfo.id=i;
    }
    return ERROR_SUCCESS;
}
LONG metadata(DISPLAYCONFIG_DEVICE_INFO_HEADER* header) {
    const UINT id=header->id;
    switch(header->type) {
#if defined(NTDDI_WIN11_GA) && NTDDI_VERSION >= NTDDI_WIN11_GA
    case DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO_2:{
        if(legacy)return ERROR_NOT_SUPPORTED;
        auto info=reinterpret_cast<DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2*>(header);
        info->activeColorMode=hdr && id!=101 ? DISPLAYCONFIG_ADVANCED_COLOR_MODE_HDR :
            DISPLAYCONFIG_ADVANCED_COLOR_MODE_SDR;
        return ERROR_SUCCESS;}
#endif
    case DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO:
        reinterpret_cast<DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO*>(header)->advancedColorEnabled=hdr && id!=101;
        return ERROR_SUCCESS;
    case DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME:{
        auto name=reinterpret_cast<DISPLAYCONFIG_SOURCE_DEVICE_NAME*>(header);
        swprintf_s(name->viewGdiDeviceName,L"DISPLAY%u",id);
        return ERROR_SUCCESS;}
    case DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL:
        if(missingWhite || id<100)return ERROR_NOT_SUPPORTED;
        reinterpret_cast<DISPLAYCONFIG_SDR_WHITE_LEVEL*>(header)->SDRWhiteLevel=id==100?1250:2500;
        return ERROR_SUCCESS;
    default:return ERROR_NOT_SUPPORTED;
    }
}
int metrics(int metric) {
    switch(metric) {
    case SM_XVIRTUALSCREEN:return -30;
    case SM_YVIRTUALSCREEN:return -10;
    case SM_CXVIRTUALSCREEN:return 90;
    case SM_CYVIRTUALSCREEN:return 20;
    case SM_CMONITORS:return 3;
    default:return 0;
    }
}
HMODULE load(const wchar_t*,HANDLE,DWORD) {++libraries;return nullptr;}
HDC source=nullptr;
unsigned releases=0;
unsigned displayId=1;
HMONITOR monitorFromRect(const RECT*,DWORD){return reinterpret_cast<HMONITOR>(1);}
BOOL monitorInfo(HMONITOR,MONITORINFOEXW* info) {
    info->rcMonitor={-10,-7,2,1};
    swprintf_s(info->szDevice,L"DISPLAY%u",displayId);
    return TRUE;
}
HDC screen(HWND){return source;}
int release(HWND,HDC){++releases;return 1;}
}

std::shared_ptr<Frame> captureDesktop(std::wstring& error) {
    ++fake::captures;error.clear();
    return std::make_shared<Frame>(Frame{90,20,std::vector<uint32_t>(1800,0xff123456)});
}

#define GetDisplayConfigBufferSizes fake::sizes
#define QueryDisplayConfig fake::topology
#define DisplayConfigGetDeviceInfo fake::metadata
#define GetSystemMetrics fake::metrics
#define LoadLibraryExW fake::load
#define MonitorFromRect fake::monitorFromRect
#define GetMonitorInfoW fake::monitorInfo
#define GetDC fake::screen
#define ReleaseDC fake::release
#include "hdr.cpp"
#undef ReleaseDC
#undef GetDC
#undef GetMonitorInfoW
#undef MonitorFromRect
#undef LoadLibraryExW
#undef GetSystemMetrics
#undef DisplayConfigGetDeviceInfo
#undef QueryDisplayConfig
#undef GetDisplayConfigBufferSizes

static void testDetection() {
    std::wstring error=L"stale",warning=L"stale";
    CHECK(captureScreen(error,warning) && error.empty() && warning.empty());
    CHECK(fake::captures==1 && fake::libraries==0);
    fake::hdr=true;
    for(bool legacy:{false,true}) {
        fake::legacy=legacy;
        vector<Output> monitors;
        CHECK(hdrOutputs(monitors) && monitors.size()==2);
        CHECK(monitors[0].name==L"DISPLAY0" && monitors[0].white==1.25f);
        CHECK(monitors[1].name==L"DISPLAY2" && monitors[1].white==2.5f);
    }
    auto result=captureScreen(error,warning);
    CHECK(result && result->pixels[0]==0xff123456 && !warning.empty() && error.empty());
    CHECK(fake::captures==2 && fake::libraries==2);
    fake::missingWhite=true;
    CHECK(captureScreen(error,warning) && !warning.empty() && error.empty());
    CHECK(fake::captures==3 && fake::libraries==2);
    puts("HDR output detection / mixed display white levels / GDI warnings: PASS");
}

using DirectX::PackedVector::XMConvertFloatToHalf;
static uint32_t sample(const ToneMap& map,float r,float g,float b) {
    uint16_t rgba[]={XMConvertFloatToHalf(r),XMConvertFloatToHalf(g),XMConvertFloatToHalf(b),0};
    return map.pixel(rgba);
}
static void testColor() {
    for(float white:{1.f,1.25f,2.f,2.5375f,5.f}) {
        ToneMap map(white,white*1.01f);
        CHECK(sample(map,white,white,white)==0xffffffff);
        CHECK(sample(map,0,0,0)==0xff000000);
        CHECK(sample(map,0,white,0)==0xff00ff00);
        // Linear 0.5 encodes to 187.516. Rounding a non-binary SDR level
        // to FP16 can fall on either side of the 187/188 threshold.
        const auto middle=sample(map,white*.5f,white*.5f,white*.5f);
        CHECK(middle==0xffbbbbbb || middle==0xffbcbcbc);
        CHECK(sample(map,-1,0,white)==0xff0000ff);
        uint16_t bad[4]={0xfc00,0x7c00,0x7fff,0x7c00};
        CHECK(map.pixel(bad)==0xff000000);
        for(int k=0;k<=255;++k) {
            float s=k/255.f;
            float x=white*(s<=.04045f?s/12.92f:std::pow((s+.055f)/1.055f,2.4f));
            CHECK(std::abs(int(sample(map,x,x,x)&255)-k)<=1);
        }
        ToneMap hdr(white,white*8);
        auto grey=[&](float v){return sample(hdr,v*white,v*white,v*white)&255;};
        CHECK(grey(1)>=243 && grey(1)<grey(2) && grey(2)<grey(4) && grey(4)<grey(8) && grey(8)==255);
        CHECK(grey(.5f)==(middle&255));
        auto bright=sample(hdr,8*white,2*white,0);
        CHECK(((bright>>16)&255)==255 && ((bright>>8)&255)==137 && (bright&255)==0);
    }
    puts("SDR ramps, mixed highlights, scRGB gamut and white normalization: PASS");
}
static void testGeometry() {
    constexpr uint32_t R=0xffff0000,G=0xff00ff00,B=0xff0000ff,C=0xff00ffff,M=0xffff00ff,Y=0xffffff00;
    constexpr uint16_t s=0x4000; // 2.0 scRGB, SDR white in this synthetic monitor
    const uint16_t rows[2][16]={
        {s,0,0,0x7bff, 0,s,0,0, 0,0,s,0, 0x7bff,0x7bff,0x7bff,0},
        {0,s,s,0, s,0,s,0, s,s,0,0, 0x7bff,0x7bff,0x7bff,0}
    };
    const auto data=reinterpret_cast<const BYTE*>(rows);
    CHECK(brightest(data,32,3,2)==s);
    auto check=[&](DXGI_MODE_ROTATION rotation,int w,int h,const vector<uint32_t>& expected) {
        const POINT origin{-5,-3};
        const RECT monitor{-4,-2,-4+w,-2+h};
        Frame target{8,6,vector<uint32_t>(48,0xff151515)};
        CHECK(composite(target,origin,monitor,rotation,data,32,3,2,2));
        for(int y=0;y<6;++y)for(int x=0;x<8;++x) {
            auto expectedColor=x>=1 && y>=1 && x<=w && y<=h ? expected[(y-1)*w+x-1] : 0xff151515;
            CHECK(target.pixels[y*8+x]==expectedColor);
        }
        const auto before=target.pixels;
        CHECK(!composite(target,origin,monitor,rotation,data,22,3,2,2));
        CHECK(!composite(target,origin,monitor,rotation,data,32,2,2,2));
        CHECK(!composite(target,{0,0},monitor,rotation,data,32,3,2,2));
        CHECK(target.pixels==before);
    };
    check(DXGI_MODE_ROTATION_IDENTITY,3,2,{R,G,B,C,M,Y});
    check(DXGI_MODE_ROTATION_ROTATE90,2,3,{C,R,M,G,Y,B});
    check(DXGI_MODE_ROTATION_ROTATE180,3,2,{Y,M,C,B,G,R});
    check(DXGI_MODE_ROTATION_ROTATE270,2,3,{B,Y,G,M,R,C});
    puts("Negative virtual origin, row padding, rotation and bounds: PASS");
}
static void testMixedDesktop() {
    // A landscape HDR screen to the left, SDR in the middle, and portrait
    // HDR on the right. Different white levels should produce identical grey.
    const POINT origin{-2,0};
    Frame desk{5,2,vector<uint32_t>(10,0xff314159)};
    const uint16_t left[]={0x3c00,0x3c00,0x3c00,0, 0x4000,0x4000,0x4000,0};
    const uint16_t right[]={0x4000,0x4000,0x4000,0, 0x4400,0x4400,0x4400,0};
    CHECK(composite(desk,origin,{-2,0,0,1},DXGI_MODE_ROTATION_IDENTITY,
                    reinterpret_cast<const BYTE*>(left),16,2,1,2));
    CHECK(composite(desk,origin,{2,0,3,2},DXGI_MODE_ROTATION_ROTATE90,
                    reinterpret_cast<const BYTE*>(right),16,2,1,4));
    CHECK(desk.pixels[0]==0xffbcbcbc && desk.pixels[0]==desk.pixels[4]);
    CHECK(desk.pixels[1]==0xffffffff && desk.pixels[1]==desk.pixels[9]);
    for(int i:{2,3,5,6,7,8})CHECK(desk.pixels[i]==0xff314159);
    puts("Mixed SDR/HDR desktop, different whites + rotations, untouched SDR pixels: PASS");
}
static void testHdrCrop() {
    // Inverse rotation of a half-open desktop crop must select exactly the
    // same pixels as rendering the complete texture and cropping afterwards.
    constexpr UINT w=8,h=6,pitch=8*w;
    uint16_t rgba[h][w][4]{};
    for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x)
        rgba[y][x][1]=XMConvertFloatToHalf(float(y*w+x)/24.f);
    const auto raw=reinterpret_cast<BYTE*>(rgba);
    ToneMap fixed(2,12.5f);
    for(auto rotation:{DXGI_MODE_ROTATION_IDENTITY,DXGI_MODE_ROTATION_ROTATE90,
                       DXGI_MODE_ROTATION_ROTATE180,DXGI_MODE_ROTATION_ROTATE270}) {
        const bool vertical=rotation==DXGI_MODE_ROTATION_ROTATE90 || rotation==DXGI_MODE_ROTATION_ROTATE270;
        RECT monitor{-13,-5,-13+(vertical?6:8),-5+(vertical?8:6)};
        Frame full;
        sizeFrame(full,monitor);
        CHECK(composite(full,{-13,-5},monitor,rotation,raw,pitch,w,h,2,&fixed));
        for(RECT area:{RECT{-12,-3,-9,-1},monitor,RECT{-13,-5,-12,-4}}) {
            D3D11_BOX box{};
            CHECK(textureBox(monitor,area,rotation,box));
            CHECK(box.left<box.right && box.right<=w && box.top<box.bottom && box.bottom<=h);
            CHECK(box.front==0 && box.back==1);
            Frame cropped;
            sizeFrame(cropped,area);
            CHECK(composite(cropped,{area.left,area.top},area,rotation,raw+box.top*pitch+box.left*8,
                  pitch,box.right-box.left,box.bottom-box.top,2,&fixed));
            for(int y=0;y<cropped.height;++y)for(int x=0;x<cropped.width;++x) {
                const int offset=(y+area.top-monitor.top)*full.width+x+area.left-monitor.left;
                CHECK(cropped.pixels[y*cropped.width+x]==full.pixels[offset]);
            }
        }
        D3D11_BOX box{};
        CHECK(!textureBox(monitor,{-14,-3,-10,-2},rotation,box));
        CHECK(!textureBox(monitor,{-11,-3,-11,-2},rotation,box));
    }
    // A bright HDR highlight scrolling into frame must not change the background.
    Frame frame{8,6,vector<uint32_t>(48)};
    CHECK(composite(frame,{0,0},{0,0,8,6},DXGI_MODE_ROTATION_IDENTITY,raw,pitch,w,h,2,&fixed));
    const auto before=frame.pixels;
    rgba[0][0][0]=XMConvertFloatToHalf(12.5f);
    CHECK(composite(frame,{0,0},{0,0,8,6},DXGI_MODE_ROTATION_IDENTITY,raw,pitch,w,h,2,&fixed));
    CHECK(frame.pixels.front()!=before.front() && std::equal(before.begin()+1,before.end(),frame.pixels.begin()+1));
    puts("HDR selection / all rotations, one-pixel edges and stable scrolling luminance: PASS");
}
static void testRegion() {
    // Only an in-memory bitmap is ever returned by the mocked screen DC.
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=12;
    info.bmiHeader.biHeight=-8;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    fake::source=CreateCompatibleDC(nullptr);
    CHECK(fake::source);
    void* data=nullptr;
    auto bitmap=CreateDIBSection(fake::source,&info,DIB_RGB_COLORS,&data,nullptr,0);
    CHECK(bitmap && data);
    auto old=SelectObject(fake::source,bitmap);
    CHECK(old && SetViewportOrgEx(fake::source,10,7,nullptr));
    auto pixels=static_cast<uint32_t*>(data);
    for(unsigned i=0;i<96;++i)pixels[i]=i*733u;
    RegionCapture capture;
    Frame out;
    wstring error;
    const RECT region{-8,-4,-2,-1};
    CHECK(!capture.read(out,error) && !error.empty());
    CHECK(!capture.open({-11,-4,-2,-1},error) && !error.empty());
    CHECK(!capture.open({-9,-4,-9,-1},error) && !error.empty());
    fake::hdr=true;fake::displayId=1;fake::missingWhite=true;
    CHECK(capture.open(region,error) && error.empty()); // An unrelated HDR monitor lacks metadata.
    CHECK(capture.read(out,error) && error.empty());
    CHECK(out.width==6 && out.height==3 && out.pixels.size()==18);
    for(int y=0;y<3;++y)for(int x=0;x<6;++x)
        CHECK(out.pixels[y*6+x]==(0xff000000|pixels[(y+3)*12+x+2]));
    pixels[38]=0x00123456;
    auto storage=out.pixels.data();
    CHECK(capture.read(out,error) && out.pixels[0]==0xff123456 && storage==out.pixels.data());
    CHECK(capture.open({-10,-7,2,1},error) && fake::releases==1);
    CHECK(capture.read(out,error) && out.width==12 && out.height==8);
    capture.close();capture.close();
    CHECK(fake::releases==2 && !capture.read(out,error) && !error.empty());
    fake::displayId=0;
    CHECK(!capture.open(region,error) && !error.empty());
    fake::missingWhite=false;
    CHECK(!capture.open(region,error) && error.find(L"HDR")!=wstring::npos);
    CHECK(fake::releases==2); // Never silently fall back to an SDR crop on HDR failure.
    SelectObject(fake::source,old);
    DeleteObject(bitmap);
    DeleteDC(fake::source);
    fake::source=nullptr;
    puts("RegionCapture / synthetic cropped BitBlt, reuse, reopen, bounds and HDR failure: PASS");
}
int main() {
    try {testDetection();testColor();testGeometry();testMixedDesktop();testHdrCrop();testRegion();return 0;}
    catch(const std::exception& e){printf("HDR TEST FAILED: %s\n",e.what());return 1;}
}
