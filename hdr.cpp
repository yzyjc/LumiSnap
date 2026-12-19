#include "hdr.h"
#include "imaging.h"
#include <d3d11.h>
#include <dxgi1_6.h>
#include <DirectXPackedVector.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")

namespace {
using Microsoft::WRL::ComPtr;
using std::wstring;
using std::vector;

struct Output {
    wstring name;
    float white;
    bool done=false;
};

template<class Info,class Path>
bool query(Info& info,DISPLAYCONFIG_DEVICE_INFO_TYPE type,const Path& path) {
    info.header={type,sizeof(Info),path.adapterId,path.id};
    return DisplayConfigGetDeviceInfo(&info.header)==ERROR_SUCCESS;
}

// Match the display source's GDI name to DXGI, but query white on the TARGET.
// One source can have multiple targets in a cloned display configuration.
bool hdrOutputs(vector<Output>& outputs,const wchar_t* only=nullptr) {
    vector<DISPLAYCONFIG_PATH_INFO> paths;
    vector<DISPLAYCONFIG_MODE_INFO> modes;
    LONG status=ERROR_INSUFFICIENT_BUFFER;
    for(int retry=0;retry<3 && status==ERROR_INSUFFICIENT_BUFFER;++retry) {
        UINT32 n=0,m=0;
        if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&n,&m)!=ERROR_SUCCESS) return false;
        paths.resize(n);modes.resize(m);
        status=QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&n,paths.data(),&m,modes.data(),nullptr);
        if(status==ERROR_SUCCESS)paths.resize(n);
    }
    if(status!=ERROR_SUCCESS || paths.empty())return false;
    bool known=true,matched=!only;
    for(const auto& path:paths) {
        const auto& target=path.targetInfo;
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        if(only) {
            if(!query(source,DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,path.sourceInfo) ||
               _wcsicmp(source.viewGdiDeviceName,only))continue;
            matched=true;
        }
#if defined(NTDDI_WIN11_GA) && NTDDI_VERSION >= NTDDI_WIN11_GA
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 active{};
        if(query(active,DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO_2,target)) {
            if(active.activeColorMode!=DISPLAYCONFIG_ADVANCED_COLOR_MODE_HDR)continue;
        } else
#endif
        {
            DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color{};
            if(!query(color,DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO,target)) {
                known=false;continue;
            }
            if(!color.advancedColorEnabled || color.wideColorEnforced)continue;
        }
        DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
        if((!only && !query(source,DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,path.sourceInfo)) ||
           !query(white,DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL,target) || !white.SDRWhiteLevel) {
            known=false;continue;
        }
        bool duplicate=false;
        for(auto& o:outputs)if(!_wcsicmp(o.name.c_str(),source.viewGdiDeviceName))duplicate=true;
        // scRGB 1.0 is 80 nits. DISPLAYCONFIG reports SDR white in 1/1000 of this unit.
        if(!duplicate)outputs.push_back({source.viewGdiDeviceName,white.SDRWhiteLevel/1000.f});
    }
    return known && matched;
}

float half(uint16_t h) {
    return DirectX::PackedVector::XMConvertHalfToFloat(h);
}

// RGBA16F rows may have driver-supplied padding. Compare positive finite half
// encodings directly: they have the same ordering as the underlying values.
uint16_t brightest(const BYTE* data,UINT pitch,UINT w,UINT h) {
    uint16_t peak=0;
    for(UINT y=0;y<h;++y) {
        auto p=reinterpret_cast<const uint16_t*>(data+size_t(y)*pitch);
        for(UINT x=0;x<w;++x,p+=4) {
            for(int c=0;c<3;++c)if(p[c]<0x7c00 && p[c]>peak)peak=p[c];
        }
    }
    return peak;
}

struct ToneMap {
    // Build tables once per shot. The per-pixel loop needs no pow/log or F16C.
    struct Sample {float value,scale;};
    vector<Sample> table;
    BYTE srgb[8193]{};
    ToneMap(float white,float maxChannel):table(65536) {
        for(int i=0;i<=8192;++i) {
            float v=i/8192.f;
            float s=v<=0.0031308f ? 12.92f*v : 1.055f*std::pow(v,1.f/2.4f)-.055f;
            srgb[i]=BYTE(s*255.f+.5f);
        }
        const float peak=maxChannel/white;
        // Keep a normal desktop (including FP16 rounding noise) at full white.
        // Only reserve highlight headroom when there is actual HDR content.
        const bool highlights=peak>1.04f;
        const float limit=std::max(peak,2.f);
        for(unsigned i=0;i<0x7c00;++i) {
            const float x=half(uint16_t(i))/white;
            float out=std::min(x,1.f);
            if(highlights && x>.8f) {
                // Smoothly bend the upper fifth of SDR towards 90% linear
                // white (~244 sRGB), then use a logarithmic highlight rolloff.
                const float t=x-.8f;
                out=x<=1.f ? .8f+t*(1.f-2.5f*t) :
                    .9f+.1f*std::log(x)/std::log(limit);
            }
            table[i]={x,x>0.f ? std::min(out,1.f)/x : 1.f};
        }
        // Negative scRGB components and non-finite values map to black.
    }
    uint32_t pixel(const uint16_t* p) const {
        const auto r=table[p[0]],g=table[p[1]],b=table[p[2]];
        // One scale for RGB preserves the hue of saturated highlights.
        const auto& brightestRG=r.value>g.value?r:g;
        const float gain=8192.f*(brightestRG.value>b.value?brightestRG.scale:b.scale);
        auto code=[&](float v){return uint32_t(srgb[std::min(8192,int(v*gain+.5f))]);};
        return 0xff000000u | (code(r.value)<<16) | (code(g.value)<<8) | code(b.value);
    }
};

bool composite(Frame& dest,POINT origin,RECT monitor,DXGI_MODE_ROTATION rotation,
               const BYTE* data,UINT pitch,UINT w,UINT h,float white,const ToneMap* fixed=nullptr) {
    const int64_t left=int64_t(monitor.left)-origin.x,top=int64_t(monitor.top)-origin.y;
    const bool portrait=rotation==DXGI_MODE_ROTATION_ROTATE90 || rotation==DXGI_MODE_ROTATION_ROTATE270;
    const int64_t width=portrait?h:w,height=portrait?w:h;
    if(!data || !w || !h || pitch<uint64_t(w)*8 || pitch%2 || !(white>0.f)
       || left<0 || top<0 || left+width>dest.width || top+height>dest.height
       || int64_t(monitor.right)-monitor.left!=width || int64_t(monitor.bottom)-monitor.top!=height
       || dest.pixels.size()!=size_t(dest.width)*dest.height)return false;
    // A duplicated texture is unrotated even when the desktop is portrait.
    // Traverse input rows sequentially and transform the destination strides.
    int64_t base=top*dest.width+left,dx=1,dy=dest.width;
    switch(rotation) {
    case DXGI_MODE_ROTATION_IDENTITY:break;
    case DXGI_MODE_ROTATION_ROTATE90:
        base+=width-1;dx=dest.width;dy=-1;break;
    case DXGI_MODE_ROTATION_ROTATE180:
        base+=(height-1)*dest.width+width-1;dx=-1;dy=-dest.width;break;
    case DXGI_MODE_ROTATION_ROTATE270:
        base+=(height-1)*dest.width;dx=-dest.width;dy=1;break;
    default:return false;
    }
    std::optional<ToneMap> adaptive;
    if(!fixed)adaptive.emplace(white,half(brightest(data,pitch,w,h)));
    const ToneMap& map=fixed?*fixed:*adaptive;
    for(UINT y=0;y<h;++y) {
        auto src=reinterpret_cast<const uint16_t*>(data+size_t(y)*pitch);
        auto dst=dest.pixels.data()+base+y*dy;
        for(UINT x=0;x<w;++x,src+=4)dst[x*dx]=map.pixel(src);
    }
    return true;
}

// Resolve both libraries only during an HDR capture, never on tray startup.
struct SystemLibrary {
    HMODULE module;
    explicit SystemLibrary(const wchar_t* name):module(LoadLibraryExW(name,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)){}
    ~SystemLibrary(){if(module)FreeLibrary(module);}
    SystemLibrary(const SystemLibrary&)=delete;
    SystemLibrary& operator=(const SystemLibrary&)=delete;
    template<class T> T proc(const char* name) const {
        const auto address=module?GetProcAddress(module,name):nullptr;
        T fn;
        static_assert(sizeof(address)==sizeof(fn));
        std::memcpy(&fn,&address,sizeof(fn));
        return fn;
    }
};

bool duplicate(ID3D11Device* device,IDXGIOutput* output,ComPtr<IDXGIOutputDuplication>& duplication) {
    ComPtr<IDXGIOutput5> v5;
    const DXGI_FORMAT formats[]={DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_B8G8R8A8_UNORM};
    return SUCCEEDED(output->QueryInterface(IID_PPV_ARGS(&v5))) &&
           SUCCEEDED(v5->DuplicateOutput1(device,0,_countof(formats),formats,&duplication));
}

struct ReleaseFrame {
    IDXGIOutputDuplication* d;
    ~ReleaseFrame(){d->ReleaseFrame();}
};
struct UnmapTexture {
    ID3D11DeviceContext* ctx;ID3D11Texture2D* tex;
    ~UnmapTexture(){ctx->Unmap(tex,0);}
};

bool readOutput(ID3D11Device* device,ID3D11DeviceContext* context,IDXGIOutput* output,
                RECT bounds,Frame& dest,POINT origin,float white) {
    ComPtr<IDXGIOutputDuplication> duplication;
    if(!duplicate(device,output,duplication))return false;
    DXGI_OUTDUPL_DESC mode{};
    duplication->GetDesc(&mode);
    ComPtr<IDXGIResource> resource;
    const ULONGLONG deadline=GetTickCount64()+250;
    for(;;) {
        const ULONGLONG now=GetTickCount64();
        if(now>=deadline)return false;
        DXGI_OUTDUPL_FRAME_INFO info{};
        if(FAILED(duplication->AcquireNextFrame(UINT(deadline-now),&info,&resource)))return false;
        if(info.LastPresentTime.QuadPart)break;
        // The first update may contain only mouse metadata.
        resource.Reset();
        if(FAILED(duplication->ReleaseFrame()))return false;
    }
    ReleaseFrame release{duplication.Get()};
    ComPtr<ID3D11Texture2D> texture,staging;
    if(FAILED(resource.As(&texture)))return false;
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    // Never apply a linear scRGB transfer to an already-quantized 8-bit frame.
    if(desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT)return false;
    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=desc.MiscFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if(FAILED(device->CreateTexture2D(&desc,nullptr,&staging)))return false;
    context->CopyResource(staging.Get(),texture.Get());
    D3D11_MAPPED_SUBRESOURCE image{};
    if(FAILED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&image)))return false;
    UnmapTexture unmap{context,staging.Get()};
    return composite(dest,origin,bounds,mode.Rotation,static_cast<const BYTE*>(image.pData),
                     image.RowPitch,desc.Width,desc.Height,white);
}

struct GraphicsApi {
    SystemLibrary dxgi{L"dxgi.dll"},d3d{L"d3d11.dll"};
    decltype(&D3D11CreateDevice) createDevice=d3d.proc<decltype(&D3D11CreateDevice)>("D3D11CreateDevice");
    ComPtr<IDXGIFactory1> factory;
    bool init() {
        auto createFactory=dxgi.proc<decltype(&CreateDXGIFactory1)>("CreateDXGIFactory1");
        return createFactory && createDevice && SUCCEEDED(createFactory(IID_PPV_ARGS(&factory)));
    }
    bool openDevice(IDXGIAdapter1* adapter,ComPtr<ID3D11Device>& device,ComPtr<ID3D11DeviceContext>& context) {
        return SUCCEEDED(createDevice(adapter,D3D_DRIVER_TYPE_UNKNOWN,nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context));
    }
};

bool readHdr(vector<Output>& displays,Frame& dest,POINT origin,bool single) {
    GraphicsApi api;
    if(!api.init())return false;
    size_t left=displays.size();
    for(UINT i=0;left;++i) {
        ComPtr<IDXGIAdapter1> adapter;
        if(FAILED(api.factory->EnumAdapters1(i,&adapter)))break;
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        for(UINT j=0;left;++j) {
            ComPtr<IDXGIOutput> output;
            if(FAILED(adapter->EnumOutputs(j,&output)))break;
            DXGI_OUTPUT_DESC desc{};
            if(FAILED(output->GetDesc(&desc)) || !desc.AttachedToDesktop)continue;
            for(auto& d:displays) {
                if(d.done || _wcsicmp(d.name.c_str(),desc.DeviceName))continue;
                const RECT area=desc.DesktopCoordinates;
                if(single && (area.left!=origin.x || area.top!=origin.y ||
                   area.right-area.left!=dest.width || area.bottom-area.top!=dest.height))return false;
                // A hybrid system may drive the panel with the integrated GPU.
                if(!device && !api.openDevice(adapter.Get(),device,context))break;
                if(readOutput(device.Get(),context.Get(),output.Get(),area,dest,origin,d.white)) {
                    d.done=true;--left;
                }
            }
        }
    }
    return !left && api.factory->IsCurrent();
}

bool containsRect(RECT outside,RECT inside) {
    return outside.left<=inside.left && inside.left<inside.right && inside.right<=outside.right
        && outside.top<=inside.top && inside.top<inside.bottom && inside.bottom<=outside.bottom;
}

// Invert the rotation applied by composite(). All boxes are half-open.
bool textureBox(RECT screen,RECT region,DXGI_MODE_ROTATION rotation,D3D11_BOX& box) {
    if(!containsRect(screen,region))return false;
    const UINT w=UINT(screen.right)-UINT(screen.left),h=UINT(screen.bottom)-UINT(screen.top);
    const UINT l=UINT(region.left)-UINT(screen.left),t=UINT(region.top)-UINT(screen.top);
    const UINT r=UINT(region.right)-UINT(screen.left),b=UINT(region.bottom)-UINT(screen.top);
    switch(rotation) {
    case DXGI_MODE_ROTATION_IDENTITY:box={l,t,0,r,b,1};break;
    case DXGI_MODE_ROTATION_ROTATE90:box={t,w-r,0,b,w-l,1};break;
    case DXGI_MODE_ROTATION_ROTATE180:box={w-r,h-b,0,w-l,h-t,1};break;
    case DXGI_MODE_ROTATION_ROTATE270:box={h-b,l,0,h-t,r,1};break;
    default:return false;
    }
    return true;
}

void sizeFrame(Frame& frame,RECT bounds) {
    const int w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
    frame.pixels.resize(size_t(w)*h);
    frame.width=w;
    frame.height=h;
}

// Keep all GPU resources and the white point fixed for an entire scroll.
// A stable 1000-nit shoulder avoids brightness changes between overlapping rows.
struct HdrRegion {
    GraphicsApi api;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIOutputDuplication> duplication;
    ComPtr<ID3D11Texture2D> staging;
    DXGI_MODE_ROTATION rotation{};
    D3D11_BOX box{};
    UINT textureWidth=0,textureHeight=0;
    float white;
    ToneMap map;
    explicit HdrRegion(float level):white(level),map(level,std::max(level*2.f,12.5f)){}
    bool init(HMONITOR monitor,RECT bounds) {
        if(!api.init())return false;
        for(UINT i=0;;++i) {
            ComPtr<IDXGIAdapter1> adapter;
            if(FAILED(api.factory->EnumAdapters1(i,&adapter)))return false;
            for(UINT j=0;;++j) {
                ComPtr<IDXGIOutput> output;
                if(FAILED(adapter->EnumOutputs(j,&output)))break;
                DXGI_OUTPUT_DESC desc{};
                if(FAILED(output->GetDesc(&desc)) || !desc.AttachedToDesktop || desc.Monitor!=monitor)continue;
                if(!api.openDevice(adapter.Get(),device,context) ||
                   !duplicate(device.Get(),output.Get(),duplication))return false;
                DXGI_OUTDUPL_DESC mode{};
                duplication->GetDesc(&mode);
                rotation=mode.Rotation;
                const RECT screen=desc.DesktopCoordinates;
                if(!textureBox(screen,bounds,rotation,box))return false;
                textureWidth=screen.right-screen.left;
                textureHeight=screen.bottom-screen.top;
                if(rotation==DXGI_MODE_ROTATION_ROTATE90 || rotation==DXGI_MODE_ROTATION_ROTATE270)
                    std::swap(textureWidth,textureHeight);
                D3D11_TEXTURE2D_DESC crop{};
                crop.Width=box.right-box.left;
                crop.Height=box.bottom-box.top;
                crop.MipLevels=crop.ArraySize=crop.SampleDesc.Count=1;
                crop.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
                crop.Usage=D3D11_USAGE_STAGING;
                crop.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                return SUCCEEDED(device->CreateTexture2D(&crop,nullptr,&staging));
            }
        }
    }
    bool read(RECT bounds,Frame& result,wstring& error) {
        ComPtr<IDXGIResource> resource;
        DXGI_OUTDUPL_FRAME_INFO info{};
        HRESULT hr=duplication->AcquireNextFrame(45,&info,&resource);
        if(hr==DXGI_ERROR_WAIT_TIMEOUT)return false;
        if(FAILED(hr)) {
            error=L"HDR 捕获已中断，请检查显示模式后重试";return false;
        }
        ReleaseFrame release{duplication.Get()};
        if(!info.LastPresentTime.QuadPart)return false; // Cursor only.
        ComPtr<ID3D11Texture2D> texture;
        if(FAILED(resource.As(&texture))) {
            error=L"无法读取 HDR 桌面纹理";return false;
        }
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if(desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT) {
            error=L"当前显示模式不支持浮点 HDR 截图，请切换至窗口模式重试";return false;
        }
        if(desc.Width!=textureWidth || desc.Height!=textureHeight || desc.SampleDesc.Count!=1 ||
           !api.factory->IsCurrent()) {
            error=L"显示配置已改变，请重新框选截图区域";return false;
        }
        // Copy only the selection over the GPU/CPU boundary, never the full desktop.
        context->CopySubresourceRegion(staging.Get(),0,0,0,0,texture.Get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE image{};
        if(FAILED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&image))) {
            error=L"无法读取选区的 HDR 图像";return false;
        }
        UnmapTexture unmap{context.Get(),staging.Get()};
        sizeFrame(result,bounds);
        if(!composite(result,{bounds.left,bounds.top},bounds,rotation,
            static_cast<const BYTE*>(image.pData),image.RowPitch,box.right-box.left,
            box.bottom-box.top,white,&map)) {
            error=L"HDR 选区尺寸与屏幕不符，请重新框选";return false;
        }
        return true;
    }
};
} // namespace

struct RegionCapture::State {
    RECT bounds{};
    std::unique_ptr<HdrRegion> hdr;
    HDC screen=nullptr,memory=nullptr;
    HBITMAP dib=nullptr;
    HGDIOBJ old=nullptr;
    void* pixels=nullptr;
    ~State() {
        if(old)SelectObject(memory,old);
        if(dib)DeleteObject(dib);
        if(memory)DeleteDC(memory);
        if(screen)ReleaseDC(nullptr,screen);
    }
    bool initSdr() {
        screen=GetDC(nullptr);
        if(!screen || !(memory=CreateCompatibleDC(screen)))return false;
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=bounds.right-bounds.left;
        info.bmiHeader.biHeight=bounds.top-bounds.bottom;
        info.bmiHeader.biPlanes=1;
        info.bmiHeader.biBitCount=32;
        info.bmiHeader.biCompression=BI_RGB;
        dib=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
        if(!dib || !pixels)return false;
        old=SelectObject(memory,dib);
        return old!=nullptr;
    }
    bool readSdr(Frame& result,wstring& error) {
        if(!BitBlt(memory,0,0,bounds.right-bounds.left,bounds.bottom-bounds.top,
                   screen,bounds.left,bounds.top,SRCCOPY | CAPTUREBLT) || !GdiFlush()) {
            error=L"无法读取屏幕选区，请重新框选";return false;
        }
        sizeFrame(result,bounds);
        const auto* src=static_cast<const uint32_t*>(pixels);
        for(size_t i=0;i<result.pixels.size();++i)result.pixels[i]=src[i]|0xff000000u;
        return true;
    }
};

RegionCapture::RegionCapture()=default;
RegionCapture::~RegionCapture()=default;
void RegionCapture::close(){state.reset();}

bool RegionCapture::open(RECT screenBounds,wstring& error) {
    close();error.clear();
    HMONITOR monitor=MonitorFromRect(&screenBounds,MONITOR_DEFAULTTONULL);
    MONITORINFOEXW info{};
    info.cbSize=sizeof(info);
    if(!monitor || !GetMonitorInfoW(monitor,&info) || !containsRect(info.rcMonitor,screenBounds)) {
        error=L"请在同一台显示器内框选有效区域";return false;
    }
    const uint64_t width=int64_t(screenBounds.right)-screenBounds.left;
    const uint64_t height=int64_t(screenBounds.bottom)-screenBounds.top;
    if(width*height>UINT_MAX/4) {
        error=L"选区过大，请缩小范围";return false;
    }
    try {
        auto session=std::make_unique<State>();
        session->bounds=screenBounds;
        vector<Output> displays;
        if(!hdrOutputs(displays,info.szDevice)) {
            error=L"无法获取所选屏幕的颜色参数，请检查显示设置";return false;
        }
        if(!displays.empty()) {
            session->hdr=std::make_unique<HdrRegion>(displays.front().white);
            if(!session->hdr->init(monitor,screenBounds)) {
                error=L"无法启动 HDR 桌面捕获，请关闭其他录屏程序后重试";return false;
            }
        } else if(!session->initSdr()) {
            error=L"无法创建选区截图，请检查可用内存";return false;
        }
        state=std::move(session);
        return true;
    } catch(const std::bad_alloc&) {
        error=L"内存不足，无法启动长截图";return false;
    }
}

bool RegionCapture::read(Frame& result,wstring& error) {
    error.clear();
    if(!state) {
        error=L"尚未开始截取选区";return false;
    }
    try {
        if(state->hdr)return state->hdr->read(state->bounds,result,error);
        return state->readSdr(result,error);
    } catch(const std::bad_alloc&) {
        error=L"内存不足，无法读取选区";return false;
    }
}

std::shared_ptr<Frame> captureScreen(wstring& error,wstring& warning) {
    error.clear();warning.clear();
    try {
        vector<Output> displays;
        if(!hdrOutputs(displays))warning=L"无法确认部分屏幕的 HDR 参数，已使用兼容截图";
        if(displays.empty())return captureDesktop(error);
        const POINT origin{GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN)};
        const int w=GetSystemMetrics(SM_CXVIRTUALSCREEN),h=GetSystemMetrics(SM_CYVIRTUALSCREEN);
        const bool single=GetSystemMetrics(SM_CMONITORS)==1 && displays.size()==1;
        std::shared_ptr<Frame> result;
        if(single && w>0 && h>0 && uint64_t(w)*h<=UINT_MAX/4) {
            result=std::make_shared<Frame>();
            result->width=w;result->height=h;result->pixels.resize(size_t(w)*h);
        } else {
            // Preserve SDR regions exactly, including virtual desktops with gaps.
            result=captureDesktop(error);
            if(!result)return {};
        }
        if(result->width==w && result->height==h && readHdr(displays,*result,origin,single))return result;
        warning=L"部分 HDR 屏幕使用了兼容截图，高光可能偏亮";
        if(!single)return result;
    } catch(const std::bad_alloc&) {
        warning=L"HDR 转换内存不足，已使用兼容截图";
    }
    return captureDesktop(error);
}
