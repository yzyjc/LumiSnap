#include "app.h"
#include "hdr.h"
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <cstring>
using namespace ui;
using std::wstring;
using std::to_wstring;
using I=Glyph;
namespace {
Box logical(const RECT& r,float scale) {
    return {r.left/scale,r.top/scale,(r.right-r.left)/scale,(r.bottom-r.top)/scale};
}
float constrain(float pos,float lo,float hi) {return std::clamp(pos,lo,std::max(lo,hi));}
void cornerStyle(HWND hwnd,DWORD style) {
    DwmSetWindowAttribute(hwnd,static_cast<DWMWINDOWATTRIBUTE>(33),&style,sizeof(style));
}
}
POINT App::physical(Pt p) const {
    return {LONG(std::lround(p.X*scale)),LONG(std::lround(p.Y*scale))};
}
void App::setMonitor(POINT point) {
    POINT screen{desktop.left+point.x,desktop.top+point.y};
    MONITORINFO info{sizeof(info)};
    RECT r=desktop;
    if(GetMonitorInfoW(MonitorFromPoint(screen,MONITOR_DEFAULTTONEAREST),&info)) {
        RECT m=info.rcMonitor;
        IntersectRect(&r,&desktop,&m);
        if(IsRectEmpty(&r))r=desktop;
    }
    OffsetRect(&r,-desktop.left,-desktop.top);
    monitorBox=logical(r,scale);
}
void App::capture() {
    DwmFlush();
    wstring error,warningText;
    auto image=captureScreen(error,warningText);
    if(!image) {place(Mode::Home);notify(error,true);return;}
    POINT mouse{};
    GetCursorPos(&mouse);
    const int x=GetSystemMetrics(SM_XVIRTUALSCREEN),y=GetSystemMetrics(SM_YVIRTUALSCREEN);
    if(image->width!=GetSystemMetrics(SM_CXVIRTUALSCREEN) || image->height!=GetSystemMetrics(SM_CYVIRTUALSCREEN)) {
        place(Mode::Home);notify(L"显示器布局已改变，请重新截图",true);return;
    }
    UINT dx=96,dy=96;
    HMONITOR mon=MonitorFromPoint(mouse,MONITOR_DEFAULTTONEAREST);
    GetDpiForMonitor(mon,MDT_EFFECTIVE_DPI,&dx,&dy);
    scale=dpi=dx/96.f;
    beginOverlay(image,{x,y,x+image->width,y+image->height},{mouse.x-x,mouse.y-y});
    if(!warningText.empty())notify(warningText,true);
    cornerStyle(hwnd,1);
    SetWindowLongPtrW(hwnd,GWL_STYLE,WS_POPUP);
    if(!SetWindowPos(hwnd,HWND_TOPMOST,x,y,image->width,image->height,SWP_FRAMECHANGED|SWP_SHOWWINDOW)) {
        release();place(Mode::Home);notify(L"无法打开选区，请重新截图",true);return;
    }
    syncTopmost();
    SetForegroundWindow(hwnd);SetFocus(hwnd);
    refresh();UpdateWindow(hwnd);
}
void App::beginOverlay(const std::shared_ptr<const Frame>& image,RECT bounds,POINT mouse) {
    desktop=bounds;
    source=image;
#ifdef LUMI_TEST
    picker.init(bounds,{}, {bounds});
#else
    // A SysShadow on a shaped window also darkens the inside edges of
    // the live aperture. Keep the shadow only on normal editor windows.
    SetClassLongW(hwnd,GCL_STYLE,GetClassLongW(hwnd,GCL_STYLE)&~CS_DROPSHADOW);
    picker.init(bounds,hwnd);
#endif
    picker.hover(mouse);
    mode=Mode::Editor;overlay=true;photo=dirty=maximized=false;
    tool=ui::Pen;
    barHidden=barMoved=false;
    hover=pressed=None;showTip=false;hits.clear();
    cursor={mouse.x/scale,mouse.y/scale};
    setMonitor(mouse);
    ink.reset(image->width,image->height);
    fit();
    syncRegion();
    // Keep the actual captured pixels untouched. A single cached luminance
    // image makes moving the selection independent of color conversion cost.
    muted.resize(source->pixels.size());
    for(size_t i=0;i<muted.size();++i) {
        const uint32_t rgb=source->pixels[i];
        // Rec. 709 luma scaled to 55%, with identical R, G and B and no tint.
        const unsigned luma=54*((rgb>>16)&255)+183*((rgb>>8)&255)+19*(rgb&255);
        const unsigned shade=(luma*55+12800)/25600;
        muted[i]=0xff000000u | (shade*0x010101u);
    }
}
void App::endOverlay() {
    if(!overlay)return;
    topmost.stop();
    if(scrolling)detachScroll();
    overlay=false;barHidden=barMoved=false;
    picker=RegionPicker{};
    std::vector<uint32_t>().swap(muted);
    if(hwnd && GetAncestor(hwnd,GA_ROOT)==hwnd) {
        ShowWindow(hwnd,SW_HIDE);
#ifndef LUMI_TEST
        SetClassLongW(hwnd,GCL_STYLE,GetClassLongW(hwnd,GCL_STYLE)|CS_DROPSHADOW);
#endif
        SetWindowLongPtrW(hwnd,GWL_STYLE,WS_POPUP|WS_SYSMENU|WS_MINIMIZEBOX);
        SetWindowPos(hwnd,HWND_NOTOPMOST,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        cornerStyle(hwnd,2);
    }
}
void App::syncRegion() {
    ratio=1.f/scale;
    whole=area={0,0,source->width/scale,source->height/scale};
    // If we continue in the windowed editor, Reset must stop at the selection.
    editBounds=crop=picker.preview();
    if((scanning || !codes.empty()) && !EqualRect(&scanRegion,&crop))clearCodes();
    visible=logical(crop,scale);
}
void App::magnifySelection() {
    if(!overlay || scrolling || pendingExit || !source || !picker.locked() ||
       picker.selecting() || drag!=Drag::Idle)return;
    syncRegion();
    if(IsRectEmpty(&crop))return;
    // Retain the source and ink in desktop coordinates, including undo and redo.
    endOverlay();
    fit();
    factor=2;zoomed=true;
    place(Mode::Editor);
}
void App::restartSelection() {
    if(!overlay || drag!=Drag::Idle)return;
    clearCodes();
    ink.deselect();
    picker.reset();
    auto at=physical(cursor);
    picker.hover(at);setMonitor(at);
    hits.clear();hover=pressed=0;barHidden=barMoved=showTip=false;
    syncRegion();refresh();
}
LPCWSTR App::overlayCursor(Pt p) {
    if(scrolling)return hit(p)?IDC_HAND:IDC_SIZEALL;
    if(drag==Drag::Toolbar||hit(p)==BarHandle)return IDC_SIZEALL;
    if(hit(p))return IDC_HAND;
    if(barBox.Contains(p) && picker.locked() && !barHidden)return IDC_ARROW;
    switch(picker.grip(physical(p),scale)) {
        case HTTOPLEFT:case HTBOTTOMRIGHT:return IDC_SIZENWSE;
        case HTTOPRIGHT:case HTBOTTOMLEFT:return IDC_SIZENESW;
        case HTTOP:case HTBOTTOM:return IDC_SIZENS;
        case HTLEFT:case HTRIGHT:return IDC_SIZEWE;
        case HTCAPTION:return IDC_SIZEALL;
        default:return tool==SelectTool && picker.locked()?IDC_ARROW:tool==TextTool && picker.locked() && visible.Contains(p)?IDC_IBEAM:IDC_CROSS;
    }
}
void App::overlayPixels(uint32_t* dest,int w,int h,const RECT* damage) {
    if(!source || w!=source->width || h!=source->height || muted.size()!=size_t(w)*h)return;
    if(damage && !picker.revealed()) {
        RECT clipped{},frame{0,0,w,h};
        if(!IntersectRect(&clipped,&frame,damage))return;
        for(LONG y=clipped.top;y<clipped.bottom;y++) {
            const size_t i=size_t(y)*w+clipped.left;
            std::memcpy(dest+i,muted.data()+i,(clipped.right-clipped.left)*sizeof(uint32_t));
        }
        return;
    }
    // Off-screen UI tests simulate the live desktop beneath the controls.
    std::memcpy(dest,scrolling?source->pixels.data():muted.data(),muted.size()*sizeof(uint32_t));
    if(scrolling || !picker.revealed())return;
    const RECT r=picker.preview();
    if(r.left<0 || r.top<0 || r.right>w || r.bottom>h || IsRectEmpty(&r))return;
    for(int y=r.top;y<r.bottom;++y) {
        auto i=size_t(y)*w+r.left;
        std::memcpy(dest+i,source->pixels.data()+i,(r.right-r.left)*sizeof(uint32_t));
    }
}
void App::drawOverlay(Canvas& c) {
    syncRegion();
    if(scrolling){drawScroll(c,scroll.progress());return;}
    const bool editing=picker.locked()&&!picker.selecting();
    const bool picking=!picker.revealed();
    const Box& m=monitorBox;
    const Box v=visible;
    if(!v.IsEmptyArea()) {
        if(!picking) {
            auto saved=c.g.Save();
            c.g.SetClip(v);
            ink.paint(c.g,whole);
            if(editing && tool==SelectTool)ink.paintSelection(c.g,whole,c.theme.ink);
            c.g.Restore(saved);
        }
        if(drag!=Drag::Ink) {
            const float x=v.X,y=v.Y,r=v.GetRight(),b=v.GetBottom();
            const float u=(x+r)/2,t=(y+b)/2;
            const auto color=picking?c.theme.light:c.theme.highlight;
            c.box(v,0,0,opacity(c.theme.inverse,200),3.3f);
            c.box(v,0,0,color,1.65f);
            if(editing) {
                Pt handles[]={{x,y},{u,y},{r,y},{r,t},{r,b},{u,b},{x,b},{x,t}};
                for(auto p:handles)c.box({p.X-3.6f,p.Y-3.6f,7.2f,7.2f},1.7f,white,c.theme.ink,1.35f);
            }
            if(!picking && !(editing && barHidden)) {
                const wstring size=to_wstring(crop.right-crop.left)+L" × "+to_wstring(crop.bottom-crop.top);
                float bw=std::max(96.f,size.size()*8.f+20);
                float by=y-m.Y>41?y-37:(b+41<m.GetBottom()?b+9:y+10);
                float bx=constrain(x,m.X+6,m.GetRight()-bw-6);
                Box label{bx,constrain(by,m.Y+6,m.GetBottom()-34),bw,28};
                c.box(label,7,opacity(c.theme.inverse,240));
                c.text(size,label,13,white,true,1,true);
            }
        }
    }
    if(picking) {
        float width=std::min(443.f,m.Width-20);
        Box hintBox{m.X+(m.Width-width)/2,m.Y+24,width,44};
        c.box(hintBox,13,opacity(c.theme.inverse,245),opacity(c.theme.light,68));
        c.icon(I::Screen,hintBox.X+25,hintBox.Y+22,20,c.theme.light);
        c.text(L"拖动框选    ·    单击选窗口    ·    Ctrl + A 全屏    ·    Esc 取消",
            {hintBox.X+42,hintBox.Y,width-52,44},13.5f,white,false,1);
    }
    if(editing && !barHidden && drag!=Drag::Ink)overlayToolbar(c);
    if(editing && !barHidden && drag==Drag::Idle)drawCodes(c,v,m);
}
void App::overlayToolbar(Canvas& c) {
    // Arrange controls in logical units, then scale the entire strip for narrow displays.
    const Box m=monitorBox,v=visible;
    constexpr float width=1154, height=54;
    const float s=std::min(1.f,(m.Width-16)/width);
    const float bw=s*width,bh=s*height;
    float bx=v.GetRight()-bw,by=v.GetBottom()+12;
    if(by+bh+8>m.GetBottom())by=v.Y-bh-12;
    if(by<m.Y+8) {by=v.GetBottom()-bh-16;bx-=14;}
    if(barMoved){bx=barBox.X;by=barBox.Y;}
    bx=constrain(bx,m.X+8,m.GetRight()-bw-8);
    by=constrain(by,m.Y+8,m.GetBottom()-bh-8);
    barBox={bx,by,bw,bh};
    auto state=c.g.Save();
    c.g.TranslateTransform(bx,by);c.g.ScaleTransform(s,s);
    for(int k=1;k<=7;k++)c.box({-float(k),4.f-k,width+2*k,height+2*k},13.f+k,0x09051e19);
    c.box({0,0,width,height},13,white,c.theme.line);
    c.link(BarHandle,{2,3,24,48},L"拖动工具栏    Tab 隐藏或显示");
    for(int j=0;j<3;j++)for(int i=0;i<2;i++)c.dot(11.f+i*5,21.f+j*6,1.3f,hover==BarHandle?c.theme.ink:c.theme.muted);
    auto rule=[&](float x){c.path({{x,15},{x,39}},c.theme.line,1);};
    c.button(SelectTool,{26,9,35,36},I::SelectTool,L"选择标注  V  ·  拖动移动，拖角缩放",tool==SelectTool);
    const I glyphs[]={I::Pen,I::Line,I::Rectangle,I::Ellipse,I::Eraser};
    const wchar_t* labels[]={L"画笔  B  ·  停笔识别图形",L"直线  D   Shift 锁定角度",L"矩形  R   Shift 正方形",L"椭圆  O   Shift 正圆",L"橡皮  E"};
    for(int i=0;i<5;++i)c.button(ui::Pen+i,{63.f+i*37,9,35,36},glyphs[i],labels[i],tool==ui::Pen+i);
    const auto afterTools=c.hits.size();
    c.g.TranslateTransform(74,0);
    c.button(TextTool,{174,9,35,36},I::Text,L"插入文字   T",tool==TextTool);
    rule(215);
    for(int i=0;i<7;++i)c.swatch(i,229.5f+i*24,27,8.5f,prefs.customColor,i==prefs.color);
    rule(388);
    for(int i=0;i<3;i++) {
        Box b{396.f+i*30,11,29,32};
        c.link(Size0+i,b,tool==TextTool?L"字号   "+to_wstring(int(textSizes[i]))+L" px":
            i==0?L"细线  2 px":i==1?L"中线  5 px":L"粗线  10 px");
        if(i==prefs.thickness || hover==Size0+i)c.box(b,8,i==prefs.thickness?c.theme.soft:c.theme.faint);
        if(tool==TextTool)c.text(L"A",b,12.f+4*i,c.theme.text,true,1,true);
        else c.dot(b.X+14.5f,27,sizes[i]*.5f+1,c.theme.text);
    }
    rule(493);
    c.button(Undo,{500,9,34,36},I::Undo,L"撤销   Ctrl + Z",false,ink.canUndo());
    c.button(Redo,{534,9,34,36},I::Redo,L"重做   Ctrl + Y",false,ink.canRedo());
    c.button(Clear,{568,9,34,36},I::Delete,L"清空标注",false,ink.canUndo());
    c.button(Crop,{602,9,34,36},I::Crop,L"重新选择区域  X");
    rule(643);
    Box longer{652,9,90,36};
    c.link(LongShot,longer,L"向下滚动拼接长截图   L");
    c.box(longer,9,hover==LongShot?c.theme.softHover:c.theme.soft);
    c.icon(I::LongShot,670,27,19,c.theme.ink);
    c.text(L"长截图",{686,9,52,36},14,c.theme.ink,true);
    Box wide{746,9,68,36};
    c.link(WideShot,wide,L"向右滚动拼接长截图   Shift + L");
    c.box(wide,9,hover==WideShot?c.theme.softHover:c.theme.soft);
    c.path({{755,27},{770,27},{765,22}},c.theme.ink);
    c.path({{770,27},{765,32}},c.theme.ink);
    c.text(L"横向",{776,9,36,36},14,c.theme.ink,true);
    const auto tail=c.hits.size();
    c.g.TranslateTransform(72,0);
    c.button(Magnify,{748,9,35,36},I::Magnify,L"放大选区并编辑   Ctrl + 加号");
    c.button(ScanQr,{784,9,35,36},I::Qr,codes.empty()?L"识别选区二维码   Q":L"隐藏识别结果   Q",
        scanning || !codes.empty());
    rule(825);
    c.button(Close,{832,9,35,36},I::Close,L"退出截图   Esc");
    c.button(Save,{869,9,35,36},I::Save,L"保存选区   Ctrl + S");
    c.link(Copy,{911,9,87,36},L"复制并完成   Enter / Ctrl + C");
    c.box({911,9,87,36},9,hover==Copy?c.theme.hover:c.theme.accent,c.theme.outline);
    c.icon(I::Check,934,27,18,c.theme.onAccent);
    c.text(L"复制",{950,9,40,36},14,c.theme.onAccent,true);
    c.g.Restore(state);
    for(size_t i=tail;i<c.hits.size();++i)c.hits[i].box.X+=72;
    for(size_t i=afterTools;i<c.hits.size();++i)c.hits[i].box.X+=74;
    for(auto& h:hits) {
        auto& b=h.box;
        b={bx+b.X*s,by+b.Y*s,b.Width*s,b.Height*s};
    }
}
