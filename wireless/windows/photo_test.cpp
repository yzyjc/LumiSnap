#include "photo.h"
#include "preview.h"
#include <gdiplus.h>
#include "../../mobile.h"
#include <cassert>
#include <fstream>
#pragma comment(lib,"gdiplus.lib")
int main(int argc,char**){
    std::ifstream f("photo.test",std::ios::binary);
    std::string jpg((std::istreambuf_iterator<char>(f)),{});
    assert(!jpg.empty());
    discovery::Key k{};
    for(int i=0;i<16;i++)k[i]=BYTE(i);
    auto secret=discovery::macBytes(k,"photo",123,"fixture");
    auto bad=jpg;
    assert(!linkwifi::decrypt(bad,secret,2));
    assert(linkwifi::decrypt(jpg,secret,1));
    linkwifi::Handle h{CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,DWORD(jpg.size()),nullptr)};
    auto addr=MapViewOfFile(h.h,FILE_MAP_WRITE,0,0,jpg.size());
    assert(addr);memcpy(addr,jpg.data(),jpg.size());UnmapViewOfFile(addr);
    Gdiplus::GdiplusStartupInput opt;ULONG_PTR cookie=0;
    Gdiplus::GdiplusStartup(&cookie,&opt,nullptr);
    auto frame=readMobilePhoto(h.h,unsigned(jpg.size()));
    assert(frame && frame->width==480 && frame->height==640);
    assert((frame->pixels[30*480+20]&255)>230 && ((frame->pixels[30*480+460]>>16)&255)>230);
    Gdiplus::GdiplusShutdown(cookie);
    std::ifstream liveFile("preview.test",std::ios::binary);
    std::string live((std::istreambuf_iterator<char>(liveFile)),{});
    auto wrong=live;
    assert(!linkwifi::decrypt(wrong,secret,2));
    assert(linkwifi::decrypt(live,discovery::macBytes(k,"preview",123,"fixture"),2));
    linkwifi::Preview preview;
    assert(!preview.decode("invalid"));
    for(int i=0;i<50;++i)assert(preview.decode(live));
    assert(preview.frame.width==640 && preview.frame.height==480 && !preview.window);
    assert((preview.frame.pixels.back()&255)>230);
    if(argc>1){
        assert(preview.show(live));
        preview.pump();
        assert(IsWindowVisible(preview.window));
        preview.request();assert(!preview.pending);
        assert(preview.show(std::string("M\1",2)+live));
        assert(!(GetWindowLongW(preview.window,GWL_STYLE)&WS_CAPTION));
        assert(GetWindowLongW(preview.window,GWL_EXSTYLE)&WS_EX_TOPMOST);
        RECT r{};GetClientRect(preview.window,&r);
        preview.frame.width=480;preview.frame.height=640;
        preview.fitRotation(640,480);
        RECT portrait{};GetClientRect(preview.window,&portrait);
        assert(portrait.bottom>portrait.right);
        preview.frame.width=640;preview.frame.height=480;
        preview.fitRotation(480,640);GetClientRect(preview.window,&r);
        assert(r.right>r.bottom-preview.px(136));
        MONITORINFO mi{sizeof(mi)};
        assert(GetMonitorInfoW(MonitorFromWindow(preview.window,MONITOR_DEFAULTTONEAREST),&mi));
        long W=mi.rcWork.right-mi.rcWork.left,H=mi.rcWork.bottom-mi.rcWork.top;
        assert(r.right<=W && r.bottom<=H);
        assert(r.right>=W*.95 || r.bottom>=H*.93);
        printf("PASS landscape %ld x %ld in %ld x %ld work area and rotation restore\n",r.right,r.bottom,W,H);
        auto tap=MAKELPARAM(r.right/2,r.bottom-preview.px(40));
        SendMessageW(preview.window,WM_LBUTTONDOWN,MK_LBUTTON,tap);
        SendMessageW(preview.window,WM_LBUTTONUP,0,tap);
        assert(preview.pending);
        assert(std::string(preview.receipt(true))=="shutter");
        assert(std::string(preview.receipt(true))=="previewed");
        auto title=MAKELPARAM(35,22);
        SendMessageW(preview.window,WM_LBUTTONDBLCLK,0,title);
        assert(IsZoomed(preview.window));
        SendMessageW(preview.window,WM_LBUTTONDBLCLK,0,title);
        assert(!IsZoomed(preview.window));
        puts("PASS borderless, topmost, shutter, maximize and restore");
        SendMessageW(preview.window,WM_CLOSE,0,0);
        assert(!preview.show(live) && !IsWindowVisible(preview.window));
    }
    assert(preview.show(std::string(1,0)) && !preview.token && preview.frame.pixels.empty());
    puts("PASS preview key isolation, 50 frames and cleanup");
    puts("PASS Java to CNG authenticated JPEG, invalid sequence, shared mapping, EXIF rotation and pixels");
}
