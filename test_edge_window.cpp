// Isolated EdgeBar smoke test. No App, global shortcuts, shell integration,
// desktop capture or camera. Button requests go to a message-only window.
#include "edge.h"
#include <cstdio>
#include <stdexcept>

namespace {
void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

POINT center(RECT r) {
    return {r.left+(r.right-r.left)/2,r.top+(r.bottom-r.top)/2};
}

// Only compare the two windows created by this fixture. Other topmost windows
// (including shell UI) can legitimately sit ahead of both.
bool above(HWND upper, HWND lower) {
    HWND current=lower;
    for (int i=0;i<4096 && current;++i) {
        current=GetWindow(current,GW_HWNDPREV);
        if (current==upper) return true;
    }
    return false;
}

struct Messages {
    HWND bar{};
    int actions=0, moves=0;
    WPARAM last=0;
    bool hiddenOnDelivery=true;
};

LRESULT CALLBACK recipient(HWND h,UINT m,WPARAM w,LPARAM l) {
    if (m==WM_NCCREATE) {
        auto create=reinterpret_cast<const CREATESTRUCTW*>(l);
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto log=reinterpret_cast<Messages*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (log && m==EDGE_ACTION) {
        log->hiddenOnDelivery=log->hiddenOnDelivery && !IsWindowVisible(log->bar);
        log->last=w;
        ++log->actions;
        return 0;
    }
    if (log && m==EDGE_MOVED) {
        ++log->moves;
        return 0;
    }
    return DefWindowProcW(h,m,w,l);
}

struct Fixture {
    Messages log;
    HWND sink{}, cover{}, active{}, focus{};
    EdgeBar edge;
    Preferences prefs{};
    RECT work{};

    ~Fixture() {
        if (cover) DestroyWindow(cover);
        if (edge.window()) edge.destroy();
        if (sink) DestroyWindow(sink);
    }

    // Process just the notifications under test, never real keyboard or mouse input.
    void drain() {
        MSG msg{};
        while (PeekMessageW(&msg,sink,EDGE_ACTION,EDGE_MOVED,PM_REMOVE))
            DispatchMessageW(&msg);
    }

    void nonactivating() const {
        // The user may switch between unrelated apps during the timed checks.
        auto front=GetForegroundWindow();
        require(front!=log.bar && (!cover || front!=cover) && GetActiveWindow()==active &&
                GetFocus()==focus, "test window took foreground, activation or focus");
    }

    RECT rect() const {
        RECT r{};
        require(IsWindowVisible(log.bar) && GetWindowRect(log.bar,&r) && !IsRectEmpty(&r),
                "bar not visible");
        return r;
    }

    // Locate the center of each interactive area in physical screen coordinates.
    // A sampled hit is also retained for a non-rectangular control.
    POINT find(int id) const {
        const auto r=rect();
        RECT span{r.right,r.bottom,r.left,r.top};
        POINT sample{};
        for (LONG y=r.top; y<r.bottom; y+=3)
            for (LONG x=r.left; x<r.right; x+=3)
                if (edge.hit({x,y})==id) {
                    span.left=std::min(span.left,x); span.top=std::min(span.top,y);
                    span.right=std::max(span.right,x+1); span.bottom=std::max(span.bottom,y+1);
                    sample={x,y};
                }
        require(!IsRectEmpty(&span),"expected interactive area missing");
        auto pt=center(span);
        return edge.hit(pt)==id ? pt : sample;
    }

    void mouse(UINT m,POINT screen) const {
        POINT local=screen;
        require(!!ScreenToClient(log.bar,&local),"client point conversion");
        require(local.x>=-32768 && local.x<=32767 && local.y>=-32768 && local.y<=32767,
                "mouse coordinates out of range");
        SendMessageW(log.bar,m,m==WM_LBUTTONUP ? 0 : MK_LBUTTON,MAKELPARAM(local.x,local.y));
        nonactivating();
    }

    void click(POINT p) const {
        const auto result=SendMessageW(log.bar,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(log.bar),
                                       MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN));
        require(result==MA_NOACTIVATE || ((GetWindowLongPtrW(log.bar,GWL_EXSTYLE)&WS_EX_NOACTIVATE)
                && result!=MA_NOACTIVATEANDEAT && result!=MA_ACTIVATEANDEAT),"mouse activation policy");
        mouse(WM_LBUTTONDOWN,p);
        mouse(WM_LBUTTONUP,p);
        require(GetCapture()!=log.bar,"capture retained after click");
    }

    void pump() const {
        MSG msg{};
        for (int i=0;i<64;++i) {
            if (!PeekMessageW(&msg,log.bar,WM_TIMER,WM_TIMER,PM_REMOVE) &&
                !PeekMessageW(&msg,log.bar,WM_APP,0xBFFF,PM_REMOVE)) break;
            DispatchMessageW(&msg);
        }
        nonactivating();
    }

    void checkHidden() const {
        // A timer message already posted to the queue may survive KillTimer.
        require(!IsWindowVisible(log.bar),"bar not hidden");
        require(!!PostMessageW(log.bar,WM_TIMER,1,0) &&
                !!PostMessageW(log.bar,WM_TIMER,2,0),"post stale watchdog and event timer");
        pump();
        require(!IsWindowVisible(log.bar),"stale watchdog exposed a disabled bar");
    }

    void recovered(const RECT& before,bool compareOrder) const {
        const auto deadline=GetTickCount64()+1700;
        for (;;) {
            pump();
            if (IsWindowVisible(log.bar) && !IsIconic(log.bar) &&
                (GetWindowLongPtrW(log.bar,GWL_EXSTYLE)&WS_EX_TOPMOST) &&
                (!compareOrder || above(log.bar,cover))) break;
            require(GetTickCount64()<deadline,"bar failed to regain visibility and topmost Z order");
            Sleep(10);
        }
        const auto after=rect();
        require(EqualRect(&before,&after),"recovery changed position or size");
    }

    void challenge(RECT area,bool overlaps=true) const {
        const RECT before=rect();
        RECT intersection{};
        require(!!IntersectRect(&intersection,&before,&area)==overlaps,"bad blocker geometry");
        constexpr UINT policy=SWP_NOACTIVATE|SWP_NOOWNERZORDER;
        require(!!SetWindowPos(cover,HWND_NOTOPMOST,0,0,0,0,policy|SWP_NOMOVE|SWP_NOSIZE),
                "reset blocker");
        require(!!SetWindowPos(cover,HWND_TOPMOST,area.left,area.top,area.right-area.left,
                               area.bottom-area.top,policy|SWP_SHOWWINDOW),"show blocker");
        require(IsWindowVisible(cover) && above(cover,log.bar),"blocker did not move above bar");
        if (overlaps) {
            recovered(before,true);
        } else {
            // The watch interval is 600 ms. A blind re-raise every tick
            // would reorder the unrelated popup during this wait.
            const auto until=GetTickCount64()+800;
            do {
                pump();
                const auto now=rect();
                require(EqualRect(&now,&before),"idle geometry drift");
                require(above(cover,log.bar),"idle Z order drift");
                Sleep(10);
            } while (GetTickCount64()<until);
        }
        ShowWindow(cover,SW_HIDE);
    }

    void zOrder(HINSTANCE instance,RECT monitor) {
        // Real Z order, zero opacity, click-through, no activation. The
        // full-monitor case never covers or activates the user's desktop.
        constexpr DWORD styles=WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_TRANSPARENT;
        cover=CreateWindowExW(styles,L"STATIC",L"",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
        require(cover && SetLayeredWindowAttributes(cover,0,0,LWA_ALPHA),"transparent test popup");
        const auto initial=rect();
        require((GetWindowLongPtrW(log.bar,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0,"initial topmost bit missing");
        challenge(initial);
        challenge(monitor);
        require(!!SetWindowPos(log.bar,HWND_NOTOPMOST,0,0,0,0,
                SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE|SWP_NOOWNERZORDER),"demote test bar");
        recovered(initial,false);
        ShowWindow(log.bar,SW_HIDE);
        recovered(initial,false);
        ShowWindow(log.bar,SW_SHOWMINNOACTIVE);
        recovered(initial,false);
        puts("PASS: overlapping and full-monitor Z order, demotion, hide and minimize");
    }

    void action(int expected) {
        edge.sync(prefs);
        const auto compact=rect();
        const int before=log.actions;
        click(find(ui::BarHandle));
        const auto expanded=rect();
        require(expanded.right-expanded.left>compact.right-compact.left,"click did not expand");
        auto shot=find(ui::Screen), camera=find(ui::Camera);
        require(shot.x<camera.x,"buttons swapped sides");
        drain();
        require(log.actions==before,"expansion triggered an action");
        click(expected==ui::Screen ? shot : camera);
        checkHidden();
        require(log.actions==before,"action was delivered synchronously");
        drain();
        require(log.actions==before+1 && log.last==WPARAM(expected) && log.hiddenOnDelivery,
                "wrong action, duplicate dispatch or bar visible on delivery");
        printf("side=%s, action=%s, hidden before dispatch\n",
            prefs.edgeLeft ? "left" : "right",expected==ui::Screen ? "screen" : "camera");
    }

    void drag(POINT to) {
        auto from=find(ui::BarHandle);
        const int moved=log.moves, actions=log.actions;
        mouse(WM_LBUTTONDOWN,from);
        for (int i=1;i<=5;++i)
            mouse(WM_MOUSEMOVE,{from.x+(to.x-from.x)*i/5,from.y+(to.y-from.y)*i/5});
        mouse(WM_LBUTTONUP,to);
        require(GetCapture()!=log.bar,"capture retained after drag");
        drain();
        require(log.moves>moved && log.actions==actions,"missing move notification or accidental action");
        edge.savePosition(prefs); // Copy to this fixture's in-memory Preferences only.
    }

    void run() {
        WNDCLASSW wc{};
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpszClassName=L"LumiSnap.Test.EdgeRecipient";
        wc.lpfnWndProc=recipient;
        require(RegisterClassW(&wc)!=0,"recipient class registration");
        sink=CreateWindowExW(0,wc.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,wc.hInstance,&log);
        require(sink!=nullptr,"message-only recipient");
        active=GetActiveWindow(); focus=GetFocus();
        require(edge.init(wc.hInstance,sink),"edge initialization");
        log.bar=edge.window();
        require(IsWindow(log.bar) && !IsWindowVisible(log.bar),"expected hidden initial window");
        edge.sync(prefs);
        nonactivating();
        auto right=rect();
        MONITORINFO info{sizeof(info)};
        require(!!GetMonitorInfoW(MonitorFromWindow(log.bar,MONITOR_DEFAULTTONEAREST),&info),"monitor");
        work=info.rcWork;
        const auto middle=center(work);
        require(center(right).x>middle.x && std::abs(center(right).y-middle.y)<=(right.bottom-right.top)/2,
                "default placement is not at the right middle");
        zOrder(wc.hInstance,info.rcMonitor);
        prefs.edgeMode=EdgeMode::Off; edge.sync(prefs);
        checkHidden();
        prefs.edgeMode=EdgeMode::Always; edge.sync(prefs);
        rect();
        edge.hide();
        checkHidden();
        nonactivating();
        puts("PASS: initial state, toggle, hide, no activation");
        action(ui::Screen);
        action(ui::Camera);

        edge.sync(prefs);
        auto first=rect();
        click(find(ui::BarHandle));
        require(rect().left<first.left,"did not open for timeout test");
        // Cover only the buttons, without touching the original narrow grip.
        auto buttons=rect();
        buttons.right=first.left;
        // Exercise the panel immediately. A real task switch during a long
        // wait would legitimately collapse it before the Z-order assertion.
        require(!!PostMessageW(log.bar,WM_TIMER,1,0),"queue panel watchdog");
        challenge(buttons);
        require(find(ui::Screen).x<find(ui::Camera).x,"buttons lost after Z order recovery");
        puts("PASS: expanded action panel regained topmost Z order");
        auto deadline=GetTickCount64()+6300;
        while(GetTickCount64()<deadline && rect().left<first.left) {
            pump();
            Sleep(15);
        }
        auto timed=rect();
        require(EqualRect(&first,&timed),"idle timeout did not collapse");
        puts("PASS: idle collapse after 5 seconds");
        drag(middle);
        auto floating=rect();
        const LONG tolerance=std::max(6L,(floating.right-floating.left)/2);
        require(prefs.edgeFloating && std::abs(center(floating).x-middle.x)<=tolerance &&
                std::abs(center(floating).y-middle.y)<=tolerance,"free positioning failed");
        challenge(floating);
        // Run the disjoint case away from the edges, where desktop widgets
        // can legitimately cover the grip and trigger another recovery.
        challenge({work.left+5,work.top+5,work.left+18,work.top+18},false);
        puts("PASS: detached grip regained topmost Z order and stayed stable while idle");
        edge.hide(); edge.sync(prefs);
        auto restored=center(rect());
        require(std::abs(restored.x-center(floating).x)<=tolerance &&
                std::abs(restored.y-center(floating).y)<=tolerance,"floating placement lost on resync");
        click(find(ui::BarHandle));
        require(find(ui::Screen).x<find(ui::Camera).x,"floating button order");
        drag({work.left+2,work.top+(work.bottom-work.top)*2/3});
        auto left=rect();
        require(prefs.edgeLeft && !prefs.edgeFloating && std::abs(left.left-work.left)<=tolerance,
                "left edge snap failed");
        printf("PASS: floating center=(%ld,%ld), snapped left=%ld, moves=%d\n",
               restored.x,restored.y,left.left,log.moves);
        action(ui::Screen);
        action(ui::Camera);
        edge.sync(prefs);
        rect();
        edge.destroy();
        drain();
        require(!IsWindow(log.bar) && !edge.window() && log.actions==4,"shutdown or action count");
        nonactivating();
        puts("PASS: shutdown, no change to foreground or focus");
    }
};
}

int main() {
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) &&
        !AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        return 2;
    Gdiplus::GdiplusStartupInput options;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token,&options,nullptr)!=Gdiplus::Ok) return 2;
    int status=0;
    try { Fixture test; test.run(); }
    catch (const std::exception& e) { fprintf(stderr,"FAIL: %s\n",e.what()); status=1; }
    Gdiplus::GdiplusShutdown(token);
    return status;
}
