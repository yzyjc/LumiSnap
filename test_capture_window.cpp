// Real window stack, simulated frames. No live camera, capture, hotkeys,
// notifications, device selection, persisted settings or external input.
#include "app.h"
#include <cstdio>
#include <stdexcept>

namespace {
void require(bool ok,const char* reason) {
    if(!ok)throw std::runtime_error(reason);
}

bool above(HWND upper,HWND lower) {
    for(int i=0;i<4096 && lower;++i) {
        lower=GetWindow(lower,GW_HWNDPREV);
        if(lower==upper)return true;
    }
    return false;
}

struct Fixture {
    App app;
    HWND subject{},cover{};
    HWND active=GetActiveWindow(),focus=GetFocus();
    static constexpr int width=900,height=480;
    static constexpr UINT passive=SWP_NOACTIVATE|SWP_NOOWNERZORDER;

    ~Fixture() {
        if(cover)DestroyWindow(cover);
        app.tray=false; // No real icon was registered.
        if(subject)DestroyWindow(subject);
    }
    void create() {
        WNDCLASSW type{};
        type.hInstance=app.module=GetModuleHandleW(nullptr);
        type.lpfnWndProc=App::proc;
        type.lpszClassName=L"LumiSnap.Test.MainZOrder";
        require(RegisterClassW(&type)!=0,"register class");
        constexpr DWORD style=WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_LAYERED|WS_EX_TRANSPARENT;
        subject=CreateWindowExW(style,type.lpszClassName,L"",WS_POPUP|WS_SYSMENU|WS_MINIMIZEBOX,
            32,32,width,height,nullptr,nullptr,type.hInstance,&app);
        cover=CreateWindowExW(style,L"STATIC",L"",WS_POPUP|SS_NOTIFY,32,32,64,64,
            nullptr,nullptr,type.hInstance,nullptr);
        require(subject && cover && app.hwnd==subject,"create windows");
        require(SetLayeredWindowAttributes(subject,0,0,LWA_ALPHA) &&
                SetLayeredWindowAttributes(cover,0,0,LWA_ALPHA),"make windows transparent");
        // Route hide() to the idle path. Never call App::run, launch, live,
        // place or activate, which would register shell UI or take focus.
        app.tray=true;
        app.prefs.edgeMode=EdgeMode::Off;
    }
    void checkFocus() const {
        auto front=GetForegroundWindow();
        require(front!=subject && front!=cover && GetActiveWindow()==active &&
                GetFocus()==focus,"a fixture window took focus");
    }
    void pump() const {
        MSG m{};
        for(unsigned i=0;i<64;i++) {
            if(!PeekMessageW(&m,subject,WM_TIMER,WM_TIMER,PM_REMOVE) &&
               !PeekMessageW(&m,subject,WM_APP,0xbfff,PM_REMOVE))break;
            DispatchMessageW(&m);
        }
        checkFocus();
    }
    bool top() const {
        return (GetWindowLongPtrW(subject,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0;
    }
    void visible() const {
        require(IsWindowVisible(subject) && !IsIconic(subject),"subject hidden or minimized");
        checkFocus();
    }
    void show() {
        ShowWindow(subject,SW_SHOWNOACTIVATE);
        app.syncTopmost();
        visible();
        require(top(),"active surface did not start topmost");
    }
    void challenge(const char* label) {
        RECT r{};
        require(GetWindowRect(subject,&r) && !IsRectEmpty(&r),"subject rectangle");
        require(SetWindowPos(cover,HWND_NOTOPMOST,0,0,0,0,passive|SWP_NOMOVE|SWP_NOSIZE) &&
                SetWindowPos(cover,HWND_TOPMOST,r.left+16,r.top+16,64,64,passive|SWP_SHOWWINDOW),
                "show competing topmost popup");
        require(above(cover,subject),"test popup did not precede the subject");
        SendMessageW(subject,WM_ACTIVATE,WA_INACTIVE,reinterpret_cast<LPARAM>(cover));
        SendMessageW(subject,WM_KILLFOCUS,reinterpret_cast<WPARAM>(cover),0);
        visible();
        const auto start=GetTickCount64();
        do {
            pump();
            visible();
            if(top() && above(subject,cover))break;
            require(GetTickCount64()-start<1800,"subject failed to recover actual Z order");
            Sleep(10);
        } while(true);
        RECT after{};
        require(GetWindowRect(subject,&after) && EqualRect(&after,&r),"Z recovery changed geometry");
        ShowWindow(cover,SW_HIDE);
        std::printf("PASS %s: unoccluded after %llu ms, no focus or geometry change\n",
                    label,GetTickCount64()-start);
    }
    void idle() const {
        require(app.mode==Mode::Home && !app.source && !app.overlay,"Home state not restored");
        // Simulate both pending event and fallback checks after hide().
        SendMessageW(subject,WM_TIMER,1,0);
        SendMessageW(subject,WM_TIMER,2,0);
        pump();
        require(!IsWindowVisible(subject) && !top(),"idle window remained topmost or became visible");
    }
    void scrollInput() {
        // Real Win32 hit tests on near-invisible test surfaces. Do not send
        // input or read screen pixels. The lower window simulates a document.
        const auto style=GetWindowLongPtrW(subject,GWL_EXSTYLE);
        const auto lower=GetWindowLongPtrW(cover,GWL_EXSTYLE);
        SetWindowLongPtrW(subject,GWL_EXSTYLE,style&~WS_EX_TRANSPARENT);
        SetWindowLongPtrW(cover,GWL_EXSTYLE,lower&~WS_EX_TRANSPARENT);
        SetLayeredWindowAttributes(cover,0,1,LWA_ALPHA);
        SetLayeredWindowAttributes(subject,0,1,LWA_ALPHA);
        SetWindowPos(cover,HWND_TOPMOST,32,32,width,height,passive|SWP_SHOWWINDOW);
        SetWindowPos(subject,HWND_TOPMOST,32,32,width,height,passive);
        auto at=[](int x,int y){return WindowFromPoint({32+x,32+y});};
        app.scrolling=true;
        app.scale=1;
        app.aperture={100,120,800,350};
        app.previewBox={550,390,210,70};
        app.buffer.assign(width*height,0x01000000);
        require(app.setScrollBar({200,20,500,64}),"toolbar region");
        app.presentScrollLayers(width,height);
        for(auto layer:app.scrollLayers)require(layer && IsWindow(layer),"missing scroll decoration");
        require(at(550,55)==subject,"control is not clickable");
        if(at(300,200)!=cover)printf("hit %p expected %p control %p\n",at(300,200),cover,subject);
        require(at(300,200)==cover,"inside selection was blocked");
        require(at(300,365)==cover && at(825,250)==cover,"outside scrollbars were blocked");
        require(at(300,351)==cover && at(630,414)==cover,"outline or preview blocked input");
        app.down({220,50});app.move({160,50});app.up({160,50});
        require(at(160,50)==subject && at(680,50)==cover,"drag did not move control hit area");
        require(!app.setScrollBar({300,170,500,64}),"controls could enter capture");
        app.detachScroll();
        require(at(300,365)==subject && !app.scrollLayers[4],"selection mask not restored");
        ShowWindow(cover,SW_HIDE);
        SetLayeredWindowAttributes(cover,0,0,LWA_ALPHA);
        SetLayeredWindowAttributes(subject,0,0,LWA_ALPHA);
        SetWindowLongPtrW(subject,GWL_EXSTYLE,style);
        SetWindowLongPtrW(cover,GWL_EXSTYLE,lower);
        checkFocus();
        puts("PASS scroll input: inside, outside, scrollbar, border, preview, draggable controls and cleanup");
    }
    void run() {
        create();
        auto frame=std::make_shared<Frame>(Frame{width,height,std::vector<uint32_t>(width*height,0xff1c8462)});
        app.mode=Mode::Preview;
        app.source=frame;
        show();
        challenge("preview");
        app.prefs.desktopShutter=true;
        app.prefs.desktopX=1100;app.prefs.desktopY=650;
        app.syncShutter();
        HWND button=app.shutterWindow;
        require(button && IsWindowVisible(button) && GetWindow(button,GW_OWNER)==subject,"floating shutter missing");
        RECT rect{};
        GetWindowRect(button,&rect);
        require((GetWindowLongPtrW(button,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0,"floating shutter behind");
        auto center=app.floatingCenter();
        require(app.hit(center)==ui::FloatingShot,"desktop shutter hit");
        app.touch(WM_POINTERDOWN,7,center);
        app.touch(WM_POINTERUPDATE,7,{200,200});
        app.syncShutter();
        require(app.drag==Drag::Shutter && app.shutterWindow==button,"drag capture");
        app.touch(WM_POINTERUP,7,{200,200},true);
        app.syncShutter();
        RECT restored{};GetWindowRect(button,&restored);
        require(EqualRect(&rect,&restored),"drag cancellation");
        app.touch(WM_POINTERDOWN,8,center);
        app.touch(WM_POINTERUP,8,center);
        require(!app.shutterWindow && !IsWindow(button),"shutter remained after shot");
        app.prefs.desktopShutter=false;
        puts("PASS desktop shutter: popup, drag, cancel, tap and cleanup");
        require(app.mode==Mode::Editor && app.photo && app.dirty,"synthetic shutter");
        challenge("photo editor");
        ShowWindow(subject,SW_SHOWMINNOACTIVE);
        const auto until=GetTickCount64()+850;
        do {
            pump();
            require(IsIconic(subject) && app.mode==Mode::Editor && app.source,
                    "explicitly minimized editor was restored or lost the frame");
            Sleep(10);
        } while(GetTickCount64()<until);
        ShowWindow(subject,SW_SHOWNOACTIVATE);
        visible();
        challenge("restored editor");
        // Enter the modal state without the normal foreground request from setPrompt().
        app.pendingExit=ui::Close;
        challenge("unsaved changes prompt");
        require(app.pendingExit==ui::Close,"deactivation dismissed the prompt");
        app.invoke(ui::Discard);
        idle();

        // Populate the picker with a synthetic desktop, with no screen reads or
        // enumeration of real window geometry by RegionPicker.
        const RECT desktop{32,32,32+width,32+height};
        app.source=frame;
        app.mode=Mode::Editor;
        app.overlay=true;
        SetWindowLongPtrW(subject,GWL_STYLE,WS_POPUP);
        app.desktop=desktop;
        app.picker.init(desktop,{}, {desktop});
        app.picker.hover({200,100});
        app.monitorBox={0,0,float(width),float(height)};
        app.muted.assign(width*height,0xff606060);
        app.ink.reset(width,height);
        app.syncRegion();
        show();
        challenge("screen selection");
        app.picker.selectAll();
        app.syncRegion();
        challenge("in-place screenshot editor");
        require(app.overlay && app.picker.locked(),"selection lost on focus change");
        // Opening a QR link yields the desktop while preserving the overlay.
        // Exercise the window lifecycle without ever launching a browser.
        const auto selection=app.crop;
        ShowWindow(subject,SW_SHOWMINNOACTIVE);
        pump();
        require(IsIconic(subject) && app.overlay && app.source==frame && app.picker.locked(),
                "minimizing discarded screenshot");
        ShowWindow(subject,SW_SHOWNOACTIVATE);
        visible();
        require(EqualRect(&selection,&app.crop),"restoring changed selection");
        challenge("restored screenshot after QR action");
        scrollInput();
        app.invoke(ui::Close);
        idle();
        ShowWindow(subject,SW_SHOWNOACTIVATE);
        app.syncTopmost();
        visible();
        require(!top(),"Home inherited topmost status");

        app.mode=Mode::Preview;
        app.source=frame;
        show();
        ShowWindow(subject,SW_SHOWMINNOACTIVE);
        idle();
        puts("PASS explicit minimization, Home reset, cleanup and stale timers");
    }
};
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE)))return 2;
    Gdiplus::GdiplusStartupInput options;
    ULONG_PTR token{};
    int status=2;
    if(Gdiplus::GdiplusStartup(&token,&options,nullptr)==Gdiplus::Ok) {
        try {Fixture fixture;fixture.run();status=0;}
        catch(const std::exception& e) {std::fprintf(stderr,"FAIL %s\n",e.what());status=1;}
        Gdiplus::GdiplusShutdown(token);
    }
    CoUninitialize();
    return status;
}
