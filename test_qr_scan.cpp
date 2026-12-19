// Link with qr_scan.cpp and user32, without the real decoder. A controlled
// delay lets us switch sources while a scan is already running.
#include "qr_scan.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <stdexcept>

namespace {
constexpr UINT done=WM_APP+77;
constexpr RECT all{0,0,100,60}, part{10,15,75,50};
std::atomic<int> calls{}, blocked{};
std::atomic<bool> paused{};
std::atomic<ULONGLONG> started{};

std::shared_ptr<const Frame> image(int id) {
    auto frame=std::make_shared<Frame>(Frame{100,60,std::vector<uint32_t>(6000,id)});
    if (id==40 || id==41) {
        // The same pattern, with an exposure change and slight hand motion.
        uint32_t random=1;
        for (int y=20;y<40;++y) for (int x=10;x<30;++x)
            frame->pixels[100*y+x+(id==41?3:0)]=((random=random*1664525+1013904223)>>31?
                0xd0d0d0:0x101010)+(id==41?0x202020:0);
    }
    return frame;
}
template<class F> void waitFor(F predicate) {
    const auto timeout=GetTickCount64()+3000;
    while (!predicate()) {
        assert(GetTickCount64()<timeout);
        Sleep(2);
    }
}
bool received(HWND sink) {
    MSG msg{};
    return !!PeekMessageW(&msg,sink,done,done,PM_REMOVE);
}
}

std::vector<qr::Code> qr::decode(const Frame& frame,RECT crop,bool preview,int) {
    started=GetTickCount64();
    ++calls;
    const int id=int(frame.pixels.front());
    if (paused) {
        blocked=id;
        waitFor([]{return !paused;});
        blocked=0;
    }
    if (id==0) return {};
    if (id==99) throw std::runtime_error("decode failed");
    const auto symbol=[](std::wstring text,int x,int y) {
        return Code{text,{{x,y},{x+20,y},{x+20,y+20},{x,y+20}}};
    };
    const auto a=symbol(L"A",10,20),b=symbol(L"B",70,20);
    switch (id) {
    case 40:return {a,b};
    case 41:case 42:return crop.right>=90?std::vector<Code>{b}:std::vector<Code>{};
    case 43:return {symbol(L"A",70,20)};
    case 44:return {symbol(L"C",10,20)};
    case 45:return preview && crop.right==40?std::vector<Code>{a}:std::vector<Code>{};
    case 46:return {a};
    case 47:return preview && crop.right-crop.left==768?std::vector<Code>{symbol(L"HD",900,500)}:std::vector<Code>{};
    case 48:
        if(crop.left && crop.right==1920)return {symbol(L"small",1810,970)};
        if(crop.right==1920)return {symbol(L"large",100,140)};
        return {};
    }
    return {symbol((preview?L"live":L"still")+std::to_wstring(id),crop.left,crop.top)};
}

int main() {
    using qr::summary;
    using qr::type;
    assert(type(L" HTTPS://example.test/?token=private")==L"网址");
    assert(summary(L"https://user:pass@example.test/r?t=secret")==L"example.test…");
    assert(summary(L"https://example.test?r=1")==L"https://example.test…");
    assert(summary(L"www.a.b?k=https://secret")==L"www.a.b…");
    assert(summary(L"app://login/private")==L"app://login…");
    assert(type(L"wifi:T:WPA;S:abc;P:test;;")==L"Wi-Fi");
    assert(summary(L"WIFI:P:test;S:名\\;字;T:WPA;;")==L"名;字…");
    assert(summary(L"WIFI:P:secret\\;S:fake;;").find(L"fake")==std::wstring::npos);
    assert(type(L"BEGIN:VCARD\r\nFN:李明\r\nEND:VCARD")==L"联系人");
    assert(summary(L"BEGIN:VCARD\r\nFN:李明\r\nEND:VCARD")==L"李明…");
    assert(summary(L"MECARD:N:杨;TEL:123;;")==L"杨…");
    assert(type(L"SMSTO:123:hello")==L"短信" && summary(L"sms:123?body=test")==L"123…");
    assert(type(L"tel:119")==L"电话" && type(L"geo:12,30")==L"地理位置");
    assert(type(L"user@example.test")==L"电子邮箱" && summary(L"mailto:x@y.z?subject=test")==L"x@y.z…");
    assert(type(L"wxp://example")==L"支付" && type(L"https://qr.alipay.com/a")==L"支付");
    assert(summary(L"otpauth://totp/abc?secret=pass").find(L"pass")==std::wstring::npos);
    assert(type(L"hello")==L"文本" && summary(L"  a\r\n \tb\u202Ec  ")==L"a bc");
    assert(summary(L"12345678901234567890123\U0001f600")==L"12345678901234567890123…");
    puts("PASS: QR type, concise Unicode text, private fields and control filtering.");

    HWND sink=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    assert(sink);
    {
        qr::Scanner scanner;
        std::vector<qr::Code> codes;
        auto receive=[&]{
            waitFor([&]{return received(sink);});
            assert(scanner.take(codes) && !scanner.take(codes));
        };
        assert(!scanner.take(codes));
        scanner.submit(sink,done,image(1),all,true);
        receive();
        assert(codes.size()==1 && codes.front().text==L"live1");
        const auto first=started.load();
        for (int n=2;n<=30;++n) scanner.submit(sink,done,image(n),all,true);
        receive();
        assert(codes.size()==1 && codes.front().text==L"live30" && calls==2 && started-first>=65);

        scanner.reset();
        paused=true;
        auto old=image(31);
        std::weak_ptr<const Frame> previous=old;
        scanner.submit(sink,done,std::move(old),all,true);
        waitFor([]{return blocked==31;});
        scanner.submit(sink,done,image(32),all,true);
        scanner.submit(sink,done,image(33),part,false);
        paused=false;
        receive();
        assert(codes.size()==1 && codes.front().text==L"still33" && calls==4);
        assert(previous.expired() && codes.front().corners[0].x==10);

        paused=true;
        scanner.submit(sink,done,image(34),part,true);
        waitFor([]{return blocked==34;});
        scanner.submit(sink,done,image(35),all,true);
        paused=false;
        receive();
        assert(codes.front().text==L"live35" && codes.front().corners[0].x==0);
        scanner.submit(sink,done,image(36),part,false);
        waitFor([&]{return received(sink);});
        scanner.reset();
        assert(!scanner.take(codes));
        paused=true;
        scanner.submit(sink,done,image(38),all,false);
        waitFor([]{return blocked==38;});
        scanner.reset();
        paused=false;
        scanner.submit(sink,done,image(99),all,false);
        receive();
        assert(codes.empty());
        scanner.submit(sink,done,nullptr,all,false);
        receive();
        assert(codes.empty());
        scanner.submit(sink,done,image(0),all,false);
        receive();
        assert(codes.empty());
        scanner.submit(sink,done,image(37),all,false);
        receive();
        assert(codes.front().text==L"still37");

        auto live=[&](int id) {
            scanner.submit(sink,done,image(id),all,true);
            receive();
        };
        live(40);
        assert(codes.size()==2);
        Sleep(810);
        live(41); // Missed A but the same pattern remains near its position.
        assert(codes.size()==2 && codes.back().text==L"A" && codes.back().corners[0].x==13);
        live(42); // Short individual miss, B unaffected.
        assert(codes.size()==2);
        Sleep(810);
        live(42);
        assert(codes.size()==1 && codes.front().text==L"B");
        scanner.reset();
        live(46);
        const auto before=calls.load();
        live(45); // Recovery on a smaller crop around the previous code.
        assert(calls==before+2 && codes.size()==1 && codes.front().text==L"A");
        live(44); // Same location, different content.
        assert(codes.size()==1 && codes.front().text==L"C");
        live(46);
        live(43); // Same content moves by several code widths.
        assert(codes.size()==1 && codes.front().corners[0].x==70);
        live(0);
        assert(codes.size()==1);
        scanner.submit(sink,done,image(0),part,true);
        receive();
        assert(codes.empty());
        live(46);
        scanner.submit(sink,done,image(0),all,false);
        receive();
        assert(codes.empty());
        live(46);
        scanner.reset();
        live(0);
        assert(codes.empty());
        auto hd=std::make_shared<Frame>(Frame{1920,1080,std::vector<uint32_t>(1920*1080,47)});
        scanner.submit(sink,done,hd,{0,0,1920,1080},true);
        receive();
        assert(codes.size()==1 && codes.front().text==L"HD");
        scanner.reset();
        hd->pixels[0]=48;
        for(int i=0;i<7;++i) {
            scanner.submit(sink,done,hd,{0,0,1920,1080},true);
            receive();
        }
        assert(codes.size()==2 && codes.front().text==L"large" && codes.back().text==L"small");
        puts("PASS: QR stationary and missed codes, motion, expiry, local recovery, HD center and tracking reset.");
    }
    DestroyWindow(sink);
    puts("PASS: QR throttle, newest frame, manual priority, stale results, errors and recovery.");
}
