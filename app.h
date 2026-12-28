#pragma once
#include "ui.h"
#include "camera.h"
#include "qr_scan.h"
#include "text_input.h"
#include "color_picker.h"
#include "ink.h"
#include "imaging.h"
#include "portable.h"
#include "region.h"
#include "scroll.h"
#include "edge.h"
#include "keyboard.h"
#include <shellapi.h>

enum class Mode { Home, Preview, Editor };
enum class Drag { Idle, Ink, Edit, Crop, Pan, Region, Toolbar, Scrollbar, Lens, Pinch, Shutter };
constexpr int firstKeyId=0x362;
constexpr UINT TRAY_EVENT = WM_APP+10, CAMERA_FRAME = WM_APP+11, SHOW_APP = WM_APP+12, EXIT_APP=WM_APP+13;
constexpr UINT SCROLL_PROGRESS=WM_APP+14, QR_READY=WM_APP+17;
constexpr UINT_PTR TIMER_NOTE=11, TIMER_TIP=12, TIMER_TRAY=13, TIMER_KEYS=14, TIMER_ZOOM=15;
constexpr UINT_PTR TIMER_MEMORY=16;
constexpr UINT_PTR TIMER_CAMERAS=18;
constexpr UINT_PTR TIMER_SHAPE=19;
constexpr UINT CAMERA_DEVICES=WM_APP+18;
constexpr UINT_PTR TIMER_PREVIEW=17;
constexpr wchar_t windowClass[] = L"LumiSnap.Desktop.15A567";
constexpr wchar_t title[] = L"拾光 · LumiSnap";
constexpr int homeW=496, homeH=716;

struct App {
    HWND hwnd{};
    HINSTANCE module{};
    HICON icon{};
    HICON themeIcon{};
    void updateThemeIcon();
    void changeTheme(ui::Color color);
    bool tray=false, maximized=false;
    ULONGLONG nextTrim=0;
    void checkMemory();
    UINT taskbarCreated{};
    RECT beforeMax{};
    Portable files;
    Preferences prefs;
    EdgeBar bar;
    TopmostWatch topmost;
    void syncTopmost();
    keyboard::State keyboardState=keyboard::State::Unknown;
    bool tabletMode=false;
    void updateBar(bool force=true);
    Autostart startup{};
    bool bound[2]{};
    bool mobileEditor=false;
    HANDLE mobileReady=nullptr;
    bool cameraPresent=true;
    WPARAM cameraQuery=0;
    void registerKey(int i);
    int recording=-1;
    std::wstring hint;
    Mode mode=Mode::Home;
    std::wstring note;
    bool warning=false, showTip=false;
    std::vector<ui::Hit> hits;
    float dpi=1, scale=1;
    int hover=0, pressed=0;
    int pendingExit=ui::None, dialogFocus=ui::KeepEditing;
    bool keyboardFocus=false, dialogClicked=false;
    bool tracking=false;
    UINT pointer=0;
    std::vector<uint32_t> buffer;

    Camera camera;
    bool frameReady=false, infrared=false;
    unsigned device=0, irDevice=0;
    float lens=1;
    float lensWheel=0;
    ui::Box lensTrack{};
    ui::Pt shutterOffset{}, shutterPoint{};
    ui::Pt floatingCenter() const;
    bool dockingShutter() const;
    HWND shutterWindow{};
    bool externalShutter() const;
    bool outsidePreviewWindow() const;
    POINT shutterScreen(ui::Pt p) const;
    void rememberDesktopPoint(POINT point);
    void syncShutter();
    void closeShutter();
    static LRESULT CALLBACK shutterProc(HWND,UINT,WPARAM,LPARAM);
    void setLens(float value);
    std::shared_ptr<const Frame> source;
    Frame thumbnail;
    Ink ink;
    ui::Pt holdPoint{};
    ULONGLONG shapeDue=0;
    void stopShapeTimer();
    TextInput textInput;
    void beginText(ui::Pt p);
    void endText(bool commit);
    void drawTextInput(ui::Canvas& c);
    ColorPicker palette;
    void openPalette();
    void closePalette(bool commit);
    void drawPalette(ui::Canvas& c);
    void paletteDown(ui::Pt p);
    void paletteMove(ui::Pt p);
    void paletteUp(ui::Pt p);
    void paletteKey(UINT vk);
    void paletteChanged(HWND edit);
    qr::Scanner scanner;
    std::vector<qr::Code> codes;
    RECT scanRegion{};
    bool scanning=false;
    int qrChoice=-1;
    std::wstring qrUrl;
#ifdef LUMI_TEST
    std::wstring lastQrCopy,lastQrOpen;
#endif
    void chooseCode(int index);
    void codeAction(int id);
    void clearCodes();
    void scanCodes();
    void receiveCodes();
    void drawCodes(ui::Canvas& c,ui::Box image,ui::Box viewport);
    void copyCode(size_t index);
    int tool=ui::Pen;
    bool photo=false, mirrored=false, dirty=false;
    bool space=false, zoomed=false, handMode=false, fingerDraw=false, wheelZoom=false;
    Drag drag=Drag::Idle;
    ui::Pt anchor{}, pan{}, panStart{}, cursor{};
    float factor=1, ratio=1;
    ui::Box area{}, whole{}, visible{};
    RECT crop{},editBounds{};
    struct Contacts {
        UINT first=0,second=0;
        bool onCanvas=false;
        ui::Pt a{},b{},center{},startPan{};
        float startZoom=1,distance=0;
    } fingers;
    bool touch(UINT message,UINT id,ui::Pt point,bool canceled=false);
    // The desktop overlay works in physical pixels. Only the controls scale with DPI.
    bool overlay=false, barHidden=false, barMoved=false;
    RegionPicker picker;
    RECT desktop{};
    ui::Box monitorBox{}, barBox{};
    ui::Pt barOffset{};
    std::vector<uint32_t> muted;
    void beginOverlay(const std::shared_ptr<const Frame>& image,RECT bounds,POINT mouse);
    void endOverlay();
    void setMonitor(POINT point);
    void syncRegion();
    void overlayToolbar(ui::Canvas& c);
    void drawOverlay(ui::Canvas& c);
    void overlayPixels(uint32_t* dest,int w,int h,const RECT* damage=nullptr);
    struct Loupe {
        RECT panel{},image{};
        int cell=0;
    };
    Loupe loupeAt(ui::Pt at) const;
    void drawLoupe(ui::Canvas& c);
    void refreshLoupe(ui::Pt previous);
    RECT cropPreview();
    void restartSelection();
    void magnifySelection();
    void capture();
    LPCWSTR overlayCursor(ui::Pt p);
    POINT physical(ui::Pt p) const;

    ScrollSession scroll;
    bool scrolling=false, longImage=false, openAtTop=false, horizontal=false;
    RECT aperture{};
    ui::Box previewBox{};
    HWND scrollLayers[5]{};
    bool setScrollBar(ui::Box box);
    void presentScrollLayers(int width,int height);
    void showScrollPreview();
    void clearScrollLayers();
    ui::Box scrollTrack{},scrollThumb{};
    void startScroll(bool across=false);
    void stopScroll(bool finish);
    void detachScroll();
    void drawScroll(ui::Canvas& c,const ScrollSession::Progress& status);
    bool positionScroll();
    void paintInk(Frame& frame);

    int run(HINSTANCE h, bool background);
    LRESULT handle(UINT message,WPARAM w,LPARAM l);
    static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l);
    void refresh();
    void paint();
    void render(ui::Canvas& c);
    void home(ui::Canvas& c);
    void preview(ui::Canvas& c);
    void editor(ui::Canvas& c);
    void status(ui::Canvas& c);
    void zoom(float value,ui::Pt center);
    void zoomFrom(float value,float startZoom,ui::Pt startPan,ui::Pt from,ui::Pt to);
    void fit();
    void setView(float w,float h);
    void updateView();
    void place(Mode next,bool reflow=false);
    unsigned displayAngle=0,manualAngle=0;
    void orientPreview();
    void expand();
    void activate();
    void hide();
    void release();
    void setPrompt(int action);
    void drawPrompt(ui::Canvas& c);
    void notify(std::wstring message,bool warn=false);
    void registerKeys();
    void listen(int which);
    void key(UINT vk);
    void bind(UINT vk);
    bool addTray();
    void menu();
    void discovery(bool background);
    void invoke(int id);
    void launch(bool webcam);
    void live();
    void edit(const std::shared_ptr<const Frame>& frame,bool fromCamera);
    Frame flatten();
    void output(bool clipboard);

    int hit(ui::Pt p);
    ui::Pt world(ui::Pt p);
    void down(ui::Pt p,float pressure=1,bool erase=false,bool hand=false);
    void move(ui::Pt p,float pressure=1);
    void up(ui::Pt p,float pressure=1);
    void abortDrag();
    void pen(UINT msg,UINT id);
};

