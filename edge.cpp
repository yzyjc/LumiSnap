#include "surface.h"
#include "edge.h"
#include <windowsx.h>
#include <shellscalingapi.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#pragma comment(lib,"shcore.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"dwmapi.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"uuid.lib")

namespace {
constexpr wchar_t edgeClass[]=L"LumiSnap.EdgeBar.15A567";
constexpr UINT_PTR watch=1,recheck=2;
constexpr UINT watchMs=600;
constexpr ULONGLONG timeout=5000;
constexpr UINT noFocus=SWP_NOACTIVATE|SWP_NOOWNERZORDER;
// Out-of-context WinEvents run on the UI thread that registered them.
thread_local TopmostWatch* activeWatch=nullptr;
LONG px(float logical,float scale){return std::lround(logical*scale);}
int grip(bool floating){return floating?36:24;}
bool display(POINT target,MONITORINFO& info,float& scale) {
    auto monitor=MonitorFromPoint(target,MONITOR_DEFAULTTONEAREST);
    if(!GetMonitorInfoW(monitor,&info) || IsRectEmpty(&info.rcWork))return false;
    UINT dx=96,dy=96;
    GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dx,&dy);
    const RECT r=info.rcWork;
    scale=std::min({dx/96.f,(r.right-r.left)/200.f,(r.bottom-r.top)/96.f});
    return scale>0;
}
DWORD cloaked(HWND w) {
    DWORD flags=0;
    DwmGetWindowAttribute(w,DWMWA_CLOAKED,&flags,sizeof(flags));
    return flags;
}
void followDesktop(HWND bar) {
    // Only move our own bar, and only when the shell has put it on a
    // different virtual desktop. Never switch the user's active desktop.
    HWND front=GetForegroundWindow();
    if(!front || front==bar)return;
    Microsoft::WRL::ComPtr<IVirtualDesktopManager> manager;
    if(FAILED(CoCreateInstance(CLSID_VirtualDesktopManager,nullptr,CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(&manager))))return;
    BOOL current=TRUE;
    GUID id{};
    if(SUCCEEDED(manager->IsWindowOnCurrentVirtualDesktop(bar,&current)) && !current &&
       SUCCEEDED(manager->IsWindowOnCurrentVirtualDesktop(front,&current)) && current &&
       SUCCEEDED(manager->GetWindowDesktopId(front,&id)) && !IsEqualGUID(id,GUID_NULL))
        manager->MoveWindowToDesktop(bar,id);
}
bool covered(HWND target,RECT area) {
    // Multiple windows can share WS_EX_TOPMOST. Only raise a window if a
    // visible window higher in the stack actually overlaps it.
    if(!GetWindow(target,GW_HWNDPREV))return false;
    struct Check { HWND target; RECT area; bool blocked; } check{target,area,false};
    EnumWindows([](HWND w,LPARAM param)->BOOL {
        auto& state=*reinterpret_cast<Check*>(param);
        if(w==state.target)return FALSE;
        RECT r{},part{};
        if(IsWindowVisible(w) && !IsIconic(w) && GetWindowRect(w,&r) &&
           IntersectRect(&part,&state.area,&r) && GetWindow(w,GW_OWNER)!=state.target && !cloaked(w)) {
            state.blocked=true;
            return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&check));
    return check.blocked;
}


}

namespace dock {
static int panelWidth(bool camera) {return camera?panel:panel-72;}
RECT bounds(RECT work,float scale,Position pos,bool expanded,bool camera) {
    const LONG handle=px(float(grip(pos.floating)),scale);
    const LONG w=expanded?px(float(panelWidth(camera)+grip(pos.floating)),scale):handle;
    const LONG h=px(height,scale);
    const LONG travel=std::max(0L,work.right-work.left-handle);
    const LONG x=work.left+(pos.floating?MulDiv(travel,pos.x,1000):pos.left?0:travel);
    const LONG y=work.top+MulDiv(std::max(0L,work.bottom-work.top-h),pos.y,1000);
    const LONG left=std::clamp(pos.left?x:x+handle-w,work.left,std::max(work.left,work.right-w));
    return {left,y,left+w,y+h};
}
Position drop(RECT work,float scale,POINT center) {
    Position p;
    p.left=center.x<work.left+(work.right-work.left)/2;
    const LONG snap=px(34,scale);
    p.floating=center.x>work.left+snap && center.x<work.right-snap;
    auto relative=[](LONG at,LONG start,LONG end,LONG length) {
        const LONG available=end-start-length;
        if(available<=0)return 500;
        return MulDiv(std::clamp(at-start-length/2,0L,available),1000,available);
    };
    p.x=relative(center.x,work.left,work.right,px(float(grip(true)),scale));
    p.y=relative(center.y,work.top,work.bottom,px(height,scale));
    return p;
}

void draw(ui::Canvas& c,Position pos,bool expanded,int pressed,bool camera) {
    using namespace ui;
    const float g=float(grip(pos.floating));
    const float x=pos.left || !expanded?0.f:float(panelWidth(camera));
    const float center=x+g/2;
    Box tab{x,pos.floating?12.f:6.f,g,pos.floating?72.f:84.f};
    c.link(BarHandle,tab);
    const bool hot=c.hover==BarHandle || pressed==BarHandle;
    const Color fill=pressed==BarHandle?opacity(c.theme.pressed,244):
        expanded||hot?opacity(c.theme.hover,236):opacity(c.theme.accent,195);
    const auto fg=c.theme.onAccent;
    const auto border=opacity(fg,132);
    if(pos.floating) {
        c.box(pad(tab,1),17,fill,border);
        c.icon(expanded?(pos.left?Glyph::Back:Glyph::Next):Glyph::Screen,center,40,20,fg);
        for(int i=0;i<3;i++)c.dot(center+5*(i-1),60,1.45f,opacity(fg,225));
    } else {
        // The far side of the rounded rectangle is clipped flush with the edge.
        Box r=tab;
        r.Width+=14;if(pos.left)r.X-=14;
        c.box(r,12,fill,border);
        if(hot || expanded)c.icon(pos.left!=expanded?Glyph::Next:Glyph::Back,center,48,18,fg);
        else {
            c.box({center-1.5f,34,3,28},1.5f,opacity(fg,234));
            c.dot(center,27,2,fg==white?gold:c.theme.ink);
        }
    }
    if(!expanded)return;
    const float bx=pos.left?g+9:7;
    const Box card{bx,9,float(panelWidth(camera)-16),76};
    for(int i=1;i<=6;++i) {
        Box shadow=pad(card,-float(i));shadow.Y+=2;
        c.box(shadow,17.f+i,0x0b0b2520);
    }
    c.box(card,17,0xfeffffff,c.theme.line);
    if(camera)c.path({{bx+74,25},{bx+74,69}},c.theme.line,1);
    for(int i=0;i<(camera?2:1);i++) {
        const int id=i?ui::Camera:Screen;
        const Box b{bx+5+i*72,14,66,66};
        c.link(id,b);
        if(pressed==id || c.hover==id)c.box(b,12,pressed==id?c.theme.softHover:c.theme.soft);
        c.icon(i?Glyph::Camera:Glyph::Screen,b.X+33,35,25,c.theme.ink);
        c.text(i?L"拍照":L"截图",{b.X,49,b.Width,25},13.5f,c.theme.text,true,1);
    }
}
}

bool EdgeBar::init(HINSTANCE module,HWND recipient) {
    owner=recipient;
    WNDCLASSW cls{};
    cls.lpfnWndProc=proc;cls.lpszClassName=edgeClass;cls.hInstance=module;
    cls.hCursor=LoadCursorW(nullptr,IDC_HAND);
    if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
    constexpr DWORD style=WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_LAYERED|WS_EX_TOPMOST;
    return CreateWindowExW(style,edgeClass,L"拾光悬浮条",WS_POPUP,0,0,0,0,
        nullptr,nullptr,module,this)!=nullptr;
}
void EdgeBar::destroy() {
    hide();
    if(hwnd)DestroyWindow(hwnd);
    hwnd=owner=nullptr;
}
void EdgeBar::resetInput() {
    pressed=hover=0;pointer=0;dragging=false;
    if(hwnd && GetCapture()==hwnd)ReleaseCapture();
}
void EdgeBar::retract() {
    resetInput();
    expanded=false;openedOver=nullptr;
    if(hwnd && IsWindowVisible(hwnd))ShowWindow(hwnd,SW_HIDE);
}
void TopmostWatch::start(HWND window) {
    if(!window || target==window)return;
    if(activeWatch)activeWatch->stop();
    target=window;
    activeWatch=this;
    auto listen=[](DWORD event) {
        return SetWinEventHook(event,event,nullptr,changed,0,0,
            WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    };
    foregroundHook=listen(EVENT_SYSTEM_FOREGROUND);
    showHook=listen(EVENT_OBJECT_SHOW);
    orderHook=listen(EVENT_OBJECT_REORDER);
    // Fallback for silent z-order changes and unavailable notifications.
    SetTimer(target,watch,watchMs,nullptr);
}
void CALLBACK TopmostWatch::changed(HWINEVENTHOOK,DWORD event,HWND w,LONG object,LONG child,DWORD,DWORD) {
    if(!activeWatch)return;
    if(event!=EVENT_SYSTEM_FOREGROUND) {
        if(object!=OBJID_WINDOW || child!=CHILDID_SELF || !w)return;
        if(GetWindowLongPtrW(w,GWL_STYLE)&WS_CHILD)return;
    }
    activeWatch->scheduleCheck();
}
void TopmostWatch::scheduleCheck() {
    // Coalesce bursts from opening a window or restoring a desktop.
    if(target && !checkPending)
        checkPending=SetTimer(target,recheck,24,nullptr)!=0;
}
bool TopmostWatch::onTimer(UINT_PTR id) {
    if(id==recheck && target){KillTimer(target,recheck);checkPending=false;}
    return id==watch || id==recheck;
}
void TopmostWatch::maintain() {
    RECT area{};
    if(!target || !IsWindowVisible(target) || IsIconic(target) || cloaked(target) ||
       !GetWindowRect(target,&area))return;
    if(!(GetWindowLongPtrW(target,GWL_EXSTYLE)&WS_EX_TOPMOST) || covered(target,area))
        SetWindowPos(target,HWND_TOPMOST,0,0,0,0,noFocus|SWP_NOMOVE|SWP_NOSIZE);
}
void TopmostWatch::stop() {
    if(activeWatch==this)activeWatch=nullptr;
    for(auto hook:{foregroundHook,showHook,orderHook})if(hook)UnhookWinEvent(hook);
    foregroundHook=showHook=orderHook=nullptr;
    if(target){KillTimer(target,watch);KillTimer(target,recheck);}
    target=nullptr;
    checkPending=false;
}
void EdgeBar::keepOnTop() {
    if(!hwnd || !enabled || !IsWindowVisible(hwnd))return;
    if(cloaked(hwnd)&DWM_CLOAKED_SHELL)followDesktop(hwnd);
    topmost.maintain();
}
void EdgeBar::hide() {
    enabled=false;
    topmost.stop();
    retract();
}
void EdgeBar::sync(const Preferences& prefs,bool camera) {
    cameraPresent=camera;
    if(!hwnd)return;
    if(prefs.edgeMode==EdgeMode::Off){hide();return;}
    resetInput();
    expanded=false;
    monitor={prefs.edgeMonitorX,prefs.edgeMonitorY};
    position={prefs.edgeLeft,prefs.edgeFloating,prefs.edgeX,prefs.edgeY};
    theme=ui::themeFor(prefs.themeColor);
    enabled=true;
    topmost.start(hwnd);
    update(true);
}
void EdgeBar::savePosition(Preferences& prefs) const {
    prefs.edgeMonitorX=monitor.x;prefs.edgeMonitorY=monitor.y;
    prefs.edgeLeft=position.left;prefs.edgeFloating=position.floating;
    prefs.edgeX=position.x;prefs.edgeY=position.y;
}
void EdgeBar::update(bool repaint) {
    if(!enabled || !hwnd)return;
    if(dragging){keepOnTop();return;}
    MONITORINFO info{sizeof(info)};
    float dpi{};
    auto front=GetForegroundWindow();
    if(!display(monitor,info,dpi)) {
        retract();return;
    }
    if(expanded && !pressed && (front!=openedOver || GetTickCount64()-lastUse>=timeout)) {
        expanded=false;hover=0;repaint=true;
    }
    present(dock::bounds(info.rcWork,dpi,position,expanded,cameraPresent),dpi,position,repaint);
    keepOnTop();
}
void EdgeBar::present(RECT area,float dpi,dock::Position pos,bool repaint) {
    POINT dest{area.left,area.top};
    SIZE size{area.right-area.left,area.bottom-area.top};
    if(IsIconic(hwnd))ShowWindow(hwnd,SW_SHOWNOACTIVATE);
    const bool shown=IsWindowVisible(hwnd)!=FALSE;
    RECT actual{};
    if(!repaint && shown && scale==dpi && (bounds.right-bounds.left)==size.cx &&
       (bounds.bottom-bounds.top)==size.cy && GetWindowRect(hwnd,&actual) &&
       actual.right-actual.left==size.cx && actual.bottom-actual.top==size.cy) {
        if(!EqualRect(&actual,&area)) {
            SetWindowPos(hwnd,HWND_TOPMOST,dest.x,dest.y,0,0,SWP_NOSIZE|noFocus);
            bounds=area;
        }
        return;
    }
    Surface frame(size.cx,size.cy);
    if(!frame.previous || !frame.bits)return;
    {
        Gdiplus::Bitmap bitmap(size.cx,size.cy,size.cx*4,PixelFormat32bppPARGB,static_cast<BYTE*>(frame.bits));
        Gdiplus::Graphics g(&bitmap);
        g.Clear(0);
        ui::Canvas c(g,hits,hover,size.cx,size.cy,dpi);
        c.theme=theme;
        dock::draw(c,pos,expanded,pressed,cameraPresent);
    }
    POINT origin{};
    BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    if(!UpdateLayeredWindow(hwnd,nullptr,&dest,&size,frame.dc,&origin,0,&blend,ULW_ALPHA)) {
        retract();return;
    }
    bounds=area;scale=dpi;
    if(!shown)SetWindowPos(hwnd,HWND_TOPMOST,0,0,0,0,noFocus|SWP_SHOWWINDOW|SWP_NOMOVE|SWP_NOSIZE);
}
int EdgeBar::hit(POINT pt) const {
    if(!enabled || !PtInRect(&bounds,pt))return 0;
    const ui::Pt p{(pt.x-bounds.left)/scale,(pt.y-bounds.top)/scale};
    for(auto& item:hits)if(item.box.Contains(p))return item.id;
    return 0;
}
void EdgeBar::down(POINT pt,UINT id) {
    if(!enabled || pressed || !IsWindowVisible(hwnd))return;
    const int button=hit(pt);
    if(!button)return;
    pressed=hover=button;press=pt;pointer=id;
    lastUse=GetTickCount64();
    if(button==ui::BarHandle) {
        const LONG half=px(float(grip(position.floating)),scale)/2;
        const LONG centerX=position.left?bounds.left+half:bounds.right-half;
        offset={centerX-pt.x,bounds.top+(bounds.bottom-bounds.top)/2-pt.y};
    }
    if(!id)SetCapture(hwnd);
    update(true);
}
void EdgeBar::move(POINT pt) {
    if(!enabled || !IsWindowVisible(hwnd))return;
    lastUse=GetTickCount64();
    const LONG slop=px(pointer?8.f:5.f,scale);
    if(pressed==ui::BarHandle && (dragging || std::abs(pt.x-press.x)>slop || std::abs(pt.y-press.y)>slop)) {
        MONITORINFO info{sizeof(info)};
        float dpi{};
        if(!display(pt,info,dpi))return;
        const bool first=!dragging;
        dragging=true;expanded=false;
        const POINT center{pt.x+offset.x,pt.y+offset.y};
        const auto pos=dock::drop(info.rcWork,dpi,center);
        const RECT r=dock::bounds(info.rcWork,dpi,pos,false);
        present(r,dpi,pos,first || !pos.floating);
        return;
    }
    int id=hit(pt);
    if(id!=hover){hover=id;update(true);}
}
void EdgeBar::up(POINT pt) {
    if(!pressed)return;
    const int button=pressed;
    move(pt);
    const bool moved=dragging;
    const bool clicked=pressed && !moved && hit(pt)==button;
    resetInput();
    if(moved) {
        MONITORINFO info{sizeof(info)};
        float dpi{};
        if(display(pt,info,dpi)) {
            position=dock::drop(info.rcWork,dpi,{pt.x+offset.x,pt.y+offset.y});
            monitor={info.rcMonitor.left,info.rcMonitor.top};
            PostMessageW(owner,EDGE_MOVED,0,0);
        }
    } else if(clicked && button==ui::BarHandle) {
        expanded=!expanded;
        openedOver=GetForegroundWindow();
        lastUse=GetTickCount64();
    } else if(clicked && (button==ui::Screen || button==ui::Camera)) {
        hide(); // Remove both the grip and the panel before capture's DwmFlush.
        PostMessageW(owner,EDGE_ACTION,button,0);
        return;
    }
    update(true);
}

LRESULT CALLBACK EdgeBar::proc(HWND h,UINT m,WPARAM w,LPARAM l) {
    auto self=reinterpret_cast<EdgeBar*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(m==WM_NCCREATE) {
        self=static_cast<EdgeBar*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        self->hwnd=h;
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    if(!self)return DefWindowProcW(h,m,w,l);
    try {return self->handle(m,w,l);}
    catch(const std::bad_alloc&){self->hide();return 0;}
}

LRESULT EdgeBar::handle(UINT m,WPARAM w,LPARAM l) {
    auto screen=[&](){
        POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        ClientToScreen(hwnd,&pt);return pt;
    };
    switch(m) {
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_POINTERACTIVATE:return PA_NOACTIVATE;
    case WM_ERASEBKGND:return 1;
    case WM_TIMER:
        if(topmost.onTimer(w))update(false);
        return 0;
    case WM_WINDOWPOSCHANGED:{
        const auto pos=reinterpret_cast<const WINDOWPOS*>(l);
        if((pos->flags&SWP_HIDEWINDOW) || (!(pos->flags&SWP_NOZORDER) &&
           pos->hwndInsertAfter!=HWND_TOPMOST))topmost.scheduleCheck();
        return DefWindowProcW(hwnd,m,w,l);}
    case WM_DISPLAYCHANGE:case WM_SETTINGCHANGE:case WM_POWERBROADCAST:
        topmost.scheduleCheck();return DefWindowProcW(hwnd,m,w,l);
    case WM_DPICHANGED:return 0; // Placement uses the target monitor's scale.
    case WM_CLOSE:
    case WM_RBUTTONUP:resetInput();expanded=false;update(true);return 0;
    case WM_LBUTTONDOWN:if(!pointer)down(screen(),0);return 0;
    case WM_LBUTTONUP:if(!pointer)up(screen());return 0;
    case WM_MOUSEMOVE:
        if(!pointer) {
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};
            TrackMouseEvent(&track);
            move(screen());
        }
        return 0;
    case WM_MOUSELEAVE:if(hover && !pressed){hover=0;update(true);}return 0;
    case WM_POINTERDOWN:case WM_POINTERUPDATE:case WM_POINTERUP:{
        const UINT id=GET_POINTERID_WPARAM(w);
        POINTER_INFO pi{};
        if(!GetPointerInfo(id,&pi) || (pi.pointerFlags&POINTER_FLAG_CANCELED)) {
            if(pointer==id){resetInput();update(true);}
            return 0;
        }
        if(m==WM_POINTERDOWN && (pi.pointerFlags&POINTER_FLAG_PRIMARY))down(pi.ptPixelLocation,id);
        else if(pointer==id) {
            if(m==WM_POINTERUP)up(pi.ptPixelLocation);
            else move(pi.ptPixelLocation);
        }
        return 0;}
    case WM_CAPTURECHANGED:if(pointer || !pressed)return 0;break;
    case WM_POINTERCAPTURECHANGED:if(!pointer || pointer!=GET_POINTERID_WPARAM(w))return 0;break;
    case WM_CANCELMODE:break;
    case 0x02CC:return 0x00000001|0x00010000; // No press-and-hold or flicks on the grip.
    default:return DefWindowProcW(hwnd,m,w,l);
    }
    resetInput();update(true);
    return 0;
}
