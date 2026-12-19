#pragma once
#include "portable.h"
#include "ui.h"

constexpr UINT EDGE_ACTION=WM_APP+15, EDGE_MOVED=WM_APP+16;

// Geometry shared by the layered window, its hit tests and the UI tests.
namespace dock {
constexpr int height=96, panel=164;
struct Position {
    bool left=false, floating=false;
    int x=500, y=500;
};
RECT bounds(RECT work,float scale,Position pos,bool expanded,bool camera=true);
Position drop(RECT work,float scale,POINT center);
void draw(ui::Canvas& canvas,Position pos,bool expanded,int pressed,bool camera=true);
}

// The floating bar and the capture window alternate on the same UI thread.
// Only the active one listens for changes to the desktop's stacking order.
class TopmostWatch {
public:
    void start(HWND window);
    void stop();
    void scheduleCheck();
    bool onTimer(UINT_PTR id);
    void maintain();

private:
    HWND target{};
    HWINEVENTHOOK foregroundHook{},showHook{},orderHook{};
    bool checkPending=false;
    static void CALLBACK changed(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD);
};

class EdgeBar {
public:
    bool init(HINSTANCE module,HWND recipient);
    void sync(const Preferences& prefs,bool camera=true);
    void hide();
    void destroy();
    void savePosition(Preferences& prefs) const;
    HWND window() const {return hwnd;}
    bool busy() const {return expanded || dragging || pressed || pointer;}
    int hit(POINT screen) const;

private:
    HWND hwnd{},owner{},openedOver{};
    RECT bounds{};
    POINT monitor{},press{},offset{};
    float scale=1.f;
    dock::Position position;
    ui::Theme theme;
    bool expanded=false,dragging=false,enabled=false;
    bool cameraPresent=true;
    int pressed=0,hover=0;
    UINT pointer=0;
    ULONGLONG lastUse=0;
    std::vector<ui::Hit> hits;
    TopmostWatch topmost;

    static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l);
    LRESULT handle(UINT m,WPARAM w,LPARAM l);
    void keepOnTop();
    void update(bool repaint);
    void present(RECT area,float dpi,dock::Position pos,bool repaint);
    void retract();
    void resetInput();
    void down(POINT pt,UINT id);
    void move(POINT pt);
    void up(POINT pt);
};
