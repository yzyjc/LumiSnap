#include "app.h"
#include "camera_zoom.h"
#include "theme_icon.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <iterator>
#include <cstring>

#pragma comment(lib,"dwmapi.lib")
#pragma comment(lib,"shcore.lib")
#pragma comment(lib,"user32.lib")

using std::wstring;
using ui::Box;
using ui::Pt;
using namespace ui;
namespace {
#ifdef LUMI_TEST
// Do not let physical modifier keys change simulated editor shortcuts.
bool held(int) { return false; }
#else
bool held(int vk) { return (GetKeyState(vk)&0x8000)!=0; }
#endif
bool modifier(UINT vk) {
    return vk==VK_SHIFT||vk==VK_CONTROL||vk==VK_MENU||vk==VK_LWIN||vk==VK_RWIN||
        (vk>=VK_LSHIFT&&vk<=VK_RMENU);
}
UINT modsNow() {
    return (held(VK_CONTROL)?MOD_CONTROL:0)|(held(VK_MENU)?MOD_ALT:0)|
        (held(VK_SHIFT)?MOD_SHIFT:0)|((held(VK_LWIN)||held(VK_RWIN))?MOD_WIN:0);
}

}
void App::refresh() { if(hwnd) InvalidateRect(hwnd,nullptr,FALSE); }
void App::notify(wstring message,bool warn) {
    note=std::move(message);warning=warn;
    if(hwnd) SetTimer(hwnd,TIMER_NOTE,warn?3700:2000,nullptr);
    refresh();
}

void App::key(UINT vk) {
    if(palette.active()){paletteKey(vk);return;}
    if(textInput.active()) {
        if(vk==VK_ESCAPE || vk==VK_RETURN)endText(vk==VK_RETURN);
        else SetFocus(textInput.edit);
        return;
    }
    if(scrolling) {
        if(vk==VK_ESCAPE)invoke(ScrollCancel);
        else if(vk==VK_RETURN)invoke(ScrollDone);
        return;
    }
    if(pendingExit) {
        if(vk==VK_ESCAPE)invoke(KeepEditing);
        else if(!held(VK_MENU) && !held(VK_CONTROL)) {
            if(vk==VK_RETURN || vk==VK_SPACE)invoke(dialogFocus);
            else if(vk==VK_TAB || vk==VK_LEFT || vk==VK_RIGHT) {
                if(vk==VK_TAB)dialogFocus=dialogFocus==KeepEditing?Discard:KeepEditing;
                else dialogFocus=vk==VK_LEFT?Discard:KeepEditing;
                keyboardFocus=true;
                refresh();
            }
        }
        return;
    }
    if(recording>=0) {bind(vk);return;}
    if(qrChoice>=0) {
        if(modifier(vk))return;
        if(vk==VK_ESCAPE){chooseCode(-1);return;}
        if(vk=='C' && held(VK_CONTROL)){codeAction(QrCopy);return;}
        if(vk==VK_RETURN)return;
        chooseCode(-1);
    }
    if(vk==VK_ESCAPE) {
        if(drag!=Drag::Idle)abortDrag();
        else if(mode==Mode::Editor && ink.selected()){ink.deselect();refresh();}
        else invoke(Close);
        return;
    }
    if(mode==Mode::Preview && (vk==VK_SPACE || vk==VK_RETURN)){invoke(Shot);return;}
    if(mode!=Mode::Editor || drag!=Drag::Idle)return;
    if(overlay) {
        if(held(VK_CONTROL) && vk=='A') {
            picker.selectAll();syncRegion();barMoved=barHidden=false;
            hits.clear();refresh();return;
        }
        if(!picker.locked())return;
        if(vk=='L' && (modsNow()&~MOD_SHIFT)==0){invoke(held(VK_SHIFT)?WideShot:LongShot);return;}
        if(vk==VK_RETURN){invoke(Copy);return;}
        if(vk==VK_TAB){barHidden=!barHidden;hover=0;hits.clear();refresh();return;}
    }
    if(held(VK_CONTROL)) {
        if(overlay && (vk==VK_OEM_PLUS||vk==VK_ADD)){invoke(Magnify);return;}
        if(overlay && (vk=='0'||vk==VK_OEM_MINUS||vk==VK_SUBTRACT))return;
        switch(vk) {
        case 'S':invoke(Save);break;
        case 'C':invoke(Copy);break;
        case 'Z':invoke(held(VK_SHIFT)?Redo:Undo);break;
        case 'Y':invoke(Redo);break;
        case '0':invoke(Fit);break;
        case VK_OEM_PLUS:case VK_ADD:invoke(Plus);break;
        case VK_OEM_MINUS:case VK_SUBTRACT:invoke(Minus);break;
        }
    } else {
        switch(vk) {
        case 'V':if(!modsNow())invoke(SelectTool);break;
        case VK_DELETE:if(tool==SelectTool && ink.deleteSelected()){dirty=true;refresh();}break;
        case 'B':invoke(ui::Pen);break;
        case 'D':if(!modsNow())invoke(ui::Line);break;
        case 'R':invoke(ui::Rectangle);break;
        case 'O':invoke(ui::Ellipse);break;
        case 'E':invoke(Eraser);break;
        case 'T':if(!modsNow())invoke(TextTool);break;
        case 'Q':if(!modsNow())invoke(ScanQr);break;
        case 'X':invoke(Crop);break;
        case 'H':if(!overlay && !modsNow())invoke(Hand);break;
        case 'M':if(photo && !modsNow())invoke(Mirror);break;
        case VK_SPACE:if(!overlay){space=true;refresh();}break;
        }
    }
}
POINT App::shutterScreen(Pt p) const {
    POINT pt{LONG(std::lround(p.X*scale)),LONG(std::lround(p.Y*scale))};
    if(hwnd)ClientToScreen(hwnd,&pt);
    return pt;
}
bool App::outsidePreviewWindow() const {
    return shutterPoint.X<0 || shutterPoint.X>=area.Width || shutterPoint.Y<0 ||
           shutterPoint.Y>=area.GetBottom()+98;
}
void App::rememberDesktopPoint(POINT point) {
    MONITORINFO info{sizeof(info)};
    if(!GetMonitorInfoW(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&info))return;
    const auto& r=info.rcWork;
    prefs.desktopX=info.rcMonitor.left;
    prefs.desktopY=info.rcMonitor.top;
    prefs.shutterX=std::clamp(MulDiv(point.x-r.left,1000,r.right-r.left),0,1000);
    prefs.shutterY=std::clamp(MulDiv(point.y-r.top,1000,r.bottom-r.top),0,1000);
}
bool App::externalShutter() const {
    if(drag!=Drag::Shutter)return prefs.desktopShutter;
    return prefs.desktopShutter || outsidePreviewWindow();
}
Pt App::floatingCenter() const {
    if(prefs.desktopShutter && shutterWindow) {
        RECT r{};GetWindowRect(shutterWindow,&r);
        POINT pt{(r.left+r.right)/2,(r.top+r.bottom)/2};
        ScreenToClient(hwnd,&pt);
        return {pt.x/scale,pt.y/scale};
    }
    const float w=std::max(1.f,area.Width-80),h=std::max(1.f,area.Height-80);
    const float x=area.X+40,y=area.Y+40;
    if(drag==Drag::Shutter)
        return {std::clamp(shutterPoint.X-x,0.f,w)+x,std::clamp(shutterPoint.Y-y,0.f,h)+y};
    return {x+w*prefs.shutterX/1000,y+h*prefs.shutterY/1000};
}
bool App::dockingShutter() const {
    return std::hypot(shutterPoint.X-area.Width/2,shutterPoint.Y-area.GetBottom()-49)<54;
}
int App::hit(Pt p) {
    if(shutterWindow && IsWindowVisible(shutterWindow) && mode==Mode::Preview && source) {
        RECT r{};
        if(GetWindowRect(shutterWindow,&r) && PtInRect(&r,shutterScreen(p)))return FloatingShot;
    }
    for(auto& h:hits)if(h.box.Contains(p))return h.id;
    return None;
}
Pt App::world(Pt p) {
    // All ink, including its undo history, stays in original photo coordinates.
    if(mirrored)p.X=visible.X+visible.GetRight()-p.X;
    float x=(p.X-whole.X)/ratio,y=(p.Y-whole.Y)/ratio;
    return {std::clamp(x,float(crop.left),float(crop.right)),
            std::clamp(y,float(crop.top),float(crop.bottom))};
}
RECT App::cropPreview() {
    const auto a=world(anchor),b=world(cursor);
    return {LONG(std::floor(std::min(a.X,b.X))),LONG(std::floor(std::min(a.Y,b.Y))),
            LONG(std::ceil(std::max(a.X,b.X))),LONG(std::ceil(std::max(a.Y,b.Y)))};
}
void App::down(Pt p,float pressure,bool erase,bool hand) {
    if(palette.active()){if(!hand)paletteDown(p);return;}
    if(drag!=Drag::Idle)return;
    if(textInput.active()) {
        const int id=hit(p);
        if(id==TextAccept || id==TextCancel) {
            pressed=id;
            if(!pointer)SetCapture(hwnd);
            return;
        }
        if(textInput.panel.Contains(p)) {SetFocus(textInput.edit);return;}
        if(!(id==CustomColor || (id>=Color0 && id<Color0+7) || (id>=Size0 && id<Size0+3))) {
            endText(true);
            if(!id || textInput.active())return;
        }
    }
    if(!overlay && mode==Mode::Editor && !pendingExit)cursor=p;
    if(scrolling) {
        if(!hand && barBox.Contains(p)) {
            pressed=hit(p);
            if(pressed==None) {
                barOffset={p.X-barBox.X,p.Y-barBox.Y};
                drag=Drag::Toolbar;
            }
            if(!pointer)SetCapture(hwnd);
            refresh();
        }
        return;
    }
    if(pendingExit) {
        const int button=hit(p);
        if(hand || (button!=KeepEditing && button!=Discard && button!=Dismiss))return;
    }
    if(!hand && hit(p)>=QrCopy) {
        pressed=hit(p);
        showTip=false;
        if(!pointer)SetCapture(hwnd);
        return;
    }
    if(qrChoice>=0) {
        chooseCode(-1);
        if(!hit(p))return;
    }
    if(overlay && !pendingExit) {
        if(hand)return;
        cursor=p;
        if(picker.locked() && !barHidden && barBox.Contains(p)) {
            if(hit(p)==BarHandle) {
                barMoved=true;
                barOffset={p.X-barBox.X,p.Y-barBox.Y};
                drag=Drag::Toolbar;
                if(!pointer)SetCapture(hwnd);
                showTip=false;refresh();return;
            }
            if(!hit(p))return;
        } else {
            const POINT at=physical(p);
            if(!picker.locked() || picker.grip(at,scale)!=HTNOWHERE || !visible.Contains(p)) {
                if(!monitorBox.Contains(p))setMonitor(at);
                ink.deselect();
                picker.begin(at,scale);
                drag=Drag::Region;
                hits.clear();hover=0;showTip=false;
                syncRegion();
                if(!pointer)SetCapture(hwnd);
                refresh();return;
            }
        }
    }
    if(!hand && (pressed=hit(p))!=None) {
        if(!pointer)SetCapture(hwnd);
        showTip=false;
        if(pressed==Shot || pressed==FloatingShot) {
            anchor=p;
            const Pt center=pressed==Shot?Pt{area.Width/2,area.GetBottom()+49}:floatingCenter();
            shutterOffset={p.X-center.X,p.Y-center.Y};
        } else if(pressed==LensSlider) {
            pressed=None;
            drag=Drag::Lens;
            move(p);
        }
        refresh();
        return;
    }
    if(recording>=0)listen(-1);
    if(mode!=Mode::Editor || !source || !area.Contains(p))return;
    if(longImage && scrollTrack.Contains(p) && !hand) {
        drag=Drag::Scrollbar;
        if(horizontal)anchor.X=scrollThumb.Contains(p)?p.X-scrollThumb.X:scrollThumb.Width/2;
        else anchor.Y=scrollThumb.Contains(p)?p.Y-scrollThumb.Y:scrollThumb.Height/2;
        move(p);
    } else if(space || hand || handMode) {
        if(!zoomed)return;
        drag=Drag::Pan;anchor=p;panStart=pan;
    } else {
        if(!visible.Contains(p))return;
        if(tool==SelectTool && !erase) {
            if(!ink.pick(world(p),ratio)){refresh();return;}
            drag=Drag::Edit;
        } else if(tool==Crop && !erase) {
            drag=Drag::Crop;anchor=cursor=p;
        } else if(tool==TextTool && !erase) {
            beginText(p);
            return;
        } else {
            Tool brush=Tool::Pen;
            if(erase||tool==Eraser)brush=Tool::Eraser;
            else if(tool==ui::Line)brush=Tool::Line;
            else if(tool==ui::Rectangle)brush=Tool::Rect;
            else if(tool==ui::Ellipse)brush=Tool::Ellipse;
            Pt at=world(p);
            const float width=sizes[prefs.thickness];
            const float size=brush==Tool::Eraser?std::max(14.f,width*4)/std::min(1.f,ratio):width;
            ink.begin(brush,inkColor(prefs.color,prefs.customColor),size,at.X,at.Y,pressure);
            if(!ink.active())return;
            drag=Drag::Ink;
            holdPoint=p;
        }
    }
    note.clear();
    if(!pointer)SetCapture(hwnd);
    refresh();
}
void App::stopShapeTimer() {
    if(shapeDue && hwnd)KillTimer(hwnd,TIMER_SHAPE);
    shapeDue=0;
}
void App::move(Pt p,float pressure) {
    if(palette.active()){paletteMove(p);return;}
    if(pressed==Shot || pressed==FloatingShot) {
        if(drag==Drag::Shutter || std::hypot(p.X-anchor.X,p.Y-anchor.Y)>=10) {
            drag=Drag::Shutter;
            shutterPoint={p.X-shutterOffset.X,p.Y-shutterOffset.Y};
            refresh();
        }
        return;
    }
    const Pt previous=cursor;
    if(mode==Mode::Editor && !pendingExit && (overlay || drag==Drag::Idle))cursor=p;
    if(drag==Drag::Region) {
        const auto at=physical(p);
        if(!monitorBox.Contains(p))setMonitor(at);
        picker.move(at);syncRegion();
    } else if(drag==Drag::Toolbar) {
        if(scrolling) {
            auto box=barBox;
            box.X=std::clamp(p.X-barOffset.X,monitorBox.X,monitorBox.GetRight()-box.Width);
            box.Y=std::clamp(p.Y-barOffset.Y,monitorBox.Y,monitorBox.GetBottom()-box.Height);
            if(box.X!=barBox.X || box.Y!=barBox.Y)setScrollBar(box);
        } else {
            barBox.X=p.X-barOffset.X;
            barBox.Y=p.Y-barOffset.Y;
        }
    } else if(overlay && !pendingExit && !picker.locked() && drag==Drag::Idle) {
        const RECT before=picker.preview();
        const auto oldMonitor=monitorBox;
        auto at=physical(p);picker.hover(at);
        if(!monitorBox.Contains(p))setMonitor(at);
        const RECT after=picker.preview();
        if(EqualRect(&before,&after) && monitorBox.X==oldMonitor.X && monitorBox.Y==oldMonitor.Y) {
            if(previous.X!=p.X || previous.Y!=p.Y)refreshLoupe(previous);
            return;
        }
        syncRegion();
    } else if(drag==Drag::Lens) {
        if(lensTrack.Width>0)setLens(1+(cameraZoom::maxZoom-1)*(p.X-lensTrack.X)/lensTrack.Width);
        return;
    } else if(drag==Drag::Scrollbar) {
        const float range=horizontal?scrollTrack.Width-scrollThumb.Width:scrollTrack.Height-scrollThumb.Height;
        if(range<=0)return;
        const float offset=horizontal?p.X-scrollTrack.X-anchor.X:p.Y-scrollTrack.Y-anchor.Y;
        const float t=std::clamp(offset/range,0.f,1.f);
        if(horizontal)pan.X=(.5f-t)*(visible.Width-area.Width+40);
        else pan.Y=(.5f-t)*(visible.Height-area.Height+36);
    } else if(drag==Drag::Pan) {
        pan={panStart.X+p.X-anchor.X,panStart.Y+p.Y-anchor.Y};
        updateView();
    } else if(drag==Drag::Edit) {
        ink.transform(world(p),crop);
    } else if(drag==Drag::Ink) {
        Pt at=world(p);
        if(ink.freehand() && !ink.fitted() && std::hypot(p.X-holdPoint.X,p.Y-holdPoint.Y)>3.f) {
            holdPoint=p;
            shapeDue=GetTickCount64()+450;
            if(hwnd)SetTimer(hwnd,TIMER_SHAPE,450,nullptr);
        }
        ink.move(at.X,at.Y,pressure,held(VK_SHIFT));
    } else if(drag==Drag::Crop) {
        cursor={std::clamp(p.X,visible.X,visible.GetRight()),std::clamp(p.Y,visible.Y,visible.GetBottom())};
    } else {
        int current=hit(p);
        if(current==hover) {
            if(!overlay && !pendingExit && mode==Mode::Editor && tool==Crop && !handMode && !space &&
               (area.Contains(p) || area.Contains(previous)))refresh();
            return;
        }
        hover=current;showTip=false;
        KillTimer(hwnd,TIMER_TIP);
        if(current && !pendingExit && !scrolling)SetTimer(hwnd,TIMER_TIP,540,nullptr);
    }
    refresh();
}
void App::up(Pt p,float pressure) {
    if(palette.active()){paletteUp(p);return;}
    int id=pressed;
    if(id==Shot || id==FloatingShot) {
        move(p,pressure);
        if(drag==Drag::Shutter) {
            const bool dock=dockingShutter();
            if(source && (id==FloatingShot || (!dock && (area.Contains(shutterPoint) || outsidePreviewWindow())))) {
                prefs.desktopShutter=!dock && outsidePreviewWindow();
                const auto center=floatingCenter();
                const auto screen=shutterScreen(shutterPoint);
                prefs.desktopX=prefs.desktopShutter?screen.x:0;
                prefs.desktopY=prefs.desktopShutter?screen.y:0;
                prefs.shutterX=dock || prefs.desktopShutter?-1:int(std::round(1000*(center.X-area.X-40)/std::max(1.f,area.Width-80)));
                prefs.shutterY=dock || prefs.desktopShutter?-1:int(std::round(1000*(center.Y-area.Y-40)/std::max(1.f,area.Height-80)));
                if(prefs.desktopShutter)rememberDesktopPoint(screen);
                if(!files.save(prefs))notify(L"快门位置本次有效，无法写入 Data 文件夹",true);
            }
            drag=Drag::Idle;
            hits.clear();
            id=None;
        }
    }
    pressed=0;
    if(drag!=Drag::Idle)move(p,pressure);
    if(drag==Drag::Region) {
        const auto at=physical(p);
        if(picker.end(at)) {
            barHidden=barMoved=false;
            setMonitor(at);
            if(ink.canUndo())dirty=true;
        }
        syncRegion();
        hits.clear();barBox={};
    } else if(drag==Drag::Ink) {
        stopShapeTimer();
        ink.end();dirty=true;
    } else if(drag==Drag::Edit) {
        if(ink.finishEdit(true))dirty=true;
    } else if(drag==Drag::Crop) {
        const auto box=cropPreview();
        if(box.right-box.left>=2 && box.bottom-box.top>=2) {
            clearCodes();
            crop=box;fit();dirty=true;tool=ui::Pen;
        }
    }
    drag=Drag::Idle;
    if(GetCapture()==hwnd)ReleaseCapture();
    if(id && hit(p)==id) invoke(id);
    refresh();
}
void App::abortDrag() {
    stopShapeTimer();
    if(drag==Drag::Region && overlay){picker.cancel();syncRegion();}
    if(drag==Drag::Ink)ink.cancel();
    if(drag==Drag::Edit)ink.finishEdit(false);
    drag=Drag::Idle;pressed=0;pointer=0;fingers={};
    if(hwnd && GetCapture()==hwnd)ReleaseCapture();
    refresh();
}

void App::pen(UINT message,UINT id) {
    POINTER_PEN_INFO pi{};
    if(!GetPointerPenInfo(id,&pi)) {if(pointer==id)abortDrag();return;}
    auto point=[&](const POINTER_PEN_INFO& item) {
        POINT p=item.pointerInfo.ptPixelLocation;
        ScreenToClient(hwnd,&p);
        return Pt{p.x/scale,p.y/scale};
    };
    auto pressure=[](const POINTER_PEN_INFO& item) {
        return item.penMask & PEN_MASK_PRESSURE ? std::clamp(item.pressure/1024.f,.08f,1.f) : 1.f;
    };
    if(pi.pointerInfo.pointerFlags&POINTER_FLAG_CANCELED) {
        if(pointer==id)abortDrag();
        return;
    }
    if(message==WM_POINTERDOWN) {
        if(pointer||pressed||drag!=Drag::Idle)return;
        fingerDraw=false;
        pointer=id;
        down(point(pi),pressure(pi),(pi.penFlags&(PEN_FLAG_ERASER|PEN_FLAG_INVERTED))!=0);
    } else if(message==WM_POINTERUP && pointer==id) {
        pointer=0;
        up(point(pi),pressure(pi));
    } else if(message==WM_POINTERUPDATE && pointer==id) {
        POINTER_PEN_INFO history[64];
        UINT32 count=UINT32(std::size(history));
        if(drag==Drag::Ink && GetPointerPenInfoHistory(id,&count,history)) {
            for(UINT32 n=std::min(count,UINT32(std::size(history)));n>0;--n) {
                const auto& sample=history[n-1];
                if(sample.pointerInfo.pointerFlags&POINTER_FLAG_INCONTACT)
                    move(point(sample),pressure(sample));
            }
        } else move(point(pi),pressure(pi));
    } else if(message==WM_POINTERUPDATE && !pointer && drag==Drag::Idle) move(point(pi),pressure(pi));
}
void App::registerKey(int i) {
    if(bound[i]) UnregisterHotKey(hwnd,firstKeyId+i);
    const auto k=prefs.hotkey[i];
    bound[i]=(i==0 || cameraPresent) && RegisterHotKey(hwnd,firstKeyId+i,k.mods|MOD_NOREPEAT,k.key)!=FALSE;
}
void App::registerKeys() {
    for(int i=0;i<2;i++)registerKey(i);
    refresh();
}
void App::listen(int which) {
    recording=which;
    hint.clear();
    if(which<0) registerKeys();
    else {
        for(int i=0;i<2;++i) if(bound[i]) UnregisterHotKey(hwnd,firstKeyId+i);
        // Keep the last known availability for the inactive row while recording.
    }
    refresh();
}
void App::bind(UINT vk) {
    if(modifier(vk)) return;
    if(vk==VK_ESCAPE) {listen(-1);return;}
    Shortcut candidate{modsNow(),vk};
    if(!candidate.valid()) {
        hint=L"请加 Ctrl 或 Alt，或使用功能键（F12 除外）";
    } else if(candidate==prefs.hotkey[1-recording]) {
        hint=L"两组快捷键不能相同";
    } else if(!RegisterHotKey(hwnd,firstKeyId+2,candidate.mods|MOD_NOREPEAT,candidate.key)) {
        hint=L"该组合键已被占用，请换一组";
    } else {
        UnregisterHotKey(hwnd,firstKeyId+2);
        auto updated=prefs;
        updated.hotkey[recording]=candidate;
        prefs=updated;
        if(!files.save(updated)) notify(L"快捷键本次有效，无法写入 Data 文件夹",true);
        listen(-1);
    }
    refresh();
}

void App::updateBar(bool force) {
    if(mobileEditor)return;
    if(!bar.window())return;
    if(mode!=Mode::Home || prefs.edgeMode==EdgeMode::Off) {
        KillTimer(hwnd,TIMER_KEYS);
        bar.hide();
        return;
    }
    if(prefs.automaticBar()) {
        const bool tablet=keyboard::tablet();
        const auto state=prefs.edgeMode==EdgeMode::NoKeyboard?keyboard::detect(tablet):keyboard::State::Unknown;
        // Device notifications handle hotplug. A slow fallback also covers
        // receiver power changes and wake from sleep without a notification.
        SetTimer(hwnd,TIMER_KEYS,4000,nullptr);
        if(!force && keyboardState==state && tabletMode==tablet)return;
        keyboardState=state;tabletMode=tablet;
        if(IsWindowVisible(hwnd))refresh();
        if(state==keyboard::State::Present || (prefs.edgeMode==EdgeMode::Tablet && !tablet)) {
            bar.hide();return;
        }
    } else KillTimer(hwnd,TIMER_KEYS);
    bar.sync(prefs,cameraPresent);
}
void App::updateThemeIcon() {
    if(!module || !hwnd)return;
    const auto old=themeIcon;
    themeIcon=prefs.themeColor==ui::pine?nullptr:makeThemeIcon(prefs.themeColor,48);
    const auto next=themeIcon?themeIcon:icon;
    SendMessageW(hwnd,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(next));
    SendMessageW(hwnd,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(next));
    if(tray) {
        NOTIFYICONDATAW d{sizeof(d)};
        d.hWnd=hwnd;d.uID=1;d.uFlags=NIF_ICON;d.hIcon=next;
        Shell_NotifyIconW(NIM_MODIFY,&d);
    }
    if(old)DestroyIcon(old);
}
void App::changeTheme(ui::Color color) {
    if(mode!=Mode::Home || prefs.themeColor==color)return;
    prefs.themeColor=color;
    if(!files.save(prefs))notify(L"主题色本次有效，无法写入 Data 文件夹",true);
    updateThemeIcon();
    updateBar();
    refresh();
}
bool App::addTray() {
    NOTIFYICONDATAW d{sizeof(d)};
    d.hWnd=hwnd;d.uID=1;d.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
    d.hIcon=themeIcon?themeIcon:icon;d.uCallbackMessage=TRAY_EVENT;
    wcscpy_s(d.szTip,L"拾光 · LumiSnap    左键设置，右键菜单");
    tray=Shell_NotifyIconW(NIM_ADD,&d)!=FALSE;
    if(!tray) SetTimer(hwnd,TIMER_TRAY,4000,nullptr);
    else KillTimer(hwnd,TIMER_TRAY);
    refresh();
    return tray;
}
void App::discovery(bool background) {
    // Only paired installations opt into the companion process. No BLE DLLs here.
    if(background && GetFileAttributesW((files.directory+L"\\Data\\Discovery.bin").c_str())==INVALID_FILE_ATTRIBUTES)return;
    auto path=files.directory+L"\\LumiDiscovery.exe";
    if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES){
        if(!background)notify(L"请将无线组件与拾光解压到同一文件夹",true);
        return;
    }
    auto cmd=L"\""+path+L"\" "+(background?L"--auto ":L"--open ")+std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if(CreateProcessW(path.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,files.directory.c_str(),&si,&pi)){
        CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
    } else if(!background)notify(L"无法启动无线设备发现",true);
}
void App::menu() {
    auto m=CreatePopupMenu();
    if(!m)return;
    auto add=[&](UINT id,const wstring& text){AppendMenuW(m,MF_STRING,id,text.c_str());};
    if(mode==Mode::Home) {
        add(Screen,L"截取屏幕\t"+prefs.hotkey[0].display());
        if(cameraPresent)add(ui::Camera,L"打开相机\t"+prefs.hotkey[1].display());
        AppendMenuW(m,MF_SEPARATOR,0,nullptr);
    }
    add(101,mode==Mode::Home?L"设置":L"回到当前窗口");
    if(GetFileAttributesW((files.directory+L"\\LumiDiscovery.exe").c_str())!=INVALID_FILE_ATTRIBUTES)
        add(102,L"无线摄像头 · 设备发现");
    add(Folder,L"打开图片文件夹");
    AppendMenuW(m,MF_SEPARATOR,0,nullptr);
    add(Power,L"退出拾光");
    POINT pt{};GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    int id=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,pt.x,pt.y,0,hwnd,nullptr);
    DestroyMenu(m);
    PostMessageW(hwnd,WM_NULL,0,0);
    if(id==101)activate();
    else if(id==102)discovery(false);
    else if(id)invoke(id);
}
void App::activate() {
    if(!IsWindowVisible(hwnd)) place(Mode::Home);
    else if(IsIconic(hwnd)) ShowWindow(hwnd,SW_RESTORE);
    SetForegroundWindow(hwnd);BringWindowToTop(hwnd);SetFocus(hwnd);
    refresh();
}
void App::syncTopmost() {
    if(mode==Mode::Home || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        topmost.stop();
        if(mode==Mode::Home && (GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_TOPMOST))
            SetWindowPos(hwnd,HWND_NOTOPMOST,0,0,0,0,
                SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_NOMOVE|SWP_NOSIZE);
        return;
    }
    topmost.start(hwnd);
    topmost.maintain();
}
void App::place(Mode next,bool reflow) {
    POINT p{};GetCursorPos(&p);
    HMONITOR monitor=reflow?MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST):
        MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};GetMonitorInfoW(monitor,&info);
    RECT a=info.rcWork;
    UINT dx=96,dy=96;
    GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dx,&dy);
    dpi=dx/96.f;
    const int aw=a.right-a.left,ah=a.bottom-a.top;
    int width=0,height=0;
    if(next==Mode::Home) {
        startup=files.state();
        dpi=std::min({dpi,(aw-8.f)/homeW,(ah-8.f)/homeH});
        width=int(std::round(homeW*dpi));height=int(std::round(homeH*dpi));
    } else {
        const bool portrait=ah>aw;
        width=std::min(int((portrait?760:1120)*dpi),int(.96f*aw));
        height=std::min(int((portrait?1120:760)*dpi),int(.94f*ah));
    }
    mode=next;
    if(mode==Mode::Home){syncTopmost();updateBar();}
    hover=pressed=0;note.clear();showTip=false;hits.clear();
    maximized=reflow && maximized && next!=Mode::Home;
    int left=a.left+(aw-width)/2,top=a.top+(ah-height)/2;
    if(maximized) {
        beforeMax={left,top,left+width,top+height};
        left=a.left;top=a.top;width=aw;height=ah;
    }
    if(reflow) {
        SetWindowPos(hwnd,nullptr,left,top,width,height,SWP_NOACTIVATE|SWP_NOZORDER);
        refresh();
        return;
    }
    if(IsIconic(hwnd))ShowWindow(hwnd,SW_RESTORE);
    SetWindowPos(hwnd,mode==Mode::Home?HWND_TOP:HWND_TOPMOST,left,top,width,height,SWP_SHOWWINDOW);
    ShowWindow(hwnd,SW_SHOW);
    if(mode!=Mode::Home)syncTopmost();
    SetForegroundWindow(hwnd);SetFocus(hwnd);
    refresh();UpdateWindow(hwnd);
}
void App::expand() {
    if(mode==Mode::Home||drag!=Drag::Idle)return;
    RECT target=beforeMax;
    if(!maximized) {
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&info);
        target=info.rcWork;
        GetWindowRect(hwnd,&beforeMax);
    }
    maximized=!maximized;
    SetWindowPos(hwnd,nullptr,target.left,target.top,target.right-target.left,target.bottom-target.top,
        SWP_NOZORDER|SWP_NOACTIVATE);
    refresh();
}
void App::release() {
    closeShutter();
    if(palette.active())closePalette(false);
    endText(false);
    clearCodes();
    topmost.stop();
    pendingExit=None;
    abortDrag();
    endOverlay();
    source.reset();
    camera.stop();
    ink.reset(0,0);
    hits.clear();
    std::vector<uint32_t>().swap(buffer);
    space=handMode=fingerDraw=false;hover=pressed=0;pointer=0;
    frameReady=wheelZoom=infrared=false;
    displayAngle=manualAngle=0;
    KillTimer(hwnd,TIMER_ZOOM);
    lens=1;lensWheel=0;lensTrack={};
    photo=mirrored=dirty=longImage=openAtTop=horizontal=false;
    thumbnail={};
    note.clear();hint.clear();showTip=false;
    KillTimer(hwnd,TIMER_NOTE);KillTimer(hwnd,TIMER_TIP);
}
void App::setPrompt(int action) {
    // Only modal controls may receive input until the decision is made.
    abortDrag();
    pendingExit=action;
    dialogFocus=KeepEditing;
    keyboardFocus=space=showTip=false;
    hover=None;
    hits.clear();
    note.clear();
    KillTimer(hwnd,TIMER_TIP);
    KillTimer(hwnd,TIMER_NOTE);
    if(action && IsWindowVisible(hwnd))activate();
    refresh();
}
void App::hide() {
    if(mobileEditor){DestroyWindow(hwnd);return;}
    if(recording>=0)listen(-1);
    release();
    mode=Mode::Home;
    if(tray) {ShowWindow(hwnd,SW_HIDE);syncTopmost();updateBar();SetTimer(hwnd,TIMER_MEMORY,5000,nullptr);}
    else place(Mode::Home);
}

void App::launch(bool webcam) {
    if(webcam && !cameraPresent)return;
    if(mode!=Mode::Home) {
        activate();
        notify(mode==Mode::Editor?L"按 Esc 结束本次编辑后，可再次使用热键":L"点击快门或按空格拍照");
        return;
    }
    if(recording>=0) listen(-1);
    KillTimer(hwnd,TIMER_KEYS);
    bar.hide();
    if(IsWindowVisible(hwnd)) ShowWindow(hwnd,SW_HIDE);
    release();
    if(webcam) {
        place(Mode::Preview);
        live();
    } else capture();
}
// An external portrait monitor does not rotate a tablet's built-in cameras.
static unsigned panelRotation(unsigned previous) {
    UINT32 paths=0,modes=0;
    for(int attempt=0;attempt<3;++attempt) {
        if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&paths,&modes)!=ERROR_SUCCESS)break;
        std::vector<DISPLAYCONFIG_PATH_INFO> links(paths);
        std::vector<DISPLAYCONFIG_MODE_INFO> data(modes);
        const LONG result=QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&paths,links.data(),&modes,data.data(),nullptr);
        if(result==ERROR_INSUFFICIENT_BUFFER)continue;
        if(result!=ERROR_SUCCESS)break;
        for(UINT32 i=0;i<paths;++i) {
            auto& target=links[i].targetInfo;
            const auto type=target.outputTechnology;
            if(type!=DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL &&
               type!=DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED &&
               type!=DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED &&
               type!=DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS)continue;
            if(target.rotation>=DISPLAYCONFIG_ROTATION_IDENTITY && target.rotation<=DISPLAYCONFIG_ROTATION_ROTATE270)
                return (unsigned(target.rotation)-1)*90;
        }
        break;
    }
    return previous;
}
void App::orientPreview() {
    displayAngle=panelRotation(displayAngle);
    if(!camera.orient(displayAngle,manualAngle))return;
    clearCodes();
    source.reset();
    frameReady=true;
    hits.clear();
    refresh();
}
void App::live() {
    closeShutter();
    clearCodes();
    abortDrag();
    frameReady=false;
    lensWheel=0;
    source.reset();ink.reset(0,0);thumbnail={};
    space=false;
    mode=Mode::Preview;dirty=false;photo=mirrored=false;hover=pressed=0;
    hits.clear();note.clear();
    camera.start(hwnd,CAMERA_FRAME,infrared?irDevice:device,infrared);
    orientPreview();
    refresh();
}
void App::setLens(float value) {
    if(mode!=Mode::Preview || !source)return;
    lensWheel=0;
    const float next=std::round(std::clamp(value,1.f,cameraZoom::maxZoom)*10)/10;
    if(next!=lens) {
        lens=next;
        clearCodes();
        scanCodes();
    }
    showTip=false;
    refresh();
}
void App::edit(const std::shared_ptr<const Frame>& frame,bool fromCamera) {
    closeShutter();
    clearCodes();
    frameReady=false;
    source=frame;
    camera.stop();
    photo=fromCamera;mirrored=false;dirty=photo||longImage;thumbnail={};
    ink.reset(source->width,source->height);
    tool=ui::Pen;fit();crop={0,0,source->width,source->height};editBounds=crop;
    hover=pressed=0;showTip=false;hits.clear();note.clear();
    if(mode==Mode::Preview) {mode=Mode::Editor;refresh();}
    else place(Mode::Editor);
}
Frame App::flatten() {
    Frame out;
    out.width=crop.right-crop.left;
    out.height=crop.bottom-crop.top;
    out.pixels.resize(size_t(out.width)*out.height);
    for(int y=0;y<out.height;++y)
        std::memcpy(out.pixels.data()+size_t(y)*out.width,
            source->pixels.data()+size_t(crop.top+y)*source->width+crop.left,out.width*4ULL);
    paintInk(out);
    if(mirrored) {
        for(int y=0;y<out.height;++y) {
            auto row=out.pixels.data()+size_t(y)*out.width;
            std::reverse(row,row+out.width);
        }
    }
    return out;
}
void App::paintInk(Frame& out) {
    if(ink.canUndo()) {
        Gdiplus::Bitmap bmp(out.width,out.height,out.width*4,PixelFormat32bppPARGB,
            reinterpret_cast<BYTE*>(out.pixels.data()));
        Gdiplus::Graphics g(&bmp);
        g.SetPageUnit(Gdiplus::UnitPixel);
        g.SetClip(Gdiplus::Rect(0,0,crop.right-crop.left,crop.bottom-crop.top));
        ink.paint(g,{-float(crop.left),-float(crop.top),float(source->width),float(source->height)});
    }
}
void App::output(bool clipboard) {
    if(!source || mode!=Mode::Editor || drag!=Drag::Idle || scrolling)return;
    if(overlay && !picker.locked())return;
    SetCursor(LoadCursorW(nullptr,IDC_WAIT));
    try {
        wstring error,filename;
        Frame out;
        const Frame* image=source.get();
        if(mirrored || ink.canUndo() || crop.left || crop.top || crop.right!=source->width || crop.bottom!=source->height) {
            out=flatten();image=&out;
        }
        const bool ok=clipboard ? copyImage(hwnd,*image,error)
            : savePng(*image,files.captures,photo?L"Photo":longImage?L"Long":L"Screen",filename,error);
        if(ok) {
            dirty=false;
            if(clipboard && overlay) hide();
            else notify(clipboard?L"已复制到剪贴板":L"已保存到 Captures  ·  "+filename);
        } else notify(error,true);
    } catch(const std::bad_alloc&) {notify(L"内存不足，无法导出图片",true);}
    SetCursor(LoadCursorW(nullptr,IDC_ARROW));
}
void App::invoke(int id) {
    if(id>=QrCopy) {codeAction(id);return;}
    if(qrChoice>=0)chooseCode(-1);
    if(palette.active() && (id==Close || id==Power)) {
        closePalette(false);
        if(id==Close)return;
    }
    if(id==CustomColor) {
        if(mode==Mode::Editor && drag==Drag::Idle && !pendingExit && !scrolling && !palette.active())openPalette();
        return;
    }
    if(id==TextAccept || id==TextCancel) {endText(id==TextAccept);return;}
    const bool style=(id>=Color0 && id<Color0+7) || (id>=Size0 && id<Size0+3);
    if(textInput.active() && !style) {
        endText(true);
        if(textInput.active())return;
    }
    if(scrolling) {
        if(id==ScrollDone && scroll.count())stopScroll(true);
        else if(id==ScrollCancel || id==Close)stopScroll(false);
        else if(id==Power){stopScroll(scroll.count()>0);invoke(Power);}
        return;
    }
    if(!cameraPresent && (id==Hot1 || id==Retake || id==ui::Camera))return;
    if(pendingExit) {
        if(id==KeepEditing || id==Dismiss || id==Close) {setPrompt(None);return;}
        if(id!=Discard)return;
        id=pendingExit;
        setPrompt(None);
    } else if(mode==Mode::Editor && (id==Close || id==Retake || id==Power)) {
        if(drag!=Drag::Idle) {abortDrag();return;}
        if(dirty) {setPrompt(id);return;}
    }
    if(recording>=0 && id!=Hot0 && id!=Hot1)listen(-1);
    if(id>=Theme0 && id<ThemePick) {
        if(!palette.active())changeTheme(themePresets[id-Theme0]);
        return;
    }
    switch(id) {
    case ThemePick:if(mode==Mode::Home)openPalette();return;
    case LongShot:startScroll();return;
    case WideShot:startScroll(true);return;
    case ScanQr:
        if(mode==Mode::Editor && source && drag==Drag::Idle && (!overlay || picker.locked())) {
            if(scanning || !codes.empty())clearCodes();
            else scanCodes();
            hover=None;showTip=false;refresh();
        }
        return;
    case Magnify:magnifySelection();return;
    case Close:hide();return;
    case Screen:case ui::Camera:launch(id==ui::Camera);return;
    case Hot0:case Hot1:listen(recording==id-Hot0?-1:id-Hot0);break;
    case BarAlways:case BarAuto:case BarTablet:case BarOff:
        prefs.edgeMode=EdgeMode(id-BarAlways);
        if(!files.save(prefs))notify(L"悬浮条设置本次有效，无法写入 Data 文件夹",true);
        updateBar();
        if(module && id!=BarOff && !bar.window())notify(L"悬浮条启动失败，可从托盘使用快捷操作",true);
        break;
    case Start:{
        // Follow what the switch displayed, even if the link changed meanwhile.
        const bool enable=startup!=Autostart::On;
        const bool relocated=startup==Autostart::Relocated;
        bool ok=files.setStartup(enable);
        startup=files.state();
        if(!ok)notify(startup==Autostart::Other?L"未识别的同名快捷方式，已保留原文件":L"无法更新启动快捷方式",true);
        else if(relocated && startup==Autostart::On)notify(L"自启动已切换到当前目录");
        else notify(startup==Autostart::On?L"登录后将自动驻留托盘":L"已关闭开机自启");
        break;}
    case BindPhone:if(mode==Mode::Home)discovery(false);return;
    case Folder:
        if(!files.openFolder(hwnd)) {activate();notify(L"无法打开图片文件夹",true);}break;
    case Power:DestroyWindow(hwnd);return;
    case Expand:expand();break;
    case Minimize:ShowWindow(hwnd,SW_MINIMIZE);break;
    case FloatingShot:case Shot:
        if(mode==Mode::Preview && drag==Drag::Idle && !pointer && !pressed) {
            // A newer valid IR exposure may be queued behind the last paint.
            const auto frame=infrared?camera.latest():source;
            if(!frame)break;
            auto shot=cameraZoom::capture(frame,lens);
            if(shot)edit(shot,true);
            else notify(L"无法处理当前画面，请重试或调回 1 倍",true);
        }
        break;
    case RotateCamera:
        if(mode==Mode::Preview && drag==Drag::Idle && source) {
            manualAngle=(manualAngle+90)%360;
            orientPreview();
        }
        break;
    case LensReset:setLens(1);break;
    case LensMinus:case LensPlus:setLens(lens+(id==LensPlus?.1f:-.1f));break;
    case Retry:live();break;
    case ColorMode:case InfraredMode:
        if(mode!=Mode::Preview || infrared==(id==InfraredMode))return;
        if(id==InfraredMode && !camera.hasInfrared())return;
        infrared=id==InfraredMode;
        manualAngle=0;
        lens=1;live();break;
    case Switch:{
        unsigned& index=infrared?irDevice:device;
        index=(index+1)%std::max(1u,camera.count());
        manualAngle=0;
        lens=1;live();break;}
    case Retake:live();break;
    case Mirror:
        if(!photo || mode!=Mode::Editor || drag!=Drag::Idle || !source)return;
        mirrored=!mirrored;
        pan.X=-pan.X;
        dirty=true;
        note.clear();showTip=false;
        break;
    case Copy:case Save:output(id==Copy);break;
    case Hand:
        if(mode==Mode::Editor && !overlay && zoomed && drag==Drag::Idle) {
            ink.deselect();handMode=!handMode;
            fingerDraw=false;
        }
        break;
    case SelectTool:case TextTool:
        if(mode==Mode::Editor) {
            clearCodes();
            if(id!=SelectTool)ink.deselect();
            handMode=false;tool=id;
        }
        break;
    case Crop:if(overlay){restartSelection();break;}[[fallthrough]];
    case ui::Pen:case ui::Line:case ui::Rectangle:case ui::Ellipse:case Eraser:ink.deselect();handMode=false;tool=id;break;
    case Reset:clearCodes();crop=editBounds;fit();dirty=true;break;
    case Undo:if(ink.canUndo()){ink.undo();dirty=true;}break;
    case Redo:if(ink.canRedo()){ink.redo();dirty=true;}break;
    case Clear:if(ink.canUndo()){ink.clear();dirty=true;}break;
    case Fit:fit();updateView();break;
    case Minus:case Plus:zoom(factor*(id==Plus?1.25f:.8f),{area.Width/2,area.Y+area.Height/2});break;
    default:
        if(id>=Color0 && id<Color0+7) {
            handMode=false;
            prefs.color=id-Color0;
            if(tool==Eraser||tool==Crop)tool=ui::Pen;
        } else if(id>=Size0 && id<Size0+3){handMode=false;prefs.thickness=id-Size0;}
        else return;
        if(!files.save(prefs))notify(L"设置本次有效，无法写入 Data 文件夹",true);
        if(textInput.active())SetFocus(textInput.edit);
        break;
    }
    refresh();
}

