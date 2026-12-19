#include "app.h"
#include "hdr.h"
#include "surface.h"
#include <dwmapi.h>

using namespace ui;
using std::wstring;
using std::to_wstring;

namespace {
POINT middle(RECT r) { return {(r.left+r.right)/2,(r.top+r.bottom)/2}; }
HWND pageAt(RECT r) {
    return GetAncestor(WindowFromPoint(middle(r)),GA_ROOT);
}

constexpr float stripW=500, stripH=64;
constexpr size_t pixelLimit=48u*1024*1024;
}

ScrollSession::~ScrollSession() { cancel(); }

bool ScrollSession::start(HWND owner, HWND target, RECT screen, Frame prefix,bool across) {
    cancel();
    horizontal=across;
    command=Run;
    try {
        worker=std::thread(&ScrollSession::run,this,owner,target,screen,std::move(prefix));
        return true;
    } catch(const std::system_error&) {
        return false;
    }
}

// Bound the work per accepted scroll step even for a 30000-row capture.
// Four subpixel samples preserve fine horizontal lines better than a single tap.
std::shared_ptr<const Frame> ScrollSession::thumbnail(const Frame& image,bool across) {
    if(image.width<1 || image.height<1 || image.pixels.size()!=size_t(image.width)*image.height)return {};
    const float k=std::min({1.f,336.f/image.width,1152.f/image.height});
    const int w=std::max(1,int(std::round(image.width*k)));
    const int h=std::max(1,int(std::round(image.height*k)));
    auto out=std::make_shared<Frame>();
    out->width=w;out->height=h;out->pixels.resize(size_t(w)*h);
    auto mix=[](uint32_t a,uint32_t b){return (a&b)+(((a^b)&0xfefefefeu)>>1);};
    int left[336],right[336];
    for(int x=0;x<w;++x) {
        left[x]=int((4LL*x+1)*image.width/(4*w));
        right[x]=int((4LL*x+3)*image.width/(4*w));
    }
    for(int y=0;y<h;++y) {
        const auto a=image.pixels.data()+((4LL*y+1)*image.height/(4*h))*image.width;
        const auto b=image.pixels.data()+((4LL*y+3)*image.height/(4*h))*image.width;
        auto dst=out->pixels.data()+size_t(y)*w;
        for(int x=0;x<w;++x)
            dst[x]=mix(mix(a[left[x]],a[right[x]]),mix(b[left[x]],b[right[x]]));
    }
    if(!across)return out;
    auto wide=std::make_shared<Frame>();
    transposeFrame(*out,*wide);
    return wide;
}

void ScrollSession::publish(HWND owner, const wstring& warning) {
    // Only the worker writes current during a session. Never hold the UI
    // lock while sampling a large image, and reuse the last preview on pause.
    const auto previous=progress();
    if(previous.count==stitch.count() && previous.warning==warning)return;
    auto preview=previous.preview;
    if(previous.count!=stitch.count()) {
        try {preview=thumbnail(stitch.image(),horizontal);}
        catch(const std::bad_alloc&) {preview.reset();}
    }
    std::lock_guard<std::mutex> lock(mutex);
    current={stitch.count(),stitch.image().height,warning,std::move(preview)};
    PostMessageW(owner,SCROLL_PROGRESS,0,0);
}

ScrollSession::Progress ScrollSession::progress() const {
    std::lock_guard<std::mutex> lock(mutex);
    return current;
}

void ScrollSession::run(HWND owner, HWND target, RECT screen, Frame prefix) {
    const HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    try {
        RegionCapture reader;
        Frame live;
        wstring error;
        if(FAILED(hr))publish(owner,L"无法初始化长截图");
        else if(!reader.open(screen,error))publish(owner,error);
        else {
            // When no margins are available the first rows come from the
            // original selection. Treat these rows as a fixed page header.
            const size_t fixed=prefix.pixels.size();
            const int leftStrip=prefix.height;
            if(fixed && !horizontal) {
                prefix.height+=screen.bottom-screen.top;
                prefix.pixels.resize(size_t(prefix.width)*prefix.height);
            }
            auto visible=[&]() {
                const auto focus=GetForegroundWindow();
                return !IsIconic(owner) && !IsIconic(target) && IsWindowVisible(owner) &&
                    (focus==target || focus==owner) && pageAt(screen)==target;
            };
            ULONGLONG began=GetTickCount64();
            const wchar_t* paused=L"已暂停，请点原窗口的框内空白处";
            while(command!=Cancel) {
                const bool last=command==Finish;
                if(last)Sleep(45);
                if(!visible()) {
                    began=GetTickCount64();
                    publish(owner,paused);
                } else if(reader.read(live,error)) {
                    if(command==Cancel)break;
                    if(!visible()) {
                        publish(owner,paused);
                    } else {
                        if(horizontal)transposeFrame(live,prefix,leftStrip);
                        else if(fixed)std::copy(live.pixels.begin(),live.pixels.end(),prefix.pixels.begin()+fixed);
                        auto& frame=(horizontal || fixed)?prefix:live;
                        if(!stitch.count()) {
                            if(horizontal || fixed)stitch.start(frame);
                            else stitch.start(std::move(live));
                            if(!stitch.count()) {publish(owner,L"选区过大，请缩小范围");break;}
                            publish(owner,L"");
                        } else {
                            auto result=stitch.append(frame);
                            if(result==StitchResult::Limit) {publish(owner,L"已到长度上限，请点击完成");break;}
                            publish(owner,result==StitchResult::Unmatched?
                                (horizontal?L"未接上，请往左回一点再向右滚":L"未接上，请向上滚一点再缓慢下滚"):L"");
                        }
                    }
                } else if(!error.empty()) {
                    publish(owner,error);
                    break;
                } else if(!stitch.count() && GetTickCount64()-began>3000) {
                    publish(owner,L"未收到画面，请取消后重试");
                    break;
                }
                if(last)break;
                for(int i=0;i<7 && command==Run;++i)Sleep(10);
            }
        }
    } catch(const std::bad_alloc&) {
        publish(owner,L"内存不足");
    }
    if(SUCCEEDED(hr))CoUninitialize();
}

Frame ScrollSession::finish() {
    command=Finish;
    if(worker.joinable())worker.join();
    if(!horizontal || !stitch.count())return stitch.take();
    Frame result;
    auto joined=stitch.take();
    transposeFrame(joined,result);
    return result;
}

void ScrollSession::cancel() {
    command=Cancel;
    if(worker.joinable())worker.join();
    stitch.reset();
    current={};
}

bool App::positionScroll() {
    // The strip must be outside the live aperture even on a maximized window.
    const auto& m=monitorBox;
    const float s=std::min(1.f,(m.Width-16)/stripW);
    if(s<=0 || m.Height<stripH*s+20)return false;
    float width=stripW*s, height=stripH*s;
    float x=std::clamp((visible.X+visible.GetRight()-width)/2,m.X+8,std::max(m.X+8,m.GetRight()-width-8));
    const float above=visible.Y-height-10;
    float y=horizontal && above>=m.Y+8?above:visible.GetBottom()+(horizontal?40.f:10.f);
    aperture=crop;
    if(horizontal && y+height+8>m.GetBottom() && visible.Y-height-10<m.Y+8) {
        const float k=std::min(1.f,(m.Height-16)/250);
        const float bw=116*k;
        if(m.GetRight()-visible.GetRight()>=bw+18)x=visible.GetRight()+10;
        else if(visible.X-m.X>=bw+18)x=visible.X-bw-10;
        else {
            x=m.X+8;
            aperture.left=LONG(std::ceil((x+bw+10)*scale));
        }
        barBox={x,m.Y+(m.Height-250*k)/2,bw,250*k};
        return aperture.right-aperture.left>=140 && aperture.bottom-aperture.top>=100;
    }
    if(y+height+8>m.GetBottom()) {
        y=visible.Y-height-10;
        if(y<m.Y+8) {
            y=m.Y+8;
            if(m.GetRight()-visible.GetRight()>=width+18)x=visible.GetRight()+10;
            else if(visible.X-m.X>=width+18)x=visible.X-width-10;
            else aperture.top=LONG(std::ceil((y+height+10)*scale));
        }
    }
    barBox={x,y,width,height};
    return aperture.right-aperture.left>=(horizontal?140:100) && aperture.bottom-aperture.top>=(horizontal?100:140);
}

// Only the controls are interactive. Win32 routes everything else directly
// to the underlying application, even if it belongs to another process.
bool App::setScrollBar(Box box) {
    const auto a=physical({box.X,box.Y}),b=physical({box.GetRight(),box.GetBottom()});
    const RECT bounds{a.x,a.y,b.x,b.y};
    RECT collision{};
    if(IntersectRect(&collision,&bounds,&aperture))return false;
    const int d=int(24*scale);
    HRGN control=CreateRoundRectRgn(a.x,a.y,b.x+1,b.y+1,d,d);
    if(!control)return false;
    if(!SetWindowRgn(hwnd,control,TRUE)){DeleteObject(control);return false;}
    barBox=box;
    return true;
}

void App::showScrollPreview() {
    HWND panel=scrollLayers[4];
    if(!panel || previewBox.IsEmptyArea())return;
    POINT pt{};
    RECT rect{};
    if(!GetWindowRect(panel,&rect))return;
    InflateRect(&rect,6,6);
    const bool hide=GetCursorPos(&pt) && PtInRect(&rect,pt);
    if(hide==!!IsWindowVisible(panel))ShowWindow(panel,hide?SW_HIDE:SW_SHOWNOACTIVATE);
}

void App::clearScrollLayers() {
    KillTimer(hwnd,TIMER_PREVIEW);
    for(auto& layer:scrollLayers) {
        if(layer)DestroyWindow(layer);
        layer=nullptr;
    }
}

void App::presentScrollLayers(int width,int height) {
    // Four thin edges and a thumbnail instead of a second desktop-sized bitmap.
    // WS_EX_TRANSPARENT on a layered popup makes even opaque pixels click-through.
    const LONG t=LONG(std::ceil(4*scale));
    const auto& r=aperture;
    const auto a=physical({previewBox.X,previewBox.Y});
    const auto b=physical({previewBox.GetRight(),previewBox.GetBottom()});
    const RECT parts[]={{r.left-t,r.top-t,r.right+t,r.top},{r.left-t,r.bottom,r.right+t,r.bottom+t},
        {r.left-t,r.top,r.left,r.bottom},{r.right,r.top,r.right+t,r.bottom},{a.x,a.y,b.x,b.y}};
    const RECT canvas{0,0,width,height};
    for(int i=0;i<5;++i) {
        HWND& layer=scrollLayers[i];
        RECT rect{};
        if(!IntersectRect(&rect,&canvas,&parts[i])) {
            if(layer)ShowWindow(layer,SW_HIDE);
            continue;
        }
        if(!layer) {
            layer=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_TRANSPARENT,
                L"STATIC",L"",WS_POPUP,0,0,0,0,hwnd,nullptr,module,nullptr);
            if(!layer)continue;
        }
        SIZE size{rect.right-rect.left,rect.bottom-rect.top};
        Surface pixels(size.cx,size.cy);
        if(!pixels.bits || !pixels.previous)continue;
        for(int y=0;y<size.cy;++y)
            std::copy_n(buffer.data()+size_t(rect.top+y)*width+rect.left,size.cx,
                static_cast<uint32_t*>(pixels.bits)+size_t(y)*size.cx);
        POINT dst{desktop.left+rect.left,desktop.top+rect.top},origin{};
        BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        if(!UpdateLayeredWindow(layer,nullptr,&dst,&size,pixels.dc,&origin,0,&blend,ULW_ALPHA)) {
            ShowWindow(layer,SW_HIDE);continue;
        }
        if(i==4)showScrollPreview();
        else if(!IsWindowVisible(layer))ShowWindow(layer,SW_SHOWNOACTIVATE);
    }
}

void App::startScroll(bool across) {
    if(!overlay || !picker.locked() || scrolling || drag!=Drag::Idle || !source)return;
    syncRegion();
    setMonitor(middle(crop));
    const POINT lt=physical({monitorBox.X,monitorBox.Y});
    const POINT rb=physical({monitorBox.GetRight(),monitorBox.GetBottom()});
    if(crop.left<lt.x || crop.top<lt.y || crop.right>rb.x || crop.bottom>rb.y) {
        notify(L"长截图请在同一台显示器内框选",true);return;
    }
    if(size_t(crop.right-crop.left)*(crop.bottom-crop.top)>pixelLimit || std::max(crop.right-crop.left,crop.bottom-crop.top)>30000) {
        notify(L"选区过大，请缩小范围",true);return;
    }
    horizontal=across;
    if(!positionScroll()) {
        notify(across?L"横向滚动区域至少 140 × 100 像素":L"请框选更大的滚动区域，至少 100 × 140 像素",true);return;
    }
    Frame prefix{crop.right-crop.left,aperture.top-crop.top,{}};
    if(across)prefix={crop.bottom-crop.top,aperture.left-crop.left,{}};
    prefix.pixels.reserve(size_t(prefix.width)*prefix.height);
    for(int i=0;i<prefix.height;++i) {
        if(across) {
            for(int y=crop.top;y<crop.bottom;++y)
                prefix.pixels.push_back(source->pixels[size_t(y)*source->width+crop.left+i]);
            continue;
        }
        const auto first=source->pixels.begin()+size_t(crop.top+i)*source->width+crop.left;
        prefix.pixels.insert(prefix.pixels.end(),first,first+prefix.width);
    }
    abortDrag();
    clearCodes();
    scrolling=true;
    barHidden=barMoved=showTip=false;
    hover=None;hits.clear();note.clear();
    KillTimer(hwnd,TIMER_TIP);
    if(!setScrollBar(barBox)) {
        scrolling=false;notify(L"无法显示滚动区域，请重试",true);return;
    }
    SetTimer(hwnd,TIMER_PREVIEW,100,nullptr);
    RECT screen=aperture;
    OffsetRect(&screen,desktop.left,desktop.top);
    const auto target=pageAt(screen);
    if(target && target!=hwnd) {
        SetForegroundWindow(target);
        SetWindowPos(hwnd,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        refresh();UpdateWindow(hwnd);DwmFlush();
        if(scroll.start(hwnd,target,screen,std::move(prefix),across)) {
            refresh();return;
        }
    }
    stopScroll(false);
    notify(L"无法启动长截图，请在可滚动的窗口内框选",true);
}

void App::detachScroll() {
    scroll.cancel();
    abortDrag();
    clearScrollLayers();
    scrolling=false;
    SetWindowRgn(hwnd,nullptr,TRUE);
    previewBox={};
    hover=None;hits.clear();showTip=false;
}

void App::stopScroll(bool finish) {
    if(!scrolling)return;
    Frame joined;
    if(finish)try {joined=scroll.finish();}
    catch(const std::bad_alloc&) {
        detachScroll();activate();notify(L"内存不足，已返回原选区",true);return;
    }
    const auto status=scroll.progress();
    detachScroll();
    if(joined.pixels.empty()) {
        activate();refresh();
        if(finish)notify(L"未取得画面，已回到原选区",true);
        return;
    }
    // The initial annotations belong to the original viewport only.
    paintInk(joined);
    auto image=std::make_shared<Frame>(std::move(joined));
    endOverlay();
    source.reset();
    std::vector<uint32_t>().swap(buffer);
    longImage=openAtTop=true;
    edit(image,false);
    if(!status.warning.empty())notify(L"已保留最后一次成功拼接的画面",true);
    else if(status.count<2)notify(L"未检测到可拼接的滚动，仅保留首屏",true);
    else notify(L"已拼接长截图   ·   滚轮浏览，Ctrl + 滚轮缩放");
}

namespace {
// Fit the full strip of stitched pixels into an unused part of the monitor.
// When the aperture fills the screen only the control bar's top margin remains.
Box previewSpace(Box m,Box live,Box bar,float aspect,bool across) {
    m=pad(m,8);
    Box best{};
    float score=0;
    auto consider=[&](Box free,bool side) {
        if(free.Width<52 || free.Height<48)return;
        const float w=std::min(across?560.f:188.f,free.Width);
        const float caption=w>=108 && free.Height>=112 ? 28.f:0.f;
        const float content=std::min({(w-12)*aspect,free.Height-caption-12,across?155.f:free.Height});
        const float h=content+caption+12;
        const float value=content*((side!=across)?1.25f:1.f);
        if(content<=0 || value<=score)return;
        const float x=free.X>live.X ? free.X : free.GetRight()-w;
        const float y=std::clamp(live.Y,free.Y,std::max(free.Y,free.GetBottom()-h));
        best={x,y,w,h};
        score=value;
    };
    auto region=[&](Box space,bool side) {
        const Box block=pad(bar,-10);
        if(!space.IntersectsWith(block)) {consider(space,side);return;}
        consider({space.X,space.Y,block.X-space.X,space.Height},side);
        consider({block.GetRight(),space.Y,space.GetRight()-block.GetRight(),space.Height},side);
        consider({space.X,space.Y,space.Width,block.Y-space.Y},side);
        consider({space.X,block.GetBottom(),space.Width,space.GetBottom()-block.GetBottom()},side);
    };
    region({live.GetRight()+12,m.Y,m.GetRight()-live.GetRight()-12,m.Height},true);
    region({m.X,m.Y,live.X-m.X-12,m.Height},true);
    const float gap=across?40.f:12.f;
    region({m.X,live.GetBottom()+gap,m.Width,m.GetBottom()-live.GetBottom()-gap},false);
    region({m.X,m.Y,m.Width,live.Y-m.Y-12},false);
    return best;
}
}
void App::drawScroll(Canvas& c,const ScrollSession::Progress& status) {
    const bool warningNow=!status.warning.empty();
    const auto border=warningNow?gold:c.theme.highlight;
    Box live{aperture.left/scale,aperture.top/scale,(aperture.right-aperture.left)/scale,
             (aperture.bottom-aperture.top)/scale};
    c.box(pad(live,-1.5f),0,0,opacity(c.theme.inverse,204),3.5f);
    c.box(pad(live,-1),0,0,border,2);
    previewBox={};
    if(status.preview) {
        const auto& image=*status.preview;
        previewBox=previewSpace(monitorBox,live,barBox,float(image.height)/image.width,horizontal);
        const Box panel=previewBox;
        if(!panel.IsEmptyArea()) {
            for(int i=1;i<=5;++i)c.box(pad(panel,-float(i)),11.f+i,0x0a051e19);
            c.box(panel,11,white,c.theme.line);
            Box fitted=pad(panel,6);
            if(panel.Width>=108 && panel.Height>=84) {
                c.icon(horizontal?Glyph::WideShot:Glyph::LongShot,panel.X+20,panel.Y+17,16,c.theme.ink);
                c.text(L"长图预览",{panel.X+34,panel.Y+2,panel.Width-38,30},13,c.theme.text,true);
                fitted.Y+=28;fitted.Height-=28;
            }
            const float k=std::min(fitted.Width/image.width,fitted.Height/image.height);
            Box view{fitted.X+(fitted.Width-k*image.width)/2,fitted.Y+(fitted.Height-k*image.height)/2,
                     image.width*k,image.height*k};
            c.box(fitted,3,c.theme.faint);
            c.frame(image,view);
            const float fraction=std::min(1.f,(horizontal?crop.right-crop.left:crop.bottom-crop.top)/float(status.height));
            const float lastW=horizontal?view.Width*fraction:view.Width,lastH=horizontal?view.Height:view.Height*fraction;
            c.box({view.GetRight()-lastW,view.GetBottom()-lastH,lastW,lastH},0,opacity(c.theme.accent,19),c.theme.ink,1.35f);
        }
    }
    const bool compact=horizontal && barBox.Height>barBox.Width;
    const float s=barBox.Width/(compact?116.f:stripW);
    auto state=c.g.Save();
    c.g.TranslateTransform(barBox.X,barBox.Y);
    c.g.ScaleTransform(s,s);
    const auto dims=horizontal?to_wstring(status.height)+L" × "+to_wstring(crop.bottom-crop.top):
        to_wstring(crop.right-crop.left)+L" × "+to_wstring(status.height);
    if(compact) {
        c.box({0,0,116,250},14,white,c.theme.line);
        c.text(!warningNow?L"向右滚动":status.warning.find(L"未接上")==0?L"向左回一点":L"已暂停",
            {4,8,108,28},14,warningNow?0xff93540d:c.theme.ink,true,1);
        c.text(status.count?dims:L"准备中…",{3,36,110,24},12,c.theme.secondary,false,1);
        c.box({9,65,98,68},8,c.theme.faint);
        if(status.preview) {
            const auto& p=*status.preview;
            const float k=std::min(94.f/p.width,64.f/p.height);
            c.frame(p,{58-p.width*k/2,99-p.height*k/2,p.width*k,p.height*k});
        }
        for(int i=0;i<2;++i) {
            const Box b{10,145.f+48*i,96,40};
            const int id=i?ScrollCancel:ScrollDone;
            if(i || status.count)c.link(id,b);
            c.box(b,9,i?white:status.count?c.theme.accent:c.theme.muted,c.theme.line);
            c.text(i?L"取消":L"完成",b,14,i?c.theme.text:c.theme.onAccent,true,1);
        }
    } else {
    for(int i=1;i<=6;++i)c.box({-float(i),3.f-i,stripW+2*i,stripH+2*i},14.f+i,0x0a051e19);
    c.box({0,0,stripW,stripH},14,white,c.theme.line);
    c.box({12,12,40,40},11,warningNow?0xfffff2d7:c.theme.soft);
    if(status.preview && previewBox.IsEmptyArea()) {
        const auto& image=*status.preview;
        const float k=std::min(38.f/image.width,52.f/image.height);
        c.frame(image,{32-image.width*k/2,32-image.height*k/2,image.width*k,image.height*k});
    } else c.icon(horizontal?Glyph::WideShot:Glyph::LongShot,32,32,24,warningNow?0xff93540d:c.theme.ink);
    const wchar_t* label=status.count?(horizontal?L"向右滚动，可拖动框外滚动条":L"向下滚动，可拖动框外滚动条"):L"正在准备长截图…";
    c.text(warningNow?status.warning:label,{64,8,260,25},14,warningNow?0xff8d500b:c.theme.text,true);
    wstring caption=status.count?dims
        +L" px    ·    已采集 "+to_wstring(status.count)+L" 帧":L"等待页面就绪";
    c.text(caption,{64,33,260,22},12.5f,c.theme.secondary);
    const Box cancel{330,13,66,38},done{404,13,84,38};
    c.link(ScrollCancel,cancel);
    c.box(cancel,9,hover==ScrollCancel?c.theme.faint:white,c.theme.line);
    c.text(L"取消",cancel,14,c.theme.text,true,1);
    if(status.count)c.link(ScrollDone,done);
    c.box(done,9,!status.count?c.theme.muted:hover==ScrollDone?c.theme.hover:c.theme.accent,c.theme.outline);
    const auto fg=status.count?c.theme.onAccent:white;
    c.icon(Glyph::Check,426,32,17,fg);
    c.text(L"完成",{442,13,40,38},14,fg,true);
    }
    c.g.Restore(state);
    for(auto& h:hits) {
        auto& b=h.box;
        b={barBox.X+b.X*s,barBox.Y+b.Y*s,b.Width*s,b.Height*s};
    }
}
