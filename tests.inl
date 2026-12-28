// Console-only tests. Use a separate output folder and message-only HWND.
// No tray, real camera, desktop capture, Startup entry or clipboard changes.
#include "camera_zoom.h"
#include <cstdio>
#include <chrono>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <shlobj.h>
#include <wrl/client.h>
#define CHECK(condition) do {if(!(condition)) throw std::runtime_error(#condition);} while(0)
static void testStartup(const wstring& dir) {
    auto install=[&](const wchar_t* subdir) {
        Portable copy;
        copy.directory=dir+L"\\"+subdir;
        CHECK(CreateDirectoryW(copy.directory.c_str(),nullptr));
        copy.exe=copy.directory+L"\\LumiSnap.exe";
        copy.startupLink=dir+L"\\LumiSnap.lnk";
        return copy;
    };
    auto previous=install(L"old");
    auto current=install(L"new");
    CHECK(previous.state()==Autostart::Off);
    CHECK(previous.setStartup(true) && previous.state()==Autostart::On);
    CHECK(current.state()==Autostart::Relocated);
    CHECK(!current.setStartup(false) && previous.state()==Autostart::On);
    CHECK(current.setStartup(true) && current.state()==Autostart::On);
    CHECK(previous.state()==Autostart::Relocated);
    CHECK(!previous.setStartup(false) && current.state()==Autostart::On);
    CHECK(current.setStartup(false) && current.state()==Autostart::Off);

    // Change one identifying field at a time. Neither action may alter these links.
    auto checkForeign=[&](const wstring& target,const wchar_t* args,const wchar_t* description) {
        using Microsoft::WRL::ComPtr;
        const auto path=current.startupLink.c_str();
        {
            ComPtr<IShellLinkW> link;
            ComPtr<IPersistFile> file;
            CHECK(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
            CHECK(SUCCEEDED(link->SetPath(target.c_str())));
            CHECK(SUCCEEDED(link->SetArguments(args)));
            CHECK(SUCCEEDED(link->SetDescription(description)));
            CHECK(SUCCEEDED(link->SetWorkingDirectory(previous.directory.c_str())));
            CHECK(SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save(path,TRUE)));
        }
        auto readLink=[&]() {
            std::ifstream input(path,std::ios::binary);
            CHECK(input.good());
            return std::string(std::istreambuf_iterator<char>(input),{});
        };
        const auto original=readLink();
        CHECK(!original.empty() && current.state()==Autostart::Other);
        CHECK(!current.setStartup(true) && !current.setStartup(false));
        CHECK(readLink()==original);
        CHECK(DeleteFileW(path));
    };
    checkForeign(previous.exe,L"--tray",L"Custom link");
    checkForeign(previous.exe,L"--other",L"拾光 LumiSnap");
    checkForeign(previous.directory+L"\\Other.exe",L"--tray",L"拾光 LumiSnap");
    puts("Startup shortcut / ownership transfer and foreign link preservation: PASS");
}
static Frame renderTest(App& app,int w,int h,float scale) {
    app.scale=scale;
    Frame out{w,h,std::vector<uint32_t>(size_t(w)*h)};
    if(app.overlay)app.overlayPixels(out.pixels.data(),w,h);
    Gdiplus::Bitmap map(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(out.pixels.data()));
    Gdiplus::Graphics graphics(&map);
    ui::Canvas canvas(graphics,app.hits,app.hover,w,h,scale);
    app.render(canvas);
    return out;
}
#include "test_selection_zoom.inl"
#include "test_loupe.inl"
#include "test_text.inl"
#include "test_qr_ui.inl"
#include "test_color_picker.inl"
#include "test_theme.inl"
static void testOverlay(App& app) {
    constexpr int w=1440,h=900;
    constexpr float scale=1.25f;
    const auto pt=[](int x,int y){return Pt{x/1.25f,y/1.25f};};
    auto desk=std::make_shared<Frame>(Frame{w,h,std::vector<uint32_t>(w*h)});
    {
        Gdiplus::Bitmap map(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(desk->pixels.data()));
        Gdiplus::Graphics g(&map);
        std::vector<ui::Hit> hits;
        ui::Canvas c(g,hits,0,w,h,1);
        g.Clear(0xff699494);
        for(int i=0;i<12;i++)c.dot(608,850,1400.f-i*107,0x0b062a30);
        c.box({166,123,1108,654},24,ui::white);
        c.icon(ui::Glyph::Logo,239,183,42,0);
        c.text(L"拾光   /   屏幕色彩测试",{279,154,550,56},24,ui::dark,true);
        c.text(L"sRGB",{1080,154,139,56},22,ui::dim,true,2,true);
        constexpr uint32_t colors[]={0xff18494c,0xff208875,0xff49c5ab,0xfff5cd6c,0xfff68558,0xffc14d42};
        for(int i=0;i<6;i++){
            float x=228.f+166*i;
            c.box({x,254,154,234},13,colors[i]);
            wchar_t label[12];swprintf_s(label,L"#%06X",colors[i]&0xffffffu);
            c.text(label,{x,500,154,40},19,ui::dark,true,1,true);
        }
        for(unsigned i=0;i<16;i++)c.box({228.f+62*i,588,57,93},6,0xff000000+i*0x111111,ui::edge);
    }
    app.scale=app.dpi=scale;
    RECT bounds{0,0,w,h};
    app.beginOverlay(desk,bounds,{720,350});
    CHECK(std::all_of(app.muted.begin(),app.muted.end(),[](uint32_t p) {
        return p==(0xff000000u | (p&255)*0x010101u);
    }));
    app.picker.init(bounds,{{166,123,1274,777}},{bounds});
    app.move(pt(720,350));app.syncRegion();
    auto screen=[&](){app.monitorBox={0,0,w/scale,h/scale};return renderTest(app,w,h,scale);};
    auto save=[&](const Frame& f,const wchar_t* prefix){
        wstring name,error;CHECK(savePng(f,app.files.captures,prefix,name,error));
    };
    auto hover=screen();
    CHECK(!app.picker.locked() && app.crop.left==166 && hover.pixels[320*w+300]!=desk->pixels[320*w+300]);
    // 16 grayscale swatches from black to white should stay neutral and ordered.
    CHECK(hover.pixels[620*w+250]==0xff000000u && hover.pixels[620*w+1180]==0xff8c8c8cu);
    for(int i=1;i<16;++i) {
        const int at=620*w+250+i*62;
        CHECK(hover.pixels[at]>hover.pixels[at-62] && hover.pixels[at]<desk->pixels[at]);
    }
    save(hover,L"Window");
    app.down(pt(720,350));app.up(pt(720,350));
    CHECK(app.picker.locked() && app.flatten().width==1108);
    app.handle(WM_RBUTTONUP,0,0);CHECK(!app.picker.locked());
    app.down(pt(206,232));CHECK(!app.picker.revealed());
    app.move(pt(713,480));save(screen(),L"Loupe");
    app.move(pt(1234,560));
    auto preview=screen();
    for(int i=0;i<6;++i) {
        const int at=320*w+300+i*166;
        CHECK(preview.pixels[at]==desk->pixels[at] && preview.pixels[at]!=hover.pixels[at]);
    }
    CHECK(preview.pixels[620*w+300]==hover.pixels[620*w+300]);
    app.up(pt(1234,560));screen();
    CHECK(app.picker.locked() && app.crop.left==206 && app.crop.bottom==560);
    app.down(pt(1234,560));app.move(pt(1360,702));app.key(VK_ESCAPE);
    CHECK(app.crop.right==1234 && app.crop.bottom==560);
    screen();
    app.key('B');
    app.down(pt(790,468));app.move(pt(875,474));app.move(pt(965,468));
    CHECK(app.shapeDue && !app.ink.fitted());
    app.handle(WM_TIMER,TIMER_SHAPE,0);
    CHECK(!app.ink.fitted());
    app.shapeDue=1;app.handle(WM_TIMER,TIMER_SHAPE,0);
    CHECK(app.ink.fitted() && !app.shapeDue);
    app.up(pt(966,469));
    auto fitted=app.flatten();
    app.invoke(ui::Undo);
    CHECK(app.flatten().pixels!=fitted.pixels);
    app.invoke(ui::Redo);
    CHECK(app.flatten().pixels==fitted.pixels);
    app.invoke(ui::Undo);app.invoke(ui::Undo);
    app.key('D');CHECK(app.tool==ui::Line);
    app.down(pt(780,490));app.up(pt(960,490));
    CHECK(app.flatten().pixels[(490-232)*1028+850-206]==ui::inks[0]);
    app.invoke(ui::Undo);
    app.invoke(ui::Ellipse);
    app.down(pt(558,490));app.move(pt(721,548));app.up(pt(721,548));
    app.key('R');app.down(pt(239,274));app.up(pt(370,464));
    auto edited=screen();
    save(edited,L"Overlay");
    auto result=app.flatten();
    CHECK(result.width==1028 && result.height==328);
    CHECK(result.pixels.front()==desk->pixels[232*w+206]);
    CHECK(result.pixels[(322-232)*result.width+239-206]==ui::inks[0]);
    CHECK(edited.pixels[322*w+239]==ui::inks[0]);
    CHECK(app.hit({app.barBox.GetRight()-54,app.barBox.Y+26})==ui::Copy);
    CHECK(app.hit({app.barBox.X+117,app.barBox.Y+26})==ui::Line);
    CHECK(app.hit({app.barBox.X+770,app.barBox.Y+26})==ui::LongShot);
    CHECK(app.hit({app.barBox.X+854,app.barBox.Y+26})==ui::WideShot);
    CHECK(app.hit({app.barBox.X+43,app.barBox.Y+26})==ui::SelectTool);
    app.key('V');
    app.down(pt(288,330));app.up(pt(288,330));
    CHECK(app.ink.selected() && app.flatten().pixels==result.pixels);
    save(screen(),L"SelectOverlay");
    app.down(pt(288,330));app.move(pt(350,355));app.up(pt(350,355));
    CHECK(app.flatten().pixels[(347-232)*1028+301-206]==ui::inks[0]);
    app.key(VK_DELETE);CHECK(!app.ink.selected());
    app.invoke(ui::Undo);app.invoke(ui::Undo);
    CHECK(app.flatten().pixels==result.pixels);
    app.key('R');
    CHECK(app.positionScroll() && EqualRect(&app.aperture,&app.crop));
    app.scrolling=true;
    auto live=screen();
    CHECK(live.pixels[620*w+1180]==desk->pixels[620*w+1180]);
    CHECK(live.pixels[800*w+40]==desk->pixels[800*w+40]);
    CHECK(app.hit({app.barBox.X+361,app.barBox.Y+30})==ui::ScrollCancel);
    CHECK(!app.hit({app.barBox.X+443,app.barBox.Y+30}));
    CHECK(app.barBox.Y>app.visible.GetBottom());
    {
        app.overlayPixels(live.pixels.data(),w,h);
        Gdiplus::Bitmap map(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(live.pixels.data()));
        Gdiplus::Graphics g(&map);
        ui::Canvas c(g,app.hits,0,w,h,scale);
        Frame stitched{1028,1240,std::vector<uint32_t>(1028*1240)};
        for(int y=0;y<stitched.height;++y)
            std::copy_n(desk->pixels.begin()+(232+y%328)*w+206,1028,stitched.pixels.begin()+y*1028);
        auto thumb=ScrollSession::thumbnail(stitched);
        CHECK(thumb && thumb->width<=336 && thumb->height<=1152 &&
              thumb->pixels.front()==stitched.pixels.front());
        app.drawScroll(c,{8,1240,L"",thumb});
        CHECK(!app.previewBox.IsEmptyArea() && !app.previewBox.IntersectsWith(app.visible) &&
              !app.previewBox.IntersectsWith(app.barBox) && app.monitorBox.Contains(app.previewBox));
        CHECK(app.hit({app.barBox.X+443,app.barBox.Y+30})==ui::ScrollDone);
    }
    // In the desktop build Windows composites the test document through the aperture.
    for(int y=app.aperture.top;y<app.aperture.bottom;++y)
        std::copy_n(desk->pixels.begin()+y*w+app.aperture.left,app.aperture.right-app.aperture.left,
                    live.pixels.begin()+y*w+app.aperture.left);
    save(live,L"Scroll");
    app.horizontal=true;
    CHECK(app.positionScroll() && EqualRect(&app.aperture,&app.crop));
    CHECK(app.barBox.GetBottom()<app.visible.Y);
    {
        Frame rows{328,2550,std::vector<uint32_t>(328*2550)};
        for(int x=0;x<2550;++x)for(int y=0;y<328;++y)
            rows.pixels[x*328+y]=desk->pixels[(232+y)*w+206+x%1028];
        auto thumb=ScrollSession::thumbnail(rows,true);
        CHECK(thumb && thumb->width>thumb->height && thumb->width<=1152);
        app.overlayPixels(live.pixels.data(),w,h);
        Gdiplus::Bitmap map(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(live.pixels.data()));
        Gdiplus::Graphics g(&map);
        ui::Canvas c(g,app.hits,0,w,h,scale);
        app.drawScroll(c,{5,2550,L"",thumb});
        CHECK(!app.previewBox.IsEmptyArea() && !app.previewBox.IntersectsWith(app.visible) &&
              !app.previewBox.IntersectsWith(app.barBox));
    }
    for(int y=app.aperture.top;y<app.aperture.bottom;++y)
        std::copy_n(desk->pixels.begin()+y*w+app.aperture.left,1028,live.pixels.begin()+y*w+app.aperture.left);
    save(live,L"WideScroll");
    app.horizontal=false;
    auto geometry=app.crop;
    app.down(pt(10,10));app.up(pt(110,110));app.key('X');app.handle(WM_RBUTTONUP,0,0);
    CHECK(EqualRect(&geometry,&app.crop) && app.picker.locked());
    CHECK(app.flatten().pixels==result.pixels);
    app.scrolling=false;
    screen();
    auto before=app.barBox;
    app.down({before.X+14,before.Y+26});app.up({before.X+14,before.Y+96});screen();
    CHECK(app.barBox.Y>before.Y+68);
    app.key(VK_TAB);screen();CHECK(app.barHidden && app.hits.empty());
    app.key(VK_TAB);screen();CHECK(!app.barHidden && !app.hits.empty());
    CHECK(result.pixels==app.flatten().pixels);
    app.invoke(ui::Save);CHECK(!app.dirty);
    app.picker.selectAll();app.syncRegion();
    app.horizontal=true;
    CHECK(app.positionScroll() && app.aperture.top==0 && app.aperture.left>app.barBox.GetRight()*scale);
    app.horizontal=false;
    CHECK(app.positionScroll() && app.aperture.top>0 &&
          app.barBox.GetBottom()*scale<app.aperture.top && app.aperture.bottom==h);
    {
        Gdiplus::Bitmap map(w,h,PixelFormat32bppPARGB);
        Gdiplus::Graphics g(&map);
        ui::Canvas surface(g,app.hits,0,w,h,scale);
        app.drawScroll(surface,{1,h,L"",ScrollSession::thumbnail(*desk)});
        CHECK(!app.previewBox.IsEmptyArea() && !app.previewBox.IntersectsWith(app.barBox) &&
              app.previewBox.GetBottom()*scale<app.aperture.top);
    }
    app.invoke(ui::Close);
    CHECK(!app.overlay && app.muted.empty() && app.mode==Mode::Home);
    puts("Overlay at 125% / dimming, window click, drag, crop, cancel, toolbar, annotation and PNG: PASS");

    auto joined=std::make_shared<Frame>(Frame{w,h*5,{}});
    for(int i=0;i<5;++i)joined->pixels.insert(joined->pixels.end(),desk->pixels.begin(),desk->pixels.end());
    app.mode=Mode::Preview;
    app.longImage=app.openAtTop=true;
    app.edit(joined,false);
    save(renderTest(app,1400,950,scale),L"LongEditor");
    CHECK(app.zoomed && app.dirty && std::abs(app.visible.Y-app.area.Y-18.f)<.01f);
    auto y=app.pan.Y;
    app.touch(WM_POINTERDOWN,15,{430,400});
    app.touch(WM_POINTERUP,15,{430,310});
    CHECK(std::abs(app.pan.Y-y+90)<.01f && !app.ink.canUndo());
    y=app.pan.Y;
    app.handle(WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),MAKELPARAM(550,420));
    renderTest(app,1400,950,scale);
    CHECK(app.pan.Y<y && app.visible.Height>app.area.Height);
    const Pt thumb{app.scrollThumb.X+7,app.scrollThumb.Y+2};
    app.down(thumb);CHECK(app.drag==Drag::Scrollbar);
    app.up({thumb.X,app.scrollTrack.GetBottom()});
    renderTest(app,1400,950,scale);
    CHECK(std::abs(app.visible.GetBottom()-app.area.GetBottom()+18)<.01f && !app.ink.canUndo());
    app.invoke(ui::Fit);
    renderTest(app,1400,950,scale);
    CHECK(!app.zoomed && app.visible.Height<=app.area.Height);
    app.down({540,240});app.up({540,285});
    CHECK(app.ink.canUndo() && app.flatten().pixels!=joined->pixels);
    app.invoke(ui::Undo);
    CHECK(app.flatten().pixels==joined->pixels);
    app.invoke(ui::Save);CHECK(!app.dirty);
    app.invoke(ui::Close);
    CHECK(!app.longImage && !app.overlay && !app.source);
    auto wide=std::make_shared<Frame>();
    transposeFrame(*joined,*wide);
    app.mode=Mode::Preview;
    app.horizontal=app.longImage=app.openAtTop=true;
    app.edit(wide,false);
    renderTest(app,1400,950,scale);
    CHECK(app.zoomed && app.scrollThumb.Width>0 && std::abs(app.visible.X-20)<.01f);
    const auto startX=app.pan.X;
    app.handle(WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),MAKELPARAM(550,420));
    renderTest(app,1400,950,scale);
    CHECK(app.pan.X<startX);
    app.down({app.scrollThumb.X+2,app.scrollThumb.Y+7});
    CHECK(app.drag==Drag::Scrollbar);
    app.up({app.scrollTrack.GetRight(),app.scrollThumb.Y+7});
    renderTest(app,1400,950,scale);
    CHECK(std::abs(app.visible.GetRight()-app.area.GetRight()+20)<.01f);
    CHECK(app.flatten().pixels==wide->pixels);
    app.invoke(ui::Close);app.invoke(ui::Discard);
    CHECK(!app.horizontal && !app.source);
    puts("Scroll UI, full-screen controls, tall image navigation, annotation, undo and export: PASS");
}
static std::shared_ptr<Frame> testCard() {
    // An asymmetric target gives us known left and right pixels without a camera.
    constexpr int w=960,h=540;
    auto target=std::make_shared<Frame>(Frame{w,h,std::vector<uint32_t>(w*h)});
    {
        Gdiplus::Bitmap map(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(target->pixels.data()));
        Gdiplus::Graphics g(&map);
        std::vector<ui::Hit> hits;
        ui::Canvas c(g,hits,0,w,h,1);
        g.Clear(0xfff8f5ec);
        c.box({0,0,320,h},0,0xff244740);
        c.dot(160,270,109,0xffffcb63);
        c.dot(160,270,78,0xff244740);
        c.dot(160,270,42,0xfff8f5ec);
        for(int i=0;i<5;i++) {
            constexpr uint32_t colors[]={0xff187763,0xff44b7a3,0xfff2c558,0xffed874e,0xffbc503e};
            c.box({384.f+i*104,90,96,288},12,colors[i]);
            c.box({384.f+i*104,398,96,52},8,0xff000000u+(i+1)*0x282828u);
        }
    }
    return target;
}
#include "test_zoom_controls.inl"
static void testInfraredUi(App& app) {
    app.mode=Mode::Preview;app.live();
    auto pattern=testCard();
    auto mono=std::make_shared<Frame>(Frame{640,360,std::vector<uint32_t>(640*360)});
    for(int y=0;y<360;y++)for(int x=0;x<640;x++) {
        const auto p=pattern->pixels[y*3/2*960+x*3/2];
        const auto gray=(((p>>16)&255)*54+((p>>8)&255)*183+(p&255)*19)/256;
        mono->pixels[y*640+x]=0xff000000u|gray*0x010101u;
    }
    app.source=pattern;app.lens=2;
    renderTest(app,1299,720,1.5f);
    const Pt ir{469,31},rgb{397,31};
    CHECK(app.hit(ir)!=ui::InfraredMode && app.hit(rgb)!=ui::ColorMode);
    app.invoke(ui::InfraredMode);
    CHECK(!app.infrared && app.source==pattern);
    app.camera.testInfrared(true);
    renderTest(app,1299,720,1.5f);
    CHECK(!app.infrared && app.hit(ir)==ui::InfraredMode && app.hit(rgb)==ui::ColorMode);
    app.down(ir);app.up(ir);
    CHECK(app.infrared && !app.source && app.lens==1);
    auto black=std::make_shared<Frame>(Frame{640,360,std::vector<uint32_t>(640*360,0xff000000)});
    app.camera.testFrame(black,0);
    app.key(VK_RETURN);
    CHECK(app.mode==Mode::Preview && !app.source && !app.camera.latest());
    auto paint=[&]() {
        app.handle(CAMERA_FRAME,0,0);
        return renderTest(app,960,700,1);
    };
    const Pt shutter{480,651};
    paint();
    CHECK(app.hit(shutter)!=ui::Shot);
    app.camera.testFrame(mono,67);
    app.camera.testFrame(black,134);
    wstring name,error;
    CHECK(savePng(paint(),app.files.captures,L"Infrared",name,error));
    CHECK(app.source==mono && !app.camera.holding() && app.hit(shutter)==ui::Shot);
    app.camera.testFrame(black,1100);
    CHECK(savePng(paint(),app.files.captures,L"InfraredHeld",name,error));
    CHECK(app.camera.holding() && app.source==mono);
    app.down(shutter);app.up(shutter);
    CHECK(app.photo && app.infrared && app.mode==Mode::Editor && app.flatten().pixels==mono->pixels);
    CHECK(!app.camera.latest());
    app.invoke(ui::Retake);
    CHECK(app.pendingExit==ui::Retake);
    app.invoke(ui::Discard);
    CHECK(app.infrared && !app.source && app.mode==Mode::Preview);
    app.camera.testFrame(black,1200);
    app.key(VK_SPACE);
    CHECK(app.mode==Mode::Preview && !app.camera.latest());
    app.camera.testFrame(mono,1267);
    paint();
    app.setLens(2);
    // The next valid exposure and a blank one both arrive before WM_PAINT.
    auto next=std::make_shared<Frame>(*mono);
    for(auto& p:next->pixels)p^=0x00ffffff;
    app.camera.testFrame(next,1334);
    app.camera.testFrame(black,1401);
    app.handle(CAMERA_FRAME,0,0);
    CHECK(app.source==mono && !app.camera.holding());
    app.key(VK_SPACE);
    CHECK(app.mode==Mode::Editor && app.flatten().pixels==cameraZoom::capture(next,2)->pixels);
    app.invoke(ui::Retake);app.invoke(ui::Discard);
    app.camera.testFrame(mono,1468);
    app.invoke(ui::Switch);
    app.camera.testFrame(black,1535);
    CHECK(!app.camera.latest() && !app.source);
    renderTest(app,1299,720,1.5f);
    app.down(rgb);app.up(rgb);
    CHECK(!app.infrared && !app.source);
    app.camera.testFrame(black,1602);
    paint();
    CHECK(app.source==black);
    CHECK(!app.camera.hasInfrared());
    app.camera.testInfrared(true);
    app.invoke(ui::InfraredMode);
    CHECK(!app.camera.latest() && !app.source);
    app.invoke(ui::Close);
    CHECK(app.mode==Mode::Home && !app.infrared && !app.source);
    puts("IR black exposure hold, latest shutter, zoom, retake, device switch and color isolation: PASS");
}
static void testMirror(App& app) {
    const auto target=testCard();
    const int w=target->width;
    const auto original=target->pixels;
    auto render=[&](){return renderTest(app,1120,760,1);};
    auto at=[&](float x,float y){return Pt{app.visible.X+x,app.visible.Y+y};};
    auto reversed=[](const Frame& a,const Frame& b){
        CHECK(a.width==b.width && a.height==b.height);
        for(int y=0;y<a.height;y++)for(int x=0;x<a.width;x++)
            CHECK(a.pixels[y*a.width+x]==b.pixels[(y+1)*a.width-1-x]);
    };
    app.mode=Mode::Preview;app.source=target;
    app.invoke(ui::Shot);render();
    CHECK(!app.mirrored && app.ratio==1.f);
    Pt mirror{339,32};
    CHECK(app.hit(mirror)==ui::Mirror);
    app.down(mirror);app.up(mirror);
    auto view=render();
    CHECK(app.mirrored && app.dirty);
    reversed(*target,app.flatten());
    auto point=at(160,270);
    CHECK(view.pixels[int(point.Y)*1120+int(point.X)]==original[270*w+w-161]);

    // Check the fast path for exporting a full-size photo with no pen marks.
    app.invoke(ui::Save);CHECK(!app.dirty);
    WIN32_FIND_DATAW data{};
    HANDLE file=FindFirstFileW((app.files.captures+L"\\Photo_*.png").c_str(),&data);
    CHECK(file!=INVALID_HANDLE_VALUE);
    FindClose(file);
    Gdiplus::Bitmap saved((app.files.captures+L"\\"+data.cFileName).c_str());
    Gdiplus::Color pixel;
    CHECK(saved.GetPixel(160,270,&pixel)==Gdiplus::Ok && pixel.GetValue()==original[270*w+w-161]);
    app.key('M');
    CHECK(!app.mirrored && app.dirty && app.flatten().pixels==original);
    app.key('O');app.down(at(30,140));app.up(at(290,400));
    const Frame marked=app.flatten();
    app.key('M');
    reversed(marked,app.flatten());
    view=render();
    point=at(float(w-30),270);
    CHECK(view.pixels[int(point.Y)*1120+int(point.X)]==ui::inks[0]);
    app.key('B');app.down(at(150,70));app.up(at(250,70));
    CHECK(app.flatten().pixels[70*w+199]==ui::inks[0]);
    app.key('V');
    app.down(at(200,70));app.up(at(260,100));
    CHECK(app.ink.selected() && app.flatten().pixels[100*w+259]==ui::inks[0]);
    app.down(at(260,100));app.move(at(300,120));app.key(VK_ESCAPE);
    CHECK(app.flatten().pixels[100*w+259]==ui::inks[0]);
    app.invoke(ui::Undo);app.key('B');
    app.down(at(200,70),1,true);app.up(at(200,70));
    CHECK(app.flatten().pixels[70*w+199]==original[70*w+w-200]);
    app.invoke(ui::Undo);CHECK(app.flatten().pixels[70*w+199]==ui::inks[0]);
    app.invoke(ui::Undo);
    reversed(marked,app.flatten());
    app.invoke(ui::Redo);CHECK(app.flatten().pixels[70*w+199]==ui::inks[0]);
    app.invoke(ui::Undo);
    wstring name,error;
    CHECK(savePng(render(),app.files.captures,L"Mirror",name,error));
    app.key('X');app.down(at(61,90));app.up(at(470,400));
    CHECK(app.crop.left==w-470 && app.crop.right==w-61);
    auto cropped=app.flatten();
    CHECK(cropped.width==409 && cropped.pixels.front()==marked.pixels[90*w+w-62]);
    app.key('M');reversed(cropped,app.flatten());
    app.invoke(ui::Reset);render();
    app.zoom(2,at(140,250));render();
    const auto pan=app.pan.X;
    app.key('M');render();
    CHECK(pan!=0 && app.pan.X==-pan && app.zoomed);
    reversed(marked,app.flatten());
    CHECK(target->pixels==original);
    app.invoke(ui::Fit);
    CHECK(savePng(renderTest(app,1299,720,1.5f),app.files.captures,L"MirrorSmall",name,error));
    CHECK(app.hit({309,32})==ui::Mirror && app.hit({490,32})==ui::Plus);
    app.mode=Mode::Preview;app.edit(target,true);
    CHECK(!app.mirrored && !app.ink.canUndo() && app.flatten().pixels==original);
    app.mode=Mode::Preview;app.edit(target,false);
    app.key('M');app.invoke(ui::Mirror);
    CHECK(!app.mirrored && !app.dirty);
    app.invoke(ui::Close);
    puts("Horizontal photo mirror / display, PNG, crop, ink, eraser, history, pan and reset: PASS");
}
static void testEdgeUi(App& app) {
    const RECT work{-2560,0,0,1552};
    const auto mid=dock::drop(work,1.5f,{-1280,776});
    const auto left=dock::drop(work,1.5f,{-2556,84});
    const auto right=dock::drop(work,1.5f,{-2,1551});
    CHECK(mid.floating && mid.x==500 && mid.y==500);
    CHECK(!left.floating && left.left && !right.floating && !right.left);
    for(float scale:{1.f,1.25f,1.5f,2.f}) {
        for(int i=0;i<=100;i++) {
            auto p=dock::drop(work,scale,{work.left+i*26,i*16});
            auto compact=dock::bounds(work,scale,p,false);
            auto large=dock::bounds(work,scale,p,true);
            auto single=dock::bounds(work,scale,p,true,false);
            CHECK(single.right-single.left==large.right-large.left-int(72*scale));
            CHECK(p.left?single.left==compact.left:single.right==compact.right);
            CHECK(large.left>=work.left && large.top>=work.top &&
                  large.right<=work.right && large.bottom<=work.bottom);
            CHECK(large.top==compact.top && large.bottom==compact.bottom);
            CHECK(p.left?large.left==compact.left:large.right==compact.right);
        }
    }
    // Render the same controls as the real layered bar on a synthetic desktop.
    constexpr int w=960,h=480;
    Frame preview{w,h,std::vector<uint32_t>(w*h)};
    {
        Gdiplus::Bitmap map(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(preview.pixels.data()));
        Gdiplus::Graphics g(&map);
        g.Clear(0xffe8f0ed);
        std::vector<ui::Hit> hits;
        ui::Canvas c(g,hits,0,w,h,2.f);
        c.dot(418,320,275,0xffc8e3db);
        c.dot(460,353,232,0xff7bb2a3);
        c.dot(520,390,210,0xff287564);
        c.text(L"拾光",{30,23,150,30},18,ui::dark,true);
        c.text(L"轻点展开，拖动移位",{30,53,300,26},13,ui::dim);
        g.TranslateTransform(480-188,72);
        dock::draw(c,right,true,0);
        CHECK(hits.size()==3 && hits[0].id==ui::BarHandle && hits[1].id==ui::Screen &&
              hits[2].id==ui::Camera && hits[1].box.GetRight()<hits[2].box.X);
        CHECK(hits[1].box.Width>=48 && hits[2].box.Height>=48);
        hits.clear();
        g.TranslateTransform(-260,0);
        dock::draw(c,right,true,0,false);
        CHECK(hits.size()==2 && hits[0].id==ui::BarHandle && hits[1].id==ui::Screen);
        CHECK(hits[1].box.GetRight()<=hits[0].box.X);
    }
    wstring name,error;
    CHECK(savePng(preview,app.files.captures,L"Edge",name,error));
    puts("Floating grip, edge snap, negative origins, DPI and button geometry: PASS");
}
// Route EN_CHANGE and editor keyboard events through the real application
// procedure, on a private message-only window with synthetic pixels.
static void testNativeInput(const Portable& sandbox) {
    WNDCLASSW cls{};
    cls.lpfnWndProc=App::proc;
    cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpszClassName=L"LumiSnap.Test.Input";
    CHECK(RegisterClassW(&cls));
    App app;
    app.files=sandbox;
    CHECK(CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,
          HWND_MESSAGE,nullptr,cls.hInstance,&app));
    auto frame=std::make_shared<Frame>(Frame{900,480,std::vector<uint32_t>(900*480,ui::white)});
    app.mode=Mode::Preview;
    app.edit(frame,true);
    auto draw=[&]{renderTest(app,1024,700,1);};
    draw();
    app.invoke(ui::TextTool);
    app.down({205,220});app.up({205,220});
    CHECK(app.textInput.active());
    CHECK(SetWindowTextW(app.textInput.edit,L"标注示例"));
    draw();
    app.invoke(ui::CustomColor);draw();
    CHECK(app.palette.active() && app.textInput.active());
    CHECK(SetWindowTextW(app.palette.edit[0],L"#39C5BB"));
    CHECK(app.palette.invalid<0 && app.palette.color==ui::inks[2]);
    CHECK(SetWindowTextW(app.palette.edit[1],L"47"));
    CHECK(app.palette.color==0xff2fc5bbu);
    SendMessageW(app.palette.edit[1],WM_KEYDOWN,VK_RETURN,0);
    CHECK(!app.palette.active() && app.textInput.active());
    CHECK(app.files.read().customColor==0xff2fc5bbu && app.prefs.color==6);
    SendMessageW(app.textInput.edit,WM_KEYDOWN,VK_RETURN,0);
    CHECK(!app.textInput.active() && app.ink.canUndo());
    auto out=app.flatten();
    CHECK(std::count(out.pixels.begin(),out.pixels.end(),0xff2fc5bbu)>0);
    app.invoke(ui::Undo);
    CHECK(app.flatten().pixels==frame->pixels);
    app.invoke(ui::Pen);
    app.down({205,220});app.up({305,220});
    out=app.flatten();
    CHECK(std::count(out.pixels.begin(),out.pixels.end(),0xff2fc5bbu)>10);
    app.release();
    DestroyWindow(app.hwnd);
    UnregisterClassW(cls.lpszClassName,cls.hInstance);
    puts("Native color and text controls / notifications, Enter, configuration and exact pixels: PASS");
}
static void testGui() {
    App app;
    app.hwnd=CreateWindowExW(0,L"STATIC",L"Test",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    CHECK(app.hwnd);
    app.files.init();
    auto dir=app.files.directory+L"\\test-"+std::to_wstring(GetCurrentProcessId());
    CHECK(CreateDirectoryW(dir.c_str(),nullptr));
    app.files.directory=dir;
    app.files.captures=dir;
    app.files.startupLink=dir+L"\\LumiSnap.lnk";
    auto save=[&](const Frame& frame,const wchar_t* name){
        wstring result,error;
        CHECK(savePng(frame,dir,name,result,error));
    };
    auto prefs=app.files.read();
    CHECK(prefs.color==0 && prefs.hotkey[0].key=='S');
    CHECK(prefs.themeColor==ui::pine && ui::themePresets[0]==ui::pine);
    {
        std::ofstream legacy((dir+L"\\LumiSnap.ini").c_str());
        legacy<<"[LumiSnap]\nScreen=5,65\nCamera=5,67\nColor=2\nSize=1\n";
    }
    CHECK(app.files.read().hotkey[0].key=='A' && app.files.read().edgeMode==EdgeMode::Always);
    CHECK(ui::inks[2]==0xff39c5bb && app.files.read().customColor==Preferences{}.customColor);
    CHECK(app.files.read().themeColor==ui::pine);
    Preferences custom=prefs;
    custom.color=6;custom.customColor=0xff0345abu;custom.themeColor=0xff0055cau;
    CHECK(app.files.save(custom));
    CHECK(app.files.read().color==6 && app.files.read().customColor==0xff0345abu);
    CHECK(app.files.read().themeColor==custom.themeColor);
    prefs.edgeLeft=true;prefs.edgeMode=EdgeMode::NoKeyboard;prefs.edgeFloating=true;
    prefs.edgeX=132;prefs.edgeY=780;prefs.edgeMonitorX=-2560;prefs.edgeMonitorY=240;
    prefs.color=3;prefs.hotkey[1]={MOD_SHIFT,VK_F8};
    CHECK(app.files.save(prefs));
    auto loaded=app.files.read();
    CHECK(loaded.hotkey[1]==prefs.hotkey[1] && loaded.color==3);
    CHECK(loaded.edgeLeft && loaded.edgeFloating && loaded.edgeX==132 && loaded.edgeY==780 &&
          loaded.edgeMode==EdgeMode::NoKeyboard && loaded.edgeMonitorX==-2560 && loaded.edgeMonitorY==240);
    {
        std::ofstream bad((dir+L"\\Data\\LumiSnap.ini").c_str());
        bad<<"[LumiSnap]\nScreen=5,65\nCamera=5,67\nColor=2\nSize=1\nEdgeMode=3\nEdgeX=-1\nEdgeY=abc\nCustomColor=12ZZ00\n";
        bad<<"ThemeColor=11223344\nThemeColor=13579Z\n";
    }
    auto fallback=app.files.read();
    CHECK(fallback.color==2 && fallback.customColor==Preferences{}.customColor);
    CHECK(fallback.themeColor==ui::pine);
    CHECK(fallback.hotkey[0].key=='A' && fallback.edgeMode==EdgeMode::Off && fallback.edgeX==500 && fallback.edgeY==500);
    CHECK(GetFileAttributesW((dir+L"\\Data\\LumiSnap.ini").c_str())!=INVALID_FILE_ATTRIBUTES);
    prefs.hotkey[0]={MOD_ALT|MOD_SHIFT,'K'};
    CHECK(app.files.save(prefs) && app.files.read().hotkey[0]==prefs.hotkey[0]);
    CHECK(!Shortcut(Shortcut{0,'B'}).valid());
    puts("INI roundtrip: PASS");
    testStartup(dir);
    app.bound[0]=app.bound[1]=app.tray=true;
    app.bound[1]=false;
    app.handle(CAMERA_DEVICES,app.cameraQuery,FALSE);
    save(renderTest(app,homeW,homeH,1),L"ScreenOnly");
    CHECK(!app.cameraPresent && !app.bound[1] && app.hit({312,95})==ui::Screen);
    CHECK(app.hit({334,335})==ui::Hot0);
    CHECK(app.hit({295,662})==ui::BindPhone);
    for(auto& hit:app.hits)CHECK(hit.id!=ui::Camera && hit.id!=ui::Hot1);
    app.invoke(ui::Hot1);app.invoke(ui::Camera);
    CHECK(app.recording==-1 && app.mode==Mode::Home);
    app.handle(CAMERA_DEVICES,app.cameraQuery+1,TRUE);
    CHECK(!app.cameraPresent);
    app.recording=0;
    app.handle(CAMERA_DEVICES,app.cameraQuery,TRUE);
    CHECK(app.cameraPresent && app.recording==0);
    app.recording=-1;app.bound[1]=true;
    auto settings=renderTest(app,homeW,homeH,1);
    save(settings,L"Home");
    CHECK(app.hit({295,662})==ui::BindPhone && app.hit({85,662})==ui::Folder && app.hit({436,662})==ui::Power);
    CHECK(app.hit({120,100})==ui::Screen && app.hit({312,95})==ui::Camera);
    CHECK(app.hit({334,285})==ui::Hot0 && app.hit({438,417})==ui::Start);
    for(int i=0;i<4;++i)CHECK(app.hit({95.f+i*102,518})==ui::BarAlways+i);
    app.invoke(ui::BarOff);CHECK(app.files.read().edgeMode==EdgeMode::Off);
    app.invoke(ui::BarAlways);CHECK(app.files.read().edgeMode==EdgeMode::Always);
    app.invoke(ui::BarTablet);CHECK(app.files.read().edgeMode==EdgeMode::Tablet);
    app.tabletMode=true;
    save(renderTest(app,homeW,homeH,1),L"Tablet");
    app.invoke(ui::BarAuto);CHECK(app.files.read().edgeMode==EdgeMode::NoKeyboard);
    app.keyboardState=keyboard::State::Absent;
    save(renderTest(app,homeW,homeH,1),L"Automatic");
    testEdgeUi(app);
    app.recording=0;app.startup=Autostart::On;
    save(renderTest(app,homeW*3/2,homeH*3/2,1.5f),L"Record");
    app.recording=-1;
    auto sample=std::make_shared<Frame>(renderTest(app,homeW*2,homeH*2,2));
    app.mode=Mode::Preview;
    app.source=sample;
    save(renderTest(app,980,690,1),L"Preview");
    app.invoke(ui::Shot);
    CHECK(app.mode==Mode::Editor && app.photo && app.dirty && app.source);
    renderTest(app,1120,760,1);
    auto at=[&](float x,float y){return Pt{app.whole.X+x*app.ratio,app.whole.Y+y*app.ratio};};
    app.key('B');
    app.down(at(100,630));app.move(at(430,640));app.up(at(720,630));
    app.handle(WM_TIMER,TIMER_SHAPE,0);
    CHECK(!app.shapeDue && !app.ink.fitted());
    app.invoke(ui::Undo);CHECK(!app.ink.canUndo());
    app.down(at(100,630));app.move(at(430,640));app.move(at(720,630));
    app.shapeDue=1;app.handle(WM_TIMER,TIMER_SHAPE,0);CHECK(app.ink.fitted());
    app.move(at(730,745));CHECK(app.ink.fitted() && !app.shapeDue);
    app.abortDrag();CHECK(!app.shapeDue && !app.ink.canUndo());
    CHECK(app.hit({120,722})==ui::SelectTool);
    CHECK(app.hit({206,722})==ui::Line);
    app.down({206,722});app.up({206,722});
    CHECK(app.tool==ui::Line);
    app.down(at(130,630));app.up(at(700,630));
    save(renderTest(app,1120,760,1),L"LineTool");
    app.invoke(ui::Undo);
    app.invoke(ui::Ellipse);
    app.down(at(48,494));app.move(at(336,615));app.up(at(336,615));
    app.invoke(ui::Rectangle);
    app.down(at(560,660));app.move(at(904,719));app.up(at(904,719));
    app.key('B');CHECK(app.tool==ui::Pen);app.down(at(88,740));
    for(int x=89;x<420;x++) app.move(at(float(x),740+std::sin(x/20.f)*8.f),.18f+.8f*x/420);
    app.up(at(420,747));
    CHECK(app.ink.canUndo());
    save(renderTest(app,1120,760,1),L"Editor");
    save(renderTest(app,1360,720,1.5f),L"Small");
    const auto unchanged=app.flatten().pixels;
    app.handle(WM_CLOSE,0,0);
    CHECK(app.pendingExit==ui::Close && app.dialogFocus==ui::KeepEditing);
    save(renderTest(app,1400,950,1.25f),L"Prompt");
    CHECK(app.hits.size()==3 && !app.hit({940,31}));
    const Pt keep{648,427},discard{464,427};
    CHECK(app.hit(keep)==ui::KeepEditing && app.hit(discard)==ui::Discard);
    app.down({360,210});app.move({410,209});app.up({430,241});
    app.key('E');app.key('X');
    CHECK(app.drag==Drag::Idle && app.tool==ui::Pen);
    app.key(VK_RETURN);
    CHECK(!app.pendingExit && app.dirty && app.flatten().pixels==unchanged);
    app.invoke(ui::Retake);
    CHECK(app.pendingExit==ui::Retake);
    app.key(VK_TAB);
    CHECK(app.dialogFocus==ui::Discard);
    save(renderTest(app,1360,720,1.5f),L"Retake");
    app.handle(WM_KILLFOCUS,0,0);
    CHECK(app.dialogFocus==ui::KeepEditing);
    app.key(VK_ESCAPE);
    CHECK(!app.pendingExit && app.dirty && app.photo);
    app.invoke(ui::Power);
    CHECK(app.pendingExit==ui::Power);
    save(renderTest(app,1120,760,1),L"Quit");
    app.down(discard);app.up(keep);
    CHECK(app.pendingExit==ui::Power);
    app.down(keep);app.up(keep);
    CHECK(!app.pendingExit && app.flatten().pixels==unchanged);
    app.key(VK_ESCAPE);
    renderTest(app,1120,760,1);
    const Pt dismiss{731,322};
    CHECK(app.hit(dismiss)==ui::Dismiss);
    app.down(dismiss);app.up(dismiss);
    CHECK(!app.pendingExit && app.dirty);
    renderTest(app,1360,720,1.5f);
    puts("Discard prompt / default Enter, Esc, focus, close, retake, exit and input isolation: PASS");
    app.key('E');
    app.down(at(240,722),.9f,true);app.up(at(240,770));
    app.invoke(ui::Undo);CHECK(app.ink.canRedo());
    app.invoke(ui::Redo);
    app.invoke(ui::Clear);
    CHECK(app.flatten().pixels==sample->pixels);
    app.invoke(ui::Undo);
    CHECK(app.flatten().pixels!=sample->pixels);
    app.key('X');app.down(at(30.25f,456.2f));app.up(at(519.9f,779.8f));
    auto crop=app.flatten();
    CHECK(crop.width==490 && crop.height==324);
    CHECK(crop.pixels.front()==sample->pixels[456*sample->width+30]);
    save(crop,L"Composite");
    app.invoke(ui::Reset);
    CHECK(app.flatten().width==sample->width);
    puts("Hotspots, preview -> edit, pen, shapes, eraser, history, crop + export: PASS");
    app.mode=Mode::Preview;
    auto large=std::make_shared<Frame>(Frame{3840,2160,std::vector<uint32_t>(3840*2160,0xffdbe8ee)});
    app.edit(large,false);
    renderTest(app,1120,760,1);
    app.down(at(100,400));
    auto start=std::chrono::steady_clock::now();
    for(int i=1;i<=24;i++) {
        app.move(at(100+i*130.f,400+i*50.f));
        renderTest(app,1120,760,1);
    }
    auto stop=std::chrono::steady_clock::now();
    printf("4K draw to 1120x760: %.2f ms/frame\n",std::chrono::duration<double,std::milli>(stop-start).count()/24);
    app.up(at(3220,1600));
    CHECK(app.flatten().pixels[400*3840+100]==ui::inks[0]);
    app.touch(WM_POINTERDOWN,1,{380,374});
    app.touch(WM_POINTERDOWN,2,{740,374});
    const int beforePinch=app.thumbnail.width;
    start=std::chrono::steady_clock::now();
    for(int i=1;i<=12;i++) {
        app.touch(WM_POINTERUPDATE,2,{740.f+24*i,374});
        renderTest(app,1120,760,1);
        CHECK(app.thumbnail.width==beforePinch);
    }
    stop=std::chrono::steady_clock::now();
    printf("4K pinch with ink to 1120x760: %.2f ms/frame\n",std::chrono::duration<double,std::milli>(stop-start).count()/12);
    app.touch(WM_POINTERUP,2,{1028,374});
    app.touch(WM_POINTERUP,1,{380,374});
    CHECK(app.zoomed && app.factor==1.8f && app.pan.X>0);
    renderTest(app,1120,760,1);
    CHECK(app.thumbnail.width>beforePinch);
    CHECK(app.flatten().pixels[400*3840+100]==ui::inks[0]);
    app.invoke(ui::Close);
    CHECK(app.pendingExit==ui::Close && app.dirty);
    renderTest(app,1120,760,1);
    app.down(discard);app.up(discard);
    CHECK(!app.pendingExit && !app.dirty && app.mode==Mode::Home);
    CHECK(!app.source && app.thumbnail.pixels.empty() && !app.ink.canUndo());
    testOverlay(app);
    testMirror(app);
    testSelectionZoom(app);
    testZoomControls(app);
    testInfraredUi(app);
    testLoupe(app);
    testText(app);
    testQrUi(app);
    testColorPicker(app);
    testTheme(app);
    {
        CHECK(!overBudget(10*1024*1024) && overBudget(10*1024*1024+1));
        std::vector<unsigned char> pressure(16*1024*1024,42);
        const auto before=privateResidentBytes();
        CHECK(overBudget(before));
        app.tray=true;
        app.nextTrim=0;
        app.mode=Mode::Editor;
        app.checkMemory();CHECK(!app.nextTrim);
        app.mode=Mode::Home;
        app.checkMemory();CHECK(app.nextTrim>GetTickCount64());
        const auto cooldown=app.nextTrim;
        const auto after=privateResidentBytes();
        app.checkMemory();
        CHECK(cooldown==app.nextTrim && pressure.back()==42);
        printf("Idle memory guard and cooldown: PASS (private working set %.2f -> %.2f MiB)\n",
            before/1048576.,after/1048576.);
    }
    DestroyWindow(app.hwnd);
    testNativeInput(app.files);
}
int main() {
    Gdiplus::GdiplusStartupInput opt;
    ULONG_PTR cookie=0;
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 2;
    if(Gdiplus::GdiplusStartup(&cookie,&opt,nullptr)!=Gdiplus::Ok)return 3;
    int result=0;
    try {testGui();puts("ALL PASS");}
    catch(std::exception& e) {printf("FAILED: %s\n",e.what());result=1;}
    Gdiplus::GdiplusShutdown(cookie);CoUninitialize();
    return result;
}
