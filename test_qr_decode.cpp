#include "qr_decode.h"
#include "test_qr_fixture.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr,"QR test failure at line %d: %s\n",__LINE__,#test); std::exit(1); } } while(0)

namespace {
Frame chinese() {
    constexpr uint64_t rows[]={
        0x01fdf727full, 0x01044dc41ull, 0x01753775dull, 0x017426e5dull,
        0x01749c45dull, 0x010562241ull, 0x01fd5557full, 0x00005f700ull,
        0x0047acdf7ull, 0x019cacc8eull, 0x00e89a241ull, 0x01e580909ull,
        0x00c071163ull, 0x01145398dull, 0x0077ddad3ull, 0x0173077a8ull,
        0x005364860ull, 0x00ff04b2eull, 0x006792469ull, 0x01dcd8fbaull,
        0x01df2167full, 0x01b1a3900ull, 0x0095a5b7full, 0x00f197141ull,
        0x01bf5c95dull, 0x019664a5dull, 0x01212255dull, 0x00ca90f41ull,
        0x019c5157full
    };
    return qrTestPattern(rows,5);
}

// Browser-style dot cells with rounded finder corners. Use the synthetic
// fixture payload so the test needs no captured screen or camera frames.
Frame dotted(int scale) {
    Frame f=qrFixture(scale);
    const int n=f.width/scale-8;
    for(int y=0;y<f.height;++y)for(int x=0;x<f.width;++x) {
        auto& pixel=f.pixels[y*f.width+x];
        if(pixel!=0xff000000u)continue;
        const double u=(x+.5)/scale-4,v=(y+.5)/scale-4;
        const double dx=std::min(u,n-u),dy=std::min(v,n-v);
        const bool finder=dx<7 && dy<7 && (u<7 || v<7);
        const double a=finder?std::max(0.,1.25-std::min(dx,7-dx)):u-int(u)-.5;
        const double b=finder?std::max(0.,1.25-std::min(dy,7-dy)):v-int(v)-.5;
        if(a*a+b*b>(finder?1.25*1.25:.40*.40))pixel=0xffffffffu;
    }
    return f;
}
void paste(Frame& canvas,const Frame& image,int x,int y) {
    for (int i=0;i<image.height;++i)
        std::copy_n(image.pixels.data()+i*image.width,image.width,
                    canvas.pixels.data()+(y+i)*canvas.width+x);
}
void verify(const std::vector<qr::Code>& found,int x,int y) {
    CHECK(found.size()==1 && found.front().text==qrFixtureText);
    const POINT expected[4]={{24,24},{222,24},{222,222},{24,222}};
    for (int i=0;i<4;++i) {
        CHECK(std::abs(found[0].corners[i].x-x-expected[i].x)<=4);
        CHECK(std::abs(found[0].corners[i].y-y-expected[i].y)<=4);
    }
}
}
int main() {
    const auto pattern=qrFixture();
    const RECT entire={0,0,pattern.width,pattern.height};
    auto mirrored=pattern,turned=pattern,negative=pattern;
    for (int y=0;y<pattern.height;++y) for (int x=0;x<pattern.width;++x) {
        const auto v=pattern.pixels[y*pattern.width+x];
        mirrored.pixels[(y+1)*pattern.width-x-1]=v;
        turned.pixels[(x+1)*pattern.height-y-1]=v;
        negative.pixels[y*pattern.width+x]=v^0x00ffffff;
    }
    for (bool preview:{true,false}) {
        verify(qr::decode(pattern,entire,preview),0,0);
        verify(qr::decode(dotted(6),entire,preview),0,0);
        const auto tiny=qr::decode(dotted(3),entire,preview);
        CHECK(tiny.size()==1 && tiny[0].text==qrFixtureText);
        for (auto* f:{&mirrored,&turned}) {
            const auto code=qr::decode(*f,entire,preview);
            CHECK(code.size()==1 && code.front().text==qrFixtureText);
        }
    }
    verify(qr::decode(negative,entire,false),0,0);
    // A bright phone with coloured dots against a dark scene.
    // The two colours have nearly identical luma but different saturation.
    auto colour=dotted(6);
    for(auto& p:colour.pixels)p=(p&255)?0xffa0a0a0:0xff5ac860;
    Frame phone{960,540,std::vector<uint32_t>(960*540,0xff181818)};
    paste(phone,colour,602,190);
    verify(qr::decode(phone,{0,0,960,540},true,1),602,190);
    verify(qr::decode(phone,{0,0,960,540},false),602,190);
    auto gray=pattern;
    for(auto& p:gray.pixels)p=(p&255)?0xffd0d0d0:0xffb8b8b8;
    for(int y=130;y<500;++y)std::fill_n(phone.pixels.data()+y*960+550,360,0xffd0d0d0u);
    paste(phone,gray,602,190);
    verify(qr::decode(phone,{0,0,960,540},true,0),602,190);
    Frame bright{1280,720,std::vector<uint32_t>(1280*720,0xffeaeaea)};
    auto shadow=pattern;
    for (auto& p:shadow.pixels) p=(p&255)?0xff5a5a5a:0xff0c0c0c;
    paste(bright,shadow,401,225);
    verify(qr::decode(bright,{0,0,1280,720},true),401,225);
    verify(qr::decode(bright,{0,0,1280,720},false),401,225);
    Frame canvas{1920,1080,std::vector<uint32_t>(1920*1080,0xffdbe9eb)};
    paste(canvas,pattern,973,456);
    verify(qr::decode(canvas,{0,0,1920,1080},true),973,456);
    paste(canvas,chinese(),119,153);
    const auto original=canvas.pixels;
    for (bool preview:{true,false}) {
        const auto both=qr::decode(canvas,{-12,-25,2000,1140},preview);
        CHECK(both.size()==2);
        CHECK(both[0].text==L"拾光·二维码 测试中文/42✨" || both[1].text==L"拾光·二维码 测试中文/42✨");
        verify(qr::decode(canvas,{960,434,1300,710},preview),973,456);
        CHECK(qr::decode(canvas,{960,434,1091,710},preview).empty());
        CHECK(qr::decode(canvas,{0,0,0,0},preview).empty());
    }
    CHECK(original==canvas.pixels);
    Frame hd{1920,1080,std::vector<uint32_t>(1920*1080,0xffbbbbbb)};
    paste(hd,dotted(3),269,170);
    const auto live=qr::decode(hd,{0,0,1920,1080},true);
    CHECK(live.size()==1 && live[0].text==qrFixtureText);
    CHECK(std::abs(live[0].corners[0].x-281)<=3 && std::abs(live[0].corners[0].y-182)<=3);
    Frame tall{680,6900,std::vector<uint32_t>(680*6900,0xffbbbbbb)};
    paste(tall,pattern,88,1214);
    paste(tall,pattern,290,4448);
    paste(tall,qrFixture(3),360,6427);
    CHECK(qr::decode(tall,{0,0,680,6900},false).size()==3);
    CHECK(qr::decode(qrFixture(1),{0,0,41,41},false).size()==1);
    CHECK(qr::decode(Frame{7,5,{1}},entire,false).empty());
    std::puts("PASS: QR live/still, rounded finders, dotted modules, absolute corners, crop, shadow, mirror, rotation, negative, UTF-8, multiple codes and stitched screenshot.");
}
