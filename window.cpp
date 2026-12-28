#include "app.h"
#include "mobile.h"
#include "wireless/windows/entry.h"
#include "surface.h"
#include <shellscalingapi.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <psapi.h>

using ui::Pt;
using std::wstring;

static SIZE_T privateResidentBytes() {
    // Layout of PROCESS_MEMORY_COUNTERS_EX2, including on older Windows SDKs.
    struct Counters {
        PROCESS_MEMORY_COUNTERS_EX base;
        SIZE_T privateWorkingSetSize;
        ULONG64 sharedCommitUsage;
    } c{};
    if(!GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c),sizeof(c)))
        return 0;
    return c.privateWorkingSetSize;
}

static constexpr bool overBudget(SIZE_T bytes) {return bytes>10u*1024*1024;}

void App::checkMemory() {
    const auto now=GetTickCount64();
    if(!tray || mode!=Mode::Home || IsWindowVisible(hwnd) || source || dirty || pendingExit ||
       scrolling || overlay || bar.busy() || GetCapture() || now<nextTrim)return;
    GUITHREADINFO info{sizeof(info)};
    if(GetGUIThreadInfo(GetCurrentThreadId(),&info) && (info.flags&GUI_INMENUMODE))return;
    if(!overBudget(privateResidentBytes()))return;
    nextTrim=now+120000;
    // Discard only unused capacity. Never evict the contents of an editor.
    if(hits.empty())std::vector<ui::Hit>().swap(hits);
    if(codes.empty())std::vector<qr::Code>().swap(codes);
    HEAP_OPTIMIZE_RESOURCES_INFORMATION opt{HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION,0};
    HeapSetInformation(nullptr,HeapOptimizeResources,&opt,sizeof(opt));
    if(overBudget(privateResidentBytes()))EmptyWorkingSet(GetCurrentProcess());
}

// Keep touch gestures separate from pen strokes. The first pointer owns the
// drag. A second finger takes over both contacts until the pinch ends.
bool App::touch(UINT m,UINT id,Pt p,bool canceled) {
    if(!fingers.first && (mode==Mode::Home || overlay || pendingExit))return false;
    if(canceled) {
        if(id==fingers.first || id==fingers.second)abortDrag();
        return true;
    }
    if(m==WM_POINTERDOWN) {
        if(!fingers.first) {
            if(pointer || pressed || drag!=Drag::Idle)return true;
            // Let Windows promote touches on the draggable title bar as usual.
            if(!hit(p) && p.Y<area.Y)return false;
            const bool canvas=source && area.Contains(p) && !hit(p) &&
                !(mode==Mode::Editor && longImage && scrollTrack.Contains(p));
            fingers.first=pointer=id;
            fingers.a=p;fingers.onCanvas=canvas;
            down(p,1,false,canvas && mode==Mode::Editor && zoomed && !fingerDraw);
            return true;
        }
        if(palette.active() || textInput.active() || fingers.second || !fingers.onCanvas || !source || !area.Contains(p) || hit(p))return true;
        if(drag==Drag::Ink){stopShapeTimer();ink.cancel();}
        if(drag==Drag::Edit)ink.finishEdit(false);
        fingerDraw=false;
        drag=Drag::Pinch;
        fingers.second=id;
        fingers.b=p;
        const auto a=fingers.a;
        fingers.center={(a.X+p.X)/2,(a.Y+p.Y)/2};
        fingers.distance=std::max(8.f,std::hypot(a.X-p.X,a.Y-p.Y));
        fingers.startZoom=mode==Mode::Preview?lens:factor;
        fingers.startPan=pan;
        showTip=false;hover=0;
        refresh();
        return true;
    }
    if(!fingers.first)return false;
    if(id!=fingers.first && id!=fingers.second)return true;
    (id==fingers.first?fingers.a:fingers.b)=p;
    if(fingers.second) {
        const auto a=fingers.a,b=fingers.b;
        const float value=fingers.startZoom*std::hypot(a.X-b.X,a.Y-b.Y)/fingers.distance;
        if(mode==Mode::Preview)setLens(value);
        else zoomFrom(value,fingers.startZoom,fingers.startPan,fingers.center,{(a.X+b.X)/2,(a.Y+b.Y)/2});
        if(m==WM_POINTERUP) {
            // Rebase on the remaining contact so a pinch cannot leave a dot
            // or cause the canvas to jump when one finger is lifted.
            if(id==fingers.first) {
                fingers.first=pointer=fingers.second;
                fingers.a=b;
            }
            fingers.second=0;
            drag=mode==Mode::Editor && zoomed?Drag::Pan:Drag::Idle;
            anchor=fingers.a;panStart=pan;
        }
    } else if(m==WM_POINTERUP) {
        const bool choseTool=((pressed>=ui::Pen && pressed<=ui::Crop) || pressed==ui::SelectTool || pressed==ui::TextTool) && pressed==hit(p);
        fingers={};pointer=0;
        up(p);
        // Explicit tool selection also makes the zoomed canvas usable without a pen.
        if(choseTool && zoomed)fingerDraw=true;
    } else move(p);
    return true;
}

LRESULT CALLBACK App::shutterProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    if(m==WM_NCCREATE)SetWindowLongPtrW(h,GWLP_USERDATA,
        reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto self=reinterpret_cast<App*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(m==WM_CLOSE)return 0;
    if(self && self->mode==Mode::Preview && self->source) {
        switch(m) {
        case WM_POINTERDOWN:case WM_POINTERUPDATE:case WM_POINTERUP:
        case WM_POINTERCAPTURECHANGED:case 0x02CC:
            return SendMessageW(self->hwnd,m,w,l);
        case WM_LBUTTONDOWN:{
            if(self->pointer || self->pressed || self->drag!=Drag::Idle)return 0;
            POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            MapWindowPoints(h,self->hwnd,&pt,1);
            SetForegroundWindow(self->hwnd);
            // The main window owns mouse capture, including outside its bounds.
            return SendMessageW(self->hwnd,m,w,MAKELPARAM(pt.x,pt.y));
        }
        }
    }
    return DefWindowProcW(h,m,w,l);
}

void App::closeShutter() {
    if(shutterWindow) {
        HWND old=shutterWindow;
        shutterWindow=nullptr;
        DestroyWindow(old);
    }
}

void App::syncShutter() {
    if(mode!=Mode::Preview || !source || qrChoice>=0 || !externalShutter() ||
       !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        closeShutter();
        return;
    }
    POINT point=drag==Drag::Shutter?shutterScreen(shutterPoint):POINT{prefs.desktopX,prefs.desktopY};
    // 1.8.5 saved an absolute desktop point. Convert it before the first rotation.
    if(drag!=Drag::Shutter && (prefs.shutterX<0 || prefs.shutterY<0))rememberDesktopPoint(point);
    const auto monitor=MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if(!GetMonitorInfoW(monitor,&info))return;
    UINT dx=96,dy=96;
    GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dx,&dy);
    const int size=MulDiv(76,dx,96);
    const auto& work=info.rcWork;
    if(drag!=Drag::Shutter && prefs.shutterX>=0 && prefs.shutterY>=0) {
        point.x=work.left+MulDiv(prefs.shutterX,work.right-work.left,1000);
        point.y=work.top+MulDiv(prefs.shutterY,work.bottom-work.top,1000);
    }
    POINT dest{std::clamp(point.x,work.left+size/2,std::max(work.left+size/2,work.right-size+size/2))-size/2,
               std::clamp(point.y,work.top+size/2,std::max(work.top+size/2,work.bottom-size+size/2))-size/2};
    if(!shutterWindow) {
        WNDCLASSW wc{};
        wc.hInstance=module;
        wc.lpfnWndProc=shutterProc;
        wc.lpszClassName=L"LumiSnap.Shutter";
        wc.hCursor=LoadCursorW(nullptr,IDC_HAND);
        if(!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
        shutterWindow=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST,
            wc.lpszClassName,L"移动快门",WS_POPUP,dest.x,dest.y,size,size,hwnd,nullptr,module,this);
        if(!shutterWindow)return;
    }
    RECT r{};
    if(IsWindowVisible(shutterWindow) && GetWindowRect(shutterWindow,&r) && r.right-r.left==size) {
        if(r.left!=dest.x || r.top!=dest.y)
            SetWindowPos(shutterWindow,nullptr,dest.x,dest.y,0,0,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOSIZE);
        return;
    }
    Surface frame(size,size);
    if(!frame.previous || !frame.bits)return;
    {
        Gdiplus::Bitmap bitmap(size,size,size*4,PixelFormat32bppPARGB,static_cast<BYTE*>(frame.bits));
        Gdiplus::Graphics g(&bitmap);
        g.Clear(0);
        std::vector<ui::Hit> unused;
        ui::Canvas c(g,unused,0,size,size,size/76.f);
        c.theme=ui::themeFor(prefs.themeColor);
        c.dot(38,40,35,0x50000000);
        c.dot(38,38,32,ui::opacity(c.theme.inverse,150),ui::white,2.5f);
        c.dot(38,38,25,ui::opacity(c.theme.accent,235));
        c.icon(ui::Glyph::Camera,38,38,25,c.theme.onAccent);
    }
    POINT origin{};
    SIZE dimensions{size,size};
    BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    if(UpdateLayeredWindow(shutterWindow,nullptr,&dest,&dimensions,frame.dc,&origin,0,&blend,ULW_ALPHA))
        ShowWindow(shutterWindow,SW_SHOWNOACTIVATE);
}

void App::paint() {
    PAINTSTRUCT ps{};
    HDC dc=BeginPaint(hwnd,&ps);
    RECT r{};GetClientRect(hwnd,&r);
    const int w=r.right,h=r.bottom;
    if(w>0 && h>0 && !IsIconic(hwnd) && IsWindowVisible(hwnd)) {
        scale=overlay?dpi:mode==Mode::Home?std::min(w/float(homeW),h/float(homeH))
            :std::min({dpi,w/866.f,h/412.f});
        // While hovering the same window only the old and new loupe positions
        // change. Restore and redraw that rectangle, including any hint below it.
        const auto& damage=ps.rcPaint;
        const bool partial=overlay && !scrolling && !picker.revealed() &&
            buffer.size()==size_t(w)*h && !IsRectEmpty(&damage) && !EqualRect(&r,&damage);
        buffer.resize(size_t(w)*h);
        if(scrolling)std::fill(buffer.begin(),buffer.end(),0u);
        else if(overlay)overlayPixels(buffer.data(),w,h,partial?&damage:nullptr);
        {
            Gdiplus::Bitmap canvas(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(buffer.data()));
            Gdiplus::Graphics g(&canvas);
            ui::Canvas surface(g,hits,hover,w,h,scale);
            if(partial)g.SetClip(ui::Box{damage.left/scale,damage.top/scale,
                (damage.right-damage.left)/scale,(damage.bottom-damage.top)/scale});
            render(surface);
        }
        if(scrolling)presentScrollLayers(w,h);
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-h;
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        if(palette.active()) {
            struct Clip {HDC dc; HWND parent;} clip{dc,hwnd};
            EnumChildWindows(hwnd,[](HWND child,LPARAM arg)->BOOL {
                const auto& info=*reinterpret_cast<Clip*>(arg);
                RECT bounds{};
                if(IsWindowVisible(child) && GetWindowRect(child,&bounds)) {
                    MapWindowPoints(nullptr,info.parent,reinterpret_cast<POINT*>(&bounds),2);
                    ExcludeClipRect(info.dc,bounds.left,bounds.top,bounds.right,bounds.bottom);
                }
                return TRUE;
            },reinterpret_cast<LPARAM>(&clip));
        } else if(textInput.active()) {
            const auto box=textInput.bounds;
            ExcludeClipRect(dc,box.left,box.top,box.right,box.bottom);
        }
        SetDIBitsToDevice(dc,0,0,w,h,0,0,0,h,buffer.data(),&info,DIB_RGB_COLORS);
    }
    EndPaint(hwnd,&ps);
    if(mode==Mode::Preview || shutterWindow)syncShutter();
}
LRESULT CALLBACK App::proc(HWND h,UINT m,WPARAM w,LPARAM l) {
    App* app=reinterpret_cast<App*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(m==WM_NCCREATE) {
        app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->hwnd=h;
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));
    }
    if(!app) return DefWindowProcW(h,m,w,l);
    try {
        return app->handle(m,w,l);
    } catch(const std::bad_alloc&) {
        app->release();
        app->place(Mode::Home);
        app->notify(L"内存不足，已结束本次操作",true);
        return 0;
    }
}

LRESULT App::handle(UINT m,WPARAM w,LPARAM l) {
    if(taskbarCreated && m==taskbarCreated) {addTray();return 0;}
    const auto fromClient=[&]() {return Pt{GET_X_LPARAM(l)/scale,GET_Y_LPARAM(l)/scale};};
    switch(m) {
    case TRAY_EVENT:
        if(pendingExit) {
            if(l==WM_LBUTTONUP || l==WM_RBUTTONUP || l==NIN_SELECT || l==NIN_KEYSELECT || l==WM_CONTEXTMENU)activate();
            return 0;
        }
        if(l==WM_LBUTTONUP || l==NIN_SELECT || l==NIN_KEYSELECT) activate();
        else if(l==WM_RBUTTONUP||l==WM_CONTEXTMENU)menu();
        return 0;
    case SHOW_APP: activate();return 0;
    case CAMERA_DEVICES:
        if(w!=cameraQuery || cameraPresent==(l!=0))return 0;
        cameraPresent=l!=0;
        if(!cameraPresent && pendingExit==ui::Retake)setPrompt(ui::None);
        if(recording==1)listen(-1);
        else if(recording<0)registerKey(1);
        else bound[1]=false;
        if(mode==Mode::Home) {
            hits.clear();
            updateBar();
        }
        refresh();
        return 0;
    case EDGE_ACTION:
        if(mode==Mode::Home && prefs.edgeMode!=EdgeMode::Off && !pendingExit && (w==ui::Screen || w==ui::Camera))
            launch(w==ui::Camera);
        return 0;
    case EDGE_MOVED:
        if(bar.window()) {
            bar.savePosition(prefs);
            if(!files.save(prefs) && IsWindowVisible(hwnd))notify(L"悬浮条位置本次有效，无法写入 Data 文件夹",true);
        }
        return 0;
    case EXIT_APP: if(pendingExit)activate();else if(IsWindowEnabled(hwnd))invoke(ui::Power);return 0;
    case CAMERA_FRAME:
        // Keep the displayed frame available to the shutter until the next
        // paint. A posted notification can precede a click in the same queue.
        if(mode==Mode::Preview) {frameReady=true;refresh();}
        return 0;
    case SCROLL_PROGRESS:if(scrolling)refresh();return 0;
    case QR_READY:receiveCodes();return 0;
    case WM_COMMAND:
        if(palette.active() && HIWORD(w)==EN_CHANGE) {
            paletteChanged(reinterpret_cast<HWND>(l));return 0;
        }
        if(textInput.active() && reinterpret_cast<HWND>(l)==textInput.edit && HIWORD(w)==EN_CHANGE) {
            refresh();return 0;
        }
        break;
    case WM_HOTKEY:
        if(scrolling) {if(w==firstKeyId)invoke(ui::ScrollDone);return 0;}
        if(pendingExit) {activate();return 0;}
        if(recording<0 && IsWindowEnabled(hwnd) && (w==firstKeyId || w==firstKeyId+1))launch(w==firstKeyId+1);
        return 0;
    case WM_ERASEBKGND:return 1;
    case WM_DEVICECHANGE:case WM_SETTINGCHANGE:case WM_POWERBROADCAST:
        if(m==WM_DEVICECHANGE || (m==WM_POWERBROADCAST && w==PBT_APMRESUMEAUTOMATIC))
            SetTimer(hwnd,TIMER_CAMERAS,400,nullptr);
        if(mode==Mode::Home && prefs.automaticBar() && bar.window())
            SetTimer(hwnd,TIMER_KEYS,400,nullptr);
        break;
    case WM_PAINT:paint();return 0;
    case WM_DPICHANGED:{
        if(overlay)return 0;
        dpi=LOWORD(w)/96.f;
        const auto rect=reinterpret_cast<RECT*>(l);
        if(IsWindowVisible(hwnd)) SetWindowPos(hwnd,nullptr,rect->left,rect->top,rect->right-rect->left,
            rect->bottom-rect->top,SWP_NOZORDER|SWP_NOACTIVATE);
        refresh();return 0;}
    case WM_DISPLAYCHANGE:
        abortDrag();
        if(mode==Mode::Preview)orientPreview();
        if(palette.active())closePalette(false);
        if(textInput.active())endText(true);
        if(scrolling)stopScroll(scroll.count()>0);
        if(overlay) {
            abortDrag();
            if(!picker.locked() && !dirty) {hide();return 0;}
            if(!picker.locked())picker.selectAll();
            syncRegion();
            endOverlay();
            fit();
            place(Mode::Editor);
            notify(L"显示器布局已改变，已保留当前截图");
            return 0;
        }
        if(IsWindowVisible(hwnd) && !IsIconic(hwnd))place(mode,true);
        else if(mode==Mode::Home)updateBar();
        return 0;
    case WM_MOUSEACTIVATE:
        if(scrolling)return MA_NOACTIVATE;
        break;
    case WM_ACTIVATE:
        // Keep the overlay and preview visible while another app has focus.
        // Only a deliberate minimize or close should dismiss the surface.
        if(LOWORD(w)==WA_INACTIVE)topmost.scheduleCheck();
        break;
    case WM_WINDOWPOSCHANGED:
        if(mode!=Mode::Home && !(reinterpret_cast<const WINDOWPOS*>(l)->flags&SWP_NOZORDER) &&
           !(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_TOPMOST))topmost.scheduleCheck();
        break;
    case WM_SIZE:
        if(w==SIZE_MINIMIZED) {
            topmost.stop();
            if(mode!=Mode::Editor && tray)hide();
        } else if(mode!=Mode::Home && IsWindowVisible(hwnd)) {
            topmost.start(hwnd);
            topmost.scheduleCheck();
        }
        if(w!=SIZE_MINIMIZED)refresh();
        return 0;
    case WM_KILLFOCUS:
        if(palette.active() && IsChild(hwnd,reinterpret_cast<HWND>(w)))return 0;
        if(textInput.active() && reinterpret_cast<HWND>(w)==textInput.edit)return 0;
        if(recording>=0)listen(-1);
        space=false;
        if(pointer||pressed||drag!=Drag::Idle)abortDrag();
        if(pendingExit) {dialogFocus=ui::KeepEditing;keyboardFocus=false;refresh();}
        return 0;
    case WM_KEYDOWN:case WM_SYSKEYDOWN:
        if(m==WM_SYSKEYDOWN && w==VK_F4 && recording<0)break;
        if(!(l&0x40000000) || (w=='Z'||w=='Y'))key(UINT(w));
        return 0;
    case WM_KEYUP:case WM_SYSKEYUP:
        if(w==VK_SPACE && space){space=false;refresh();}
        return 0;
    case WM_SYSCHAR:case WM_CHAR:return 0;
    case WM_RBUTTONUP:
        if(qrChoice>=0){chooseCode(-1);return 0;}
        if(palette.active()){closePalette(false);return 0;}
        if(textInput.active()){endText(false);return 0;}
        if(scrolling)return 0;
        if(overlay && !pendingExit && !pointer && drag==Drag::Idle) {
            if(picker.locked())restartSelection();
            else invoke(ui::Close);
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        if(qrChoice>=0 || hit(fromClient())>=ui::QrCopy)return 0;
        if(scrolling)return 0;
        if(dialogClicked) {dialogClicked=false;return 0;}
        if(overlay && !pendingExit && !palette.active() && !textInput.active() && !hit(fromClient()) &&
           picker.locked() && visible.Contains(fromClient()) &&
           (barHidden || !barBox.Contains(fromClient())) && !picker.grip(physical(fromClient()),scale)) {
            invoke(ui::Copy);return 0;
        }
        if(!overlay && !palette.active() && !pendingExit && fromClient().Y<64 && !hit(fromClient())) {expand();return 0;}
        [[fallthrough]];
    case WM_LBUTTONDOWN:case WM_MBUTTONDOWN:{
        auto p=fromClient();
        if(pointer)return 0;
        if(m!=WM_MBUTTONDOWN)dialogClicked=pendingExit!=ui::None || qrChoice>=0 || hit(p)>=ui::QrCopy;
        if(!scrolling)SetFocus(hwnd);
        if(!overlay && !palette.active() && !pendingExit && m==WM_LBUTTONDOWN && p.Y<(mode==Mode::Home?77:62) && !hit(p) && !maximized) {
            if(recording>=0)listen(-1);
            SendMessageW(hwnd,WM_NCLBUTTONDOWN,HTCAPTION,GetMessagePos());
        } else down(p,1,false,m==WM_MBUTTONDOWN);
        return 0;}
    case WM_LBUTTONUP:case WM_MBUTTONUP:
        if(m==WM_MBUTTONUP && pendingExit)return 0;
        if(!pointer)up(fromClient());
        return 0;
    case WM_MOUSEMOVE:
        if(!tracking) {
            TRACKMOUSEEVENT request{sizeof(request),TME_LEAVE,hwnd,0};
            tracking=TrackMouseEvent(&request)!=FALSE;
        }
        if(!pointer)move(fromClient());
        return 0;
    case WM_MOUSELEAVE:
        tracking=false;hover=0;showTip=false;
        if(!overlay && mode==Mode::Editor && drag==Drag::Idle)cursor={-1,-1};
        refresh();return 0;
    case WM_MOUSEHWHEEL:
        if(!longImage || !horizontal)return 0;
        [[fallthrough]];
    case WM_MOUSEWHEEL:
        if(palette.active() || textInput.active())return 0;
        if(qrChoice>=0)chooseCode(-1);
        if(!overlay && !pendingExit && source && drag==Drag::Idle && !pointer && !pressed) {
            POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            ScreenToClient(hwnd,&p);
            Pt center{p.x/scale,p.y/scale};
            const float steps=GET_WHEEL_DELTA_WPARAM(w)/float(WHEEL_DELTA);
            if(mode==Mode::Preview && (area.Contains(center) ||
               (hit(center)>=ui::LensMinus && hit(center)<=ui::LensSlider))) {
                const float total=lensWheel+steps;
                const auto ticks=std::trunc(total);
                if(ticks)setLens(lens+ticks*.1f);
                lensWheel=total-ticks;
            } else if(mode==Mode::Editor && area.Contains(center)) {
                if(longImage && !(GET_KEYSTATE_WPARAM(w)&MK_CONTROL)) {
                    if(!scrollTrack.IsEmptyArea()) {
                        if(horizontal)pan.X+=steps*(m==WM_MOUSEHWHEEL?-104.f:104.f);
                        else pan.Y+=steps*104.f;
                        refresh();
                    }
                } else {
                    wheelZoom=SetTimer(hwnd,TIMER_ZOOM,120,nullptr)!=0;
                    zoom(factor*std::pow(1.2f,steps),center);
                }
            }
        }
        return 0;
    case WM_SETCURSOR:
        if(LOWORD(l)==HTCLIENT) {
            POINT p{};GetCursorPos(&p);ScreenToClient(hwnd,&p);
            Pt at{p.x/scale,p.y/scale};
            LPCWSTR id=IDC_ARROW;
            if(palette.active())id=hit(at)?IDC_HAND:IDC_ARROW;
            else if(overlay && !pendingExit)id=overlayCursor(at);
            else if(hit(at))id=IDC_HAND;
            else if(!pendingExit && mode==Mode::Editor && area.Contains(at)) {
                if(longImage && (drag==Drag::Scrollbar || scrollTrack.Contains(at)))id=IDC_HAND;
                else if(drag==Drag::Pan || space || handMode)id=IDC_SIZEALL;
                else if(visible.Contains(at))id=tool==ui::SelectTool?IDC_ARROW:tool==ui::TextTool?IDC_IBEAM:IDC_CROSS;
            }
            SetCursor(LoadCursorW(nullptr,id));return TRUE;
        }
        break;
    case WM_CAPTURECHANGED:if(!pointer && (pressed||drag!=Drag::Idle))abortDrag();return 0;
    case WM_POINTERCAPTURECHANGED:{
        const auto id=GET_POINTERID_WPARAM(w);
        if(id && (pointer==id || fingers.second==id))abortDrag();
        return 0;}
    case WM_POINTERDOWN:case WM_POINTERUPDATE:case WM_POINTERUP:{
        const auto id=GET_POINTERID_WPARAM(w);
        POINTER_INFO info{};
        if(!GetPointerInfo(id,&info)) {
            if(pointer==id || fingers.second==id){abortDrag();return 0;}
            break;
        }
        if(info.pointerType==PT_PEN) {pen(m,id);return 0;}
        if(info.pointerType==PT_TOUCH) {
            POINT at=info.ptPixelLocation;
            ScreenToClient(hwnd,&at);
            if(touch(m,id,{at.x/scale,at.y/scale},(info.pointerFlags&POINTER_FLAG_CANCELED)!=0))return 0;
        }
        break;}
    case 0x02CC: // WM_TABLET_QUERYSYSTEMGESTURESTATUS
        return 0x00000001 | 0x00010000; // Disable press-and-hold and flicks over the drawing surface.
    case WM_TIMER:
        if(w==TIMER_SHAPE) {
            if(!shapeDue || GetTickCount64()<shapeDue)return 0;
            stopShapeTimer();
            if(drag==Drag::Ink && ink.freehand() && ink.snapShape(3.f/ratio)!=Tool::Pen)refresh();
            return 0;
        }
        if(w==TIMER_PREVIEW){if(scrolling)showScrollPreview();return 0;}
        if(w==TIMER_CAMERAS) {
            KillTimer(hwnd,TIMER_CAMERAS);
            if(mode==Mode::Preview)orientPreview();
            Camera::detectDevices(hwnd,CAMERA_DEVICES,++cameraQuery);
            if(mode==Mode::Preview && !infrared)camera.refreshInfrared();
            return 0;
        }
        if(w==TIMER_MEMORY) {
            KillTimer(hwnd,TIMER_MEMORY);
            if(mode!=Mode::Home || IsWindowVisible(hwnd))return 0;
            SetTimer(hwnd,TIMER_MEMORY,30000,nullptr);
            checkMemory();return 0;
        }
        if(topmost.onTimer(w)){topmost.maintain();return 0;}
        if(w==TIMER_KEYS) {
            if(mode==Mode::Home && prefs.automaticBar())updateBar(false);
            else KillTimer(hwnd,TIMER_KEYS);
            return 0;
        }
        if(w==TIMER_TRAY) {addTray();return 0;}
        if(w==TIMER_NOTE)note.clear();
        if(w==TIMER_ZOOM)wheelZoom=false;
        if(w==TIMER_TIP)showTip=true;
        KillTimer(hwnd,w);refresh();return 0;
    case WM_CLOSE:invoke(ui::Close);return 0;
    case WM_DESTROY:{
        closeShutter();
        KillTimer(hwnd,TIMER_MEMORY);
        if(palette.active())closePalette(false);
        endText(false);
        clearCodes();
        topmost.stop();
        KillTimer(hwnd,TIMER_KEYS);
        bar.destroy();
        if(scrolling){clearScrollLayers();scroll.cancel();}
        camera.stop();
        for(int i=0;i<2;i++)if(bound[i])UnregisterHotKey(hwnd,firstKeyId+i);
        NOTIFYICONDATAW d{sizeof(d)};d.hWnd=hwnd;d.uID=1;
        if(tray)Shell_NotifyIconW(NIM_DELETE,&d);
        PostQuitMessage(0);return 0;}
    }
    return DefWindowProcW(hwnd,m,w,l);
}

int App::run(HINSTANCE h,bool background) {
    module=h;
    files.init();prefs=files.read();
    icon=static_cast<HICON>(LoadImageW(h,MAKEINTRESOURCEW(101),IMAGE_ICON,0,0,LR_DEFAULTSIZE|LR_SHARED));
    WNDCLASSEXW cls{sizeof(cls)};
    cls.lpfnWndProc=proc;cls.lpszClassName=mobileEditor?L"LumiSnap.MobilePhoto":windowClass;cls.hInstance=h;
    cls.hIcon=icon;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.style=CS_DBLCLKS|CS_DROPSHADOW;
    if(!RegisterClassExW(&cls))return 1;
    if(!mobileEditor)taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    if(!CreateWindowExW(WS_EX_APPWINDOW,cls.lpszClassName,title,WS_POPUP|WS_SYSMENU|WS_MINIMIZEBOX,
        0,0,homeW,homeH,nullptr,nullptr,h,this))return 2;
    DWORD corners=2;
    DwmSetWindowAttribute(hwnd,static_cast<DWMWINDOWATTRIBUTE>(33),&corners,sizeof(corners));
    if(mobileEditor){
        cameraPresent=false;
        edit(source,true);
        SetEvent(mobileReady);
    }else{
    bar.init(module,hwnd);
    if(prefs.themeColor!=ui::pine)updateThemeIcon();
    cameraPresent=false;
    Camera::detectDevices(hwnd,CAMERA_DEVICES,++cameraQuery);
    addTray();registerKeys();
    if(tray)discovery(true);
    SetTimer(hwnd,TIMER_MEMORY,5000,nullptr);
    if(!background||!tray||!bound[0])place(Mode::Home);
    else updateBar();
    }
    MSG message{};
    while(GetMessageW(&message,nullptr,0,0)>0) {
        TranslateMessage(&message);DispatchMessageW(&message);
    }
    if(themeIcon){DestroyIcon(themeIcon);themeIcon=nullptr;}
    return 0;
}

#ifndef LUMI_TEST
int WINAPI wWinMain(HINSTANCE module,HINSTANCE,LPWSTR cmd,int) {
    // Route children before taking the desktop mutex or starting the tray.
    std::wstring_view args(cmd);
    if(args.starts_with(wireless::discoveryArg))
        return wireless::discover(module,cmd+std::size(wireless::discoveryArg)-1);
    if(args.starts_with(wireless::linkArg))
        return wireless::connectPhone(cmd+std::size(wireless::linkArg)-1);
    bool background=_wcsicmp(cmd,L"--tray")==0;
    bool quit=_wcsicmp(cmd,L"--quit")==0;
    unsigned long long mapping=0,ready=0;unsigned length=0;
    bool mobile=swscanf_s(cmd,L"--mobile %llu %u %llu",&mapping,&length,&ready)==3;
    HANDLE mutex=mobile?nullptr:CreateMutexW(nullptr,FALSE,L"Local\\LumiSnap.Desktop.CAF313");
    if(mutex && GetLastError()==ERROR_ALREADY_EXISTS) {
        if(!background) {
            HWND first=FindWindowW(windowClass,nullptr);
            if(first) {
                if(!quit) SetForegroundWindow(first);
                PostMessageW(first,quit?EXIT_APP:SHOW_APP,0,0);
            }
        }
        CloseHandle(mutex);return 0;
    }
    if(quit) {if(mutex)CloseHandle(mutex);return 0;}
    HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    Gdiplus::GdiplusStartupInput opt;ULONG_PTR cookie=0;
    int rc=1;
    if(SUCCEEDED(com) && Gdiplus::GdiplusStartup(&cookie,&opt,nullptr)==Gdiplus::Ok) {
        {App app;
            if(mobile){
                try{app.source=readMobilePhoto((HANDLE)mapping,length);}catch(...){}
                CloseHandle((HANDLE)mapping);
                app.mobileEditor=true;app.mobileReady=(HANDLE)ready;
            }
            if(!mobile || app.source)rc=app.run(module,background);
        }
        Gdiplus::GdiplusShutdown(cookie);
    }
    if(SUCCEEDED(com))CoUninitialize();
    if(mutex)CloseHandle(mutex);
    if(rc && !mobile)MessageBoxW(nullptr,L"初始化失败，请检查 Windows 组件是否可用。",title,MB_ICONERROR);
    return rc;
}
#else
#include "tests.inl"
#endif
