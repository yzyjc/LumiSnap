#pragma once
#include <gdiplus.h>
#include "avc.h"
#include "../../ui.h"
#include <windowsx.h>
#include <dwmapi.h>
#pragma comment(lib,"dwmapi.lib")
#include <shlwapi.h>
#include <memory>
#include "../../frame.h"
#pragma comment(lib,"gdiplus.lib")
#pragma comment(lib,"shlwapi.lib")
#pragma comment(lib,"gdi32.lib")
namespace linkwifi {
struct Preview {
    HWND window{};
    ULONG_PTR token{};
    Frame frame;
    bool dismissed=false,allowed=false,pending=false,retry=false,warming=false;
    ULONGLONG lastShot=0;
    std::unique_ptr<AvcDecoder> avc;
    void request(){
        if(allowed && !dismissed && GetTickCount64()-lastShot>=1000){
            pending=true;lastShot=GetTickCount64();
        }
    }
    const char* receipt(bool shown){
        if(!shown)return retry?"fallback":"dismissed";
        if(warming)return "buffering";
        if(allowed && pending){pending=false;return "shutter";}
        return "previewed";
    }
    ~Preview(){stop();}
    void stop(){
        if(window)DestroyWindow(window);
        pressed=hot=drag=0;tracking=false;allowed=pending=retry=warming=false;avc.reset();
        window=nullptr;frame={};dismissed=false;
        if(token)Gdiplus::GdiplusShutdown(token);
        token=0;
    }
    bool decode(const std::string& jpg){
        if(jpg.size()<4 || jpg.size()>512*1024 || BYTE(jpg[0])!=255 || BYTE(jpg[1])!=216)return false;
        if(!token){
            Gdiplus::GdiplusStartupInput input;
            if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok)return false;
        }
        std::unique_ptr<IStream,void(*)(IStream*)> stream(
            SHCreateMemStream((const BYTE*)jpg.data(),UINT(jpg.size())),[](IStream* s){s->Release();});
        if(!stream)return false;
        Gdiplus::Bitmap image(stream.get());
        int w=image.GetWidth(),h=image.GetHeight();
        if(w<=0 || h<=0 || w>640 || h>640)return false;
        Frame next{w,h,{}};
        next.pixels.resize(size_t(w)*h);
        Gdiplus::Bitmap target(w,h,w*4,PixelFormat32bppARGB,(BYTE*)next.pixels.data());
        Gdiplus::Graphics g(&target);
        if(g.DrawImage(&image,0,0,w,h)!=Gdiplus::Ok)return false;
        frame=std::move(next);
        return true;
    }
    float dpi=1;
    int hot=0,pressed=0,drag=0;
    RECT origin{};
    POINT anchor{};
    bool tracking=false;
    int px(int n) const{return int(n*dpi+.5f);}
    int hit(int x,int y,int w,int h){
        if(y<px(56) && x>=w-px(132)){
            return x>=w-px(48)?ui::Close:x>=w-px(90)?ui::Expand:ui::Minimize;
        }
        if(allowed && std::abs(x-w/2)<=px(34) && std::abs(y-h+px(40))<=px(34))return ui::Shot;
        return 0;
    }
    int edges(int x,int y,int w,int h){
        int e=px(6);
        return (x<e?1:x>=w-e?2:0)|(y<e?4:y>=h-e?8:0);
    }
    void bar(HDC dc,int w,int top,int height,bool header){
        RECT area{0,top,w,top+height};
        if(!RectVisible(dc,&area))return;
        Gdiplus::Bitmap bitmap(w,height,PixelFormat32bppPARGB);
        {
            Gdiplus::Graphics g(&bitmap);g.Clear(Gdiplus::Color(ui::white));
            std::vector<ui::Hit> hits;
            ui::Canvas c(g,hits,hot,w,height,dpi);
            float mid=c.h/2;
            using G=ui::Glyph;
            if(header){
                c.icon(G::Camera,29,mid,24,ui::pine);
                c.text(L"手机预览",{50,0,90,c.h},17,ui::dark,true);
                if(c.w>=362){
                    c.box({138,mid-13,79,26},13,ui::mint);
                    c.dot(152,mid,3.5f,0xff139976);
                    c.text(L"已连接",{162,0,52,c.h},12,ui::pine,true);
                }
                c.button(ui::Minimize,{c.w-132,9,38,38},G::Minimize,L"最小化");
                c.button(ui::Expand,{c.w-90,9,38,38},IsZoomed(window)?G::Restore:G::Expand,L"最大化");
                c.button(ui::Close,{c.w-48,9,38,38},G::Close,L"关闭预览");
            }else{
                auto size=std::to_wstring(frame.width)+L" × "+std::to_wstring(frame.height);
                if(allowed){
                    float x=c.w/2;
                    c.dot(x,mid,30,ui::white,ui::pine,2);
                    c.dot(x,mid,25,pressed==ui::Shot?0xff0b4038:hot==ui::Shot?c.theme.hover:ui::pine);
                    c.icon(G::Camera,x,mid,24,ui::white);
                    if(c.w>=365){
                        c.text(L"远程拍照",{20,mid-23,112,24},14,ui::dark,true);
                        c.text(size,{20,mid+1,125,22},12,ui::dim,false,0,true);
                        c.box({c.w-120,mid-13,48,26},6,ui::bg,ui::edge);
                        c.text(L"空格",{c.w-120,mid-13,48,26},12,ui::dim,false,1);
                        c.text(L"拍照",{c.w-62,mid-13,48,26},13,ui::dim);
                    }
                }else{
                    c.icon(G::Screen,27,mid,20,ui::pine);
                    c.text(L"仅预览",{46,0,80,c.h},14,ui::dark,true);
                    c.text(c.w>=470?L"在手机上允许电脑拍照":L"手机控制快门",{16,0,c.w-34,c.h},13,ui::dim,false,2);
                    if(c.w>=470)c.text(size,{110,0,140,c.h},13,ui::dim,false,0,true);
                }
            }
        }
        Gdiplus::Graphics out(dc);out.DrawImage(&bitmap,0,top);
    }
    void paint(HWND h){
        PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);
        RECT r{};GetClientRect(h,&r);
        int w=r.right,top=px(56),bottom=px(allowed?80:54),b=r.bottom-top-bottom;
        if(w>0 && b>0 && frame.width){
            bar(dc,w,0,top,true);bar(dc,w,top+b,bottom,false);
            double scale=(std::min)(double(w)/frame.width,double(b)/frame.height);
            int x=int(frame.width*scale),y=int(frame.height*scale),left=(w-x)/2,t=top+(b-y)/2;
            BITMAPINFO info{};
            auto& hdr=info.bmiHeader;
            hdr.biSize=sizeof(hdr);hdr.biWidth=frame.width;hdr.biHeight=-frame.height;
            hdr.biPlanes=1;hdr.biBitCount=32;
            SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
            StretchDIBits(dc,left,t,x,y,0,0,frame.width,frame.height,
                frame.pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
            ExcludeClipRect(dc,left,t,left+x,t+y);
            RECT mat{0,top,w,top+b};
            SetDCBrushColor(dc,RGB(16,28,32));FillRect(dc,&mat,(HBRUSH)GetStockObject(DC_BRUSH));
        }
        EndPaint(h,&ps);
    }
    void fitRotation(int oldW,int oldH){
        if(!window || !oldW || !oldH || (oldW>oldH)==(frame.width>frame.height) ||
           IsIconic(window) || IsZoomed(window) || drag || pressed)return;
        MONITORINFO mi{sizeof(mi)};RECT before{};
        if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi) ||
            !GetWindowRect(window,&before))return;
        RECT work=mi.rcWork;
        int W=work.right-work.left,H=work.bottom-work.top,chrome=px(allowed?136:110);
        int bw=before.right-before.left,bh=before.bottom-before.top;
        // Preserving pixel area after a portrait shot left a tiny landscape preview.
        double fit=std::min(W*.96/frame.width,(H*.94-chrome)/frame.height);
        double scale=frame.width>frame.height?fit:
            std::min(fit,std::sqrt(double(bw)*std::max(1,bh-chrome)/frame.width/frame.height));
        int w=std::min(W,std::max(px(320),int(frame.width*scale+.5)));
        int h=std::min(H,std::max(px(268),int(frame.height*scale+.5)+chrome));
        int x=std::clamp(int(before.left)+(bw-w)/2,int(work.left),int(work.right)-w);
        int y=std::clamp(int(before.top)+(bh-h)/2,int(work.top),int(work.bottom)-h);
        SetWindowPos(window,nullptr,x,y,w,h,SWP_NOACTIVATE|SWP_NOZORDER);
    }
    void maximize(HWND h){ShowWindow(h,IsZoomed(h)?SW_RESTORE:SW_MAXIMIZE);}
    LRESULT event(HWND h,UINT m,WPARAM wp,LPARAM lp){
        RECT r{};GetClientRect(h,&r);
        int x=GET_X_LPARAM(lp),y=GET_Y_LPARAM(lp);
        switch(m){
        case WM_CLOSE:dismissed=true;ShowWindow(h,SW_HIDE);return 0;
        case WM_PAINT:paint(h);return 0;
        case WM_ERASEBKGND:return 1;
        case WM_SIZE:InvalidateRect(h,nullptr,FALSE);return 0;
        case WM_DPICHANGED:{
            dpi=HIWORD(wp)/96.f;
            auto p=(RECT*)lp;
            SetWindowPos(h,nullptr,p->left,p->top,p->right-p->left,p->bottom-p->top,SWP_NOZORDER|SWP_NOACTIVATE);return 0;
        }
        case WM_GETMINMAXINFO:{
            auto mm=(MINMAXINFO*)lp;
            mm->ptMinTrackSize={px(320),px(268)};
            MONITORINFO mi{sizeof(mi)};
            if(GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&mi)){
                auto a=mi.rcWork;
                mm->ptMaxPosition={a.left-mi.rcMonitor.left,a.top-mi.rcMonitor.top};
                mm->ptMaxSize={a.right-a.left,a.bottom-a.top};
            }
            return 0;
        }
        case WM_SETCURSOR:if(LOWORD(lp)==HTCLIENT){
            POINT p{};GetCursorPos(&p);ScreenToClient(h,&p);
            int e=IsZoomed(h)?0:edges(p.x,p.y,r.right,r.bottom);
            auto cursor=e==5||e==10?IDC_SIZENWSE:e==6||e==9?IDC_SIZENESW:
                (e&3)?IDC_SIZEWE:e?IDC_SIZENS:hit(p.x,p.y,r.right,r.bottom)?IDC_HAND:IDC_ARROW;
            SetCursor(LoadCursorW(nullptr,cursor));return TRUE;
        }break;
        case WM_KEYDOWN:
            if(wp==VK_ESCAPE)return SendMessageW(h,WM_CLOSE,0,0);
            if(wp==VK_SPACE && !(lp&(1LL<<30)))request();
            return 0;
        case WM_LBUTTONDBLCLK:
            if(y<px(56) && !hit(x,y,r.right,r.bottom))maximize(h);
            return 0;
        case WM_LBUTTONDOWN:
            SetFocus(h);GetWindowRect(h,&origin);GetCursorPos(&anchor);
            drag=IsZoomed(h)?0:edges(x,y,r.right,r.bottom);
            pressed=drag?0:hit(x,y,r.right,r.bottom);
            if(!drag && !pressed && y<px(56) && !IsZoomed(h))drag=16;
            if(drag || pressed)SetCapture(h);
            InvalidateRect(h,nullptr,FALSE);return 0;
        case WM_MOUSEMOVE:{
            if(drag){
                // Keep decoding frames while dragging, without a modal sizing loop.
                POINT p{};GetCursorPos(&p);int dx=p.x-anchor.x,dy=p.y-anchor.y;
                RECT a=origin;
                if(drag==16)OffsetRect(&a,dx,dy);
                if(drag&1)a.left=std::min(a.left+dx,a.right-px(320));
                if(drag&2)a.right=std::max(a.right+dx,a.left+px(320));
                if(drag&4)a.top=std::min(a.top+dy,a.bottom-px(268));
                if(drag&8)a.bottom=std::max(a.bottom+dy,a.top+px(268));
                SetWindowPos(h,nullptr,a.left,a.top,a.right-a.left,a.bottom-a.top,SWP_NOZORDER|SWP_NOACTIVATE);
                return 0;
            }
            if(!tracking){TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,h,0};TrackMouseEvent(&t);tracking=true;}
            int next=hit(x,y,r.right,r.bottom);
            if(hot!=next){hot=next;InvalidateRect(h,nullptr,FALSE);}
            return 0;
        }
        case WM_MOUSELEAVE:tracking=false;hot=0;InvalidateRect(h,nullptr,FALSE);return 0;
        case WM_CAPTURECHANGED:drag=pressed=0;InvalidateRect(h,nullptr,FALSE);return 0;
        case WM_LBUTTONUP:{
            int id=pressed;drag=pressed=0;
            if(GetCapture()==h)ReleaseCapture();
            if(!id || hit(x,y,r.right,r.bottom)!=id)return 0;
            if(id==ui::Close)return SendMessageW(h,WM_CLOSE,0,0);
            if(id==ui::Minimize)ShowWindow(h,SW_MINIMIZE);
            if(id==ui::Expand)maximize(h);
            if(id==ui::Shot)request();
            return 0;
        }
        }
        return DefWindowProcW(h,m,wp,lp);
    }
    static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM wp,LPARAM lp){
        if(m==WM_NCCREATE)SetWindowLongPtrW(h,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
        auto self=(Preview*)GetWindowLongPtrW(h,GWLP_USERDATA);
        return self?self->event(h,m,wp,lp):DefWindowProcW(h,m,wp,lp);
    }
    void pump(){
        MSG msg;
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    }
    bool show(const std::string& jpg){
        if(jpg.size()==1 && !jpg[0]){stop();return true;}
        retry=warming=false;
        if(dismissed || jpg.size()<4)return false;
        int oldWidth=frame.width,oldHeight=frame.height;
        bool remote=false;
        if(jpg[0]=='H'){
            if(jpg.size()<12 || BYTE(jpg[2])>3)return false;
            remote=(jpg[1]&1)!=0;
            UINT w=BYTE(jpg[3])*256+BYTE(jpg[4]),h=BYTE(jpg[5])*256+BYTE(jpg[6]);
            try{
                if(!avc || avc->width!=w || avc->height!=h){
                    avc=std::make_unique<AvcDecoder>();
                    avc->open(w,h);
                }
                if(!avc->feed((const BYTE*)jpg.data()+7,DWORD(jpg.size()-7),jpg[2],frame)){
                    if(avc->time>333333*18)throw E_FAIL;
                    warming=true;return true;
                }
            }catch(HRESULT){avc.reset();retry=true;return false;}
        }else{
            avc.reset();
            if(jpg[0]=='M'){remote=(jpg[1]&1)!=0;if(!decode(jpg.substr(2)))return false;}
            else if(!decode(jpg))return false;
        }
        bool full=!window || remote!=allowed || frame.width!=oldWidth || frame.height!=oldHeight;
        allowed=remote;
        fitRotation(oldWidth,oldHeight);
        if(!allowed)pending=false;
        if(!window){
            WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=GetModuleHandleW(nullptr);
            c.lpszClassName=L"LumiLinkPreview";c.hCursor=LoadCursor(nullptr,IDC_ARROW);
            c.style=CS_DBLCLKS|CS_DROPSHADOW;RegisterClassW(&c);
            if(!token){
                Gdiplus::GdiplusStartupInput input;
                if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok)return false;
            }
            dpi=GetDpiForSystem()/96.f;
            RECT r{};SystemParametersInfoW(SPI_GETWORKAREA,0,&r,0);
            int W=r.right-r.left,H=r.bottom-r.top;
            int chrome=px(allowed?136:110);
            double scale=frame.width>frame.height?std::min(W*.96/frame.width,(H*.94-chrome)/frame.height):
                std::min({1.,W*.7/frame.width,(H*.89-chrome)/frame.height});
            int w=std::min(W,std::max(px(370),int(frame.width*scale)));
            int h=std::min(H,std::max(px(268),int(frame.height*scale)+chrome));
            window=CreateWindowExW(WS_EX_TOPMOST,c.lpszClassName,L"拾光 · 手机预览",
                WS_POPUP|WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX,
                r.left+(W-w)/2,r.top+(H-h)/2,w,h,nullptr,nullptr,c.hInstance,this);
            if(!window)return false;
            DWORD round=2;
            DwmSetWindowAttribute(window,static_cast<DWMWINDOWATTRIBUTE>(33),&round,sizeof(round));
            ShowWindow(window,SW_SHOWNOACTIVATE);
        }
        RECT video{};GetClientRect(window,&video);
        video.top=px(56);video.bottom-=px(allowed?80:54);
        InvalidateRect(window,full?nullptr:&video,FALSE);
        return true;
    }
};
}
