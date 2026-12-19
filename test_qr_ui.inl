#include "test_qr_fixture.h"

// Synthetic image only. Feed it through the production detection worker,
// never a device, and keep the real clipboard untouched.
static std::shared_ptr<Frame> qrScene(int offset=0) {
    auto frame=std::make_shared<Frame>(Frame{960,540,std::vector<uint32_t>(960*540)});
    {
        Gdiplus::Bitmap surface(960,540,3840,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(frame->pixels.data()));
        Gdiplus::Graphics g(&surface);
        std::vector<ui::Hit> hits;
        ui::Canvas c(g,hits,0,960,540,1);
        g.Clear(0xffd6e3de);
        for(int j=1;j<=12;++j)c.box({58.f-j,56.f-j,844.f+2*j,444.f+2*j},20.f+j,0x05052420);
        c.box({58,48,844,444},20,ui::white);
        c.box({58,48,436,444},20,ui::pine);
        c.box({450,48,44,444},0,ui::pine);
        c.text(L"拾光影像展",{102,84,330,42},23,0xffb4e9d6,true);
        c.text(L"城市漫步",{100,155,370,100},68,ui::white,true);
        c.text(L"CITY WALK",{104,250,370,42},24,ui::white,true,0,true);
        c.path({{103,342},{446,342}},0x66ffffff,1.5f);
        c.text(L"电子导览  /  01",{104,371,322,50},22,ui::white);
        c.dot(439,396,8,ui::gold);
    }
    const auto stamp=qrFixture();
    for(int y=0;y<stamp.height;++y)
        std::copy_n(stamp.pixels.data()+y*stamp.width,stamp.width,
                    frame->pixels.data()+(y+97)*960+575+offset);
    return frame;
}
static void testQrUi(App& app) {
    auto render=[&]{return renderTest(app,1120,790,1);};
    auto save=[&](Frame image,const wchar_t* name) {
        std::wstring result,error;
        CHECK(savePng(image,app.files.captures,name,result,error));
    };
    auto button=[&](int id) {
        for(const auto& h:app.hits)if(h.id==id)return h.box;
        throw std::runtime_error("Missing QR control");
    };
    auto click=[&](int id) {
        auto b=button(id);
        Pt p{b.X+b.Width/2,b.Y+b.Height/2};
        CHECK(app.hit(p)==id);
        app.down(p);app.up(p);
    };
    auto receive=[&] {
        const auto due=GetTickCount64()+4500;
        MSG msg{};
        while(!PeekMessageW(&msg,app.hwnd,QR_READY,QR_READY,PM_REMOVE)) {
            CHECK(GetTickCount64()<due);
            Sleep(5);
        }
        app.handle(QR_READY,0,0);
    };
    app.mode=Mode::Preview;app.live();
    MSG msg{};
    while(PeekMessageW(&msg,app.hwnd,QR_READY,QR_READY,PM_REMOVE)){}
    auto post=[&](std::shared_ptr<Frame> frame) {
        app.camera.testFrame(frame,1);
        app.handle(CAMERA_FRAME,0,0);
        render();
        receive();
    };
    auto first=qrScene(),second=qrScene(45);
    post(first);
    CHECK(app.mode==Mode::Preview && app.codes.size()==1 && app.codes[0].text==qrFixtureText);
    save(render(),L"QrLive");
    const auto previous=button(ui::QrItem0);
    CHECK(previous.Y>400 && previous.GetBottom()<app.area.GetBottom());
    post(second);render();
    CHECK(button(ui::QrItem0).X>previous.X+30);
    auto empty=std::make_shared<Frame>(Frame{960,540,std::vector<uint32_t>(960*540,ui::white)});
    post(empty);CHECK(app.codes.size()==1);
    Sleep(810);post(empty);CHECK(app.codes.empty());
    post(first);
    app.invoke(ui::Shot);
    CHECK(app.mode==Mode::Editor && app.photo && app.codes.empty());
    render();click(ui::ScanQr);receive();
    CHECK(app.codes.size()==1 && !app.scanning);
    save(render(),L"QrPhoto");
    CHECK(app.flatten().pixels==first->pixels);
    click(ui::QrItem0);
    CHECK(app.qrChoice==0 && app.qrUrl==qrFixtureText && app.lastQrCopy.empty() && app.lastQrOpen.empty());
    save(render(),L"QrActions");
    CHECK(app.flatten().pixels==first->pixels);
    app.key(VK_CONTROL);
    CHECK(app.qrChoice==0);
    click(ui::QrCopy);
    CHECK(app.lastQrCopy==qrFixtureText && app.lastQrOpen.empty() && app.qrChoice<0);
    app.note.clear();
    const auto checkUrl=[&](const wchar_t* value,const wchar_t* expected) {
        app.codes[0].text=value;
        render();click(ui::QrItem0);render();
        CHECK(app.qrChoice==0 && app.qrUrl==expected);
        CHECK(std::any_of(app.hits.begin(),app.hits.end(),[](const ui::Hit& h){return h.id==ui::QrOpen;})==!!expected[0]);
        app.key(VK_ESCAPE);
        CHECK(app.mode==Mode::Editor && app.qrChoice<0 && !app.pendingExit);
    };
    checkUrl(L"URL: www.example.org/中文",L"https://www.example.org/中文");
    checkUrl(L" http://example.org:8000/a?q=b#section ",L"http://example.org:8000/a?q=b#section");
    for(auto value:{L"WiFi:S:My Home;P:Secret;;",L"file:///C:/test.exe",L"javascript:alert(1)",
        L"https://",L"https:///a",L"https://good.example@other.example",L"https://example.org\nfoo",
        L"https://example.org\\invalid",L"https://example.org/\"bad",L"URL:ms-settings:",L"任意文本"})
        checkUrl(value,L"");
    render();click(ui::QrItem0);render();
    app.invoke(ui::QrOpen);CHECK(app.lastQrOpen.empty());
    click(ui::QrCopy);CHECK(app.lastQrCopy==L"任意文本");
    app.note.clear();app.codes[0].text=qrFixtureText;render();
    const auto before=button(ui::QrItem0);
    app.invoke(ui::Mirror);render();
    CHECK(button(ui::QrItem0).X<before.X-200);
    app.key('Q');CHECK(app.codes.empty());
    app.invoke(ui::Close);app.invoke(ui::Discard);
    app.dpi=app.scale=1;
    app.beginOverlay(first,{0,0,960,540},{10,10});
    app.down({60,50});app.up({901,415});
    app.monitorBox={0,0,960,540};
    auto screen=[&]{return renderTest(app,960,540,1);};
    screen();
    auto selected=app.flatten();
    click(ui::ScanQr);receive();
    CHECK(app.codes.size()==1 && app.codes[0].text==qrFixtureText && !app.dirty);
    save(screen(),L"QrSelection");
    CHECK(!button(ui::QrItem0).IntersectsWith(app.barBox));
    const ui::Pt qrCenter{698,220};
    CHECK(app.hit(qrCenter)==ui::QrItem0);
    app.down(qrCenter);app.up(qrCenter);
    CHECK(app.qrChoice==0 && !app.dirty);
    save(screen(),L"QrSelectionActions");
    CHECK(!button(ui::QrOpen).IntersectsWith(app.barBox));
    click(ui::QrOpen);
    CHECK(app.lastQrOpen==qrFixtureText && app.qrChoice<0 && app.overlay && !app.dirty);
    CHECK(selected.pixels==app.flatten().pixels);
    app.restartSelection();
    CHECK(app.codes.empty());
    app.down({64,52});app.up({480,422});app.key('Q');receive();
    CHECK(app.codes.empty() && !app.scanning && !app.note.empty());
    app.invoke(ui::Close);
    CHECK(app.mode==Mode::Home && !app.source);
    puts("QR tracking, tap code/card, copy, manual web action, URL guard, mirror, crop and clean output: PASS");
}
