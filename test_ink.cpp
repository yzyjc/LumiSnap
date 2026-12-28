#include "ink.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cmath>

using namespace Gdiplus;
using P = std::vector<uint32_t>;
constexpr uint32_t bg = 0xff225588, red = 0xffff1122, white = 0xffffffff;
P render(Ink& ink, int w, int h, RectF rect = {}, float factor = 1.f) {
    if (rect.IsEmptyArea()) rect = RectF(0,0,float(w),float(h));
    P out(size_t(w)*h,bg);
    {
        Bitmap bmp(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(out.data()));
        Graphics g(&bmp);
        g.ScaleTransform(factor,factor);
        g.SetCompositingMode(CompositingModeSourceCopy);
        ink.paint(g, rect);
        assert(g.GetCompositingMode() == CompositingModeSourceCopy);
        assert(g.GetLastStatus() == Ok);
    }
    return out;
}
void tests() {
    Ink ink;
    ink.begin(Tool::Pen,red,4,10,10);
    assert(!ink.active());
    ink.reset(256,128);
    assert(!ink.canUndo() && !ink.canRedo() && !ink.active());
    ink.begin(Tool::Eraser,0,16,12,12);
    assert(!ink.active());
    const auto at = [](const P& out, int x,int y) { return out[size_t(y)*256+x]; };
    const auto draw = [&]{return render(ink,256,128);};
    const auto blank = draw();
    const auto line = [&](Tool t, uint32_t color, float w,float x,float y,float xx,float yy) {
        ink.begin(t,color,w,x,y);
        ink.move(xx,yy);
        ink.end();
    };
    line(Tool::Line,red,5,10,20,10,20);
    assert(!ink.canUndo());
    ink.begin(Tool::Line,red,5,200,20);
    ink.move(20,23,1,true);
    auto horizontal=draw();
    ink.end();assert(draw()==horizontal && at(horizontal,30,20)==red);
    line(Tool::Line,white,4,110,100,110,4);
    assert(at(draw(),110,65)==white);
    ink.undo();assert(draw()==horizontal);
    ink.redo();assert(at(draw(),110,65)==white);
    line(Tool::Eraser,0,12,110,65,110,65);
    assert(at(draw(),110,65)==bg);
    ink.begin(Tool::Line,white,4,20,20);
    ink.move(80,64,1,true);ink.end();
    assert(at(draw(),65,65)==white);
    ink.reset(256,128);
    puts("PASS line preview, axes, 45 degrees, erase and history");
    ink.begin(Tool::Pen,red,5,24,18);
    assert(ink.active());
    assert(at(draw(),24,18)==red);
    ink.move(48,18);
    ink.move(52,22);
    ink.move(88,22);
    ink.move(105,20);
    auto pen = draw();
    assert(at(pen,48,18)==red && at(pen,30,18)==red);
    assert(at(pen,55,22)==red && at(pen,105,20)==red);
    assert(at(pen,0,0)==bg && at(pen,55,25)==bg);
    ink.end();
    assert(pen==draw());
    ink.undo(); assert(draw()==blank);
    assert(!ink.canUndo() && ink.canRedo());
    ink.redo(); assert(draw()==pen);
    assert(ink.canUndo() && !ink.canRedo());
    line(Tool::Rect,white,4,58,72,22,17);
    auto rect = draw();
    assert(at(rect,22,18)==white && at(rect,58,55)==white && at(rect,30,72)==white);
    assert(at(rect,30,18)==white && at(rect,40,40)==bg);
    ink.begin(Tool::Ellipse,red,4,201,88);
    ink.move(148,55,1,true);
    auto preview = draw();
    assert(at(preview,175,35)==red && at(preview,201,61)==red && at(preview,175,61)==bg);
    ink.end();
    auto ellipse = draw();
    assert(ellipse==preview);
    ink.begin(Tool::Pen,white,12,10,5);
    ink.move(10,127);
    ink.cancel();
    assert(draw()==ellipse);
    ink.begin(Tool::Eraser,white,16,22,15);
    ink.move(22,40);
    ink.move(65,22);
    ink.end();
    auto erased = draw();
    assert(at(erased,22,18)==bg && at(erased,22,32)==bg && at(erased,58,22)==bg);
    assert(at(erased,22,60)==white && at(erased,30,72)==white);
    ink.undo(); assert(draw()==ellipse);
    ink.undo(); assert(draw()==rect);
    ink.undo(); assert(draw()==pen);
    ink.redo(); ink.redo(); ink.redo(); assert(draw()==erased);
    ink.clear(); assert(draw()==blank);
    ink.undo(); assert(draw()==erased);
    ink.redo(); assert(draw()==blank);
    line(Tool::Pen,white,5,200,120,0,0);
    auto fresh = draw();
    ink.undo(); assert(draw()==blank);
    ink.undo(); assert(draw()==erased);
    ink.redo(); ink.redo(); assert(draw()==fresh);
    ink.undo();
    ink.undo();
    ink.begin(Tool::Ellipse,white,5,1,6);
    ink.move(66,63);
    ink.cancel(); assert(draw()==erased && ink.canRedo());
    ink.begin(Tool::Pen,white,4,10,10);
    ink.end(); assert(!ink.canRedo());
    ink.reset(256,128);
    line(Tool::Pen,white,8,255,127,0,0);
    assert(at(draw(),0,0)==white && at(draw(),255,127)==white);
    ink.reset(256,128);
    ink.begin(Tool::Pen,red,20,35,100,.05f);
    ink.move(75,100,.3f); ink.move(105,100,.7f);
    ink.move(135,100,1); ink.move(165,100,1); ink.move(195,100,1);
    ink.end();
    auto pressure = draw();
    assert(at(pressure,35,104)==bg && at(pressure,35,100)==red && at(pressure,195,108)==red);
    auto scaled = render(ink,256,128,RectF(32,18,128,64));
    auto scaled2 = render(ink,256,128,RectF(16,9,64,32),2);
    assert(scaled==scaled2);
    assert(at(scaled,129,68)==red && at(scaled,129,75)==bg);
    ink.reset(0,0);
    assert(!ink.canUndo() && !ink.canRedo() && draw()==blank);
    ink.reset(256,128);
    const auto cached = [&]{ return render(ink,107,54); };
    line(Tool::Pen,white,25,0,0,255,127);
    auto first = cached();
    line(Tool::Eraser,0,50,124,32,124,96);
    auto second = cached();
    assert(second[27*107+53] == bg && first[27*107+53] == white);
    ink.undo(); assert(cached()==first);
    ink.redo(); assert(cached()==second);
    ink.undo(); ink.redo(); assert(cached()==second);
    ink.clear(); line(Tool::Pen,red,5,20,15,35,20);
    assert(cached()[27*107+53]==bg);
    ink.undo(); ink.undo(); assert(cached()==second);
    ink.reset(256,128);
    ink.begin(Tool::Rect,red,5,210,10);
    ink.move(220,110,1,true);
    ink.end();
    auto edge=draw();
    assert(at(edge,210,90)==red && at(edge,250,10)==red);
    auto crop=render(ink,24,80,RectF(-205,-30,256,128));
    for (int y=0; y<80; ++y)
        for (int x=0; x<24; ++x)
            assert(crop[y*24+x]==at(edge,205+x,30+y));
    ink.reset(256,128);
    const RECT region{40,20,222,110};
    assert(!ink.addLabel(Ink::layoutLabel(L" \r\n\t　",red,24,{80,50},region,false)));
    assert(!ink.canUndo());
    auto label=Ink::layoutLabel(L"拾光 ABC\r\n标注 123",red,24,{220,100},region,false);
    const auto r=label.rect;
    assert(r.GetRight()<=222 && r.GetBottom()<=110 && r.Height>48 && r.Width>70);
    assert(ink.addLabel(label));
    auto text=draw();
    int upper=0,lower=0;
    for(int y=0;y<128;++y) for(int x=0;x<256;++x) {
        if(at(text,x,y)==bg) continue;
        assert(x>=40 && x<222 && y>=20 && y<110);
        if(y<r.Y+r.Height/2) ++upper; else ++lower;
    }
    assert(upper>50 && lower>50);
    auto textPreview=cached();
    ink.undo();assert(draw()==blank);
    ink.redo();assert(draw()==text && cached()==textPreview);
    line(Tool::Eraser,0,120,40,65,220,65);
    assert(draw()==blank);
    ink.undo();assert(draw()==text);
    ink.clear();assert(draw()==blank);
    ink.undo();assert(draw()==text);
    ink.reset(256,128);
    auto mirrored=Ink::layoutLabel(label.value,red,24,{r.GetRight(),r.Y},region,true);
    assert(ink.addLabel(mirrored));
    auto reflected=draw();
    int matched=0;
    const int sum=int(r.X+r.GetRight())-1;
    for(int y=0;y<128;++y) for(int x=0;x<256;++x)
        if(at(text,x,y)!=bg && at(reflected,sum-x,y)!=bg) ++matched;
    assert(matched>(upper+lower)*.8);
    puts("Label / Chinese, multiline, edge fit, undo, redo, eraser and reflection: PASS");
    puts("All Ink functional tests passed.");
}
void selectionTests() {
    Ink ink;
    ink.reset(256,256);
    RECT crop{0,0,256,256};
    auto draw=[&]{return render(ink,256,256);};
    ink.begin(Tool::Pen,white,4,40,50);ink.move(80,50);ink.end();
    ink.begin(Tool::Rect,red,4,20,20);ink.move(120,120);ink.end();
    auto before=draw();
    assert(ink.pick({55,50},2));
    ink.transform({55,70},crop);assert(ink.finishEdit(true));
    auto moved=draw();
    assert(moved[70*256+55]==white && moved[50*256+55]==bg);
    assert(ink.pick({60,90},1));
    assert(ink.pick({127,127},1));
    ink.transform({180,180},crop);assert(ink.finishEdit(true));
    auto big=draw();assert(big!=moved && big[70*256+55]==white);
    assert(ink.deleteSelected());assert(draw()[70*256+55]==white);
    ink.undo();assert(draw()==big);ink.undo();assert(draw()==moved);
    ink.undo();assert(draw()==before);
    ink.redo();ink.redo();assert(draw()==big);
    ink.clear();assert(!ink.pick({55,70},1));ink.undo();assert(draw()==big);
    assert(ink.addLabel(Ink::layoutLabel(L"Test",red,20,{50,150},crop,false)));
    auto label=draw();assert(ink.pick({55,156},1));
    ink.transform({75,176},crop);assert(ink.finishEdit(true) && draw()!=label);
    ink.undo();assert(draw()==label);
    puts("PASS selection: overlap, pen, resize, delete, text and history");
}
void shapeTests() {
    Ink ink;
    auto draw=[&]{return render(ink,256,256);};
    auto start=[&](float x,float y){
        ink.reset(256,256);
        ink.begin(Tool::Pen,red,5,x,y,.4f);
    };
    auto verify=[&](Tool kind,float endX,float endY) {
        auto raw=draw();
        assert(ink.snapShape(3)==kind);
        auto initial=draw();
        ink.move(endX+1,endY+1);
        assert(draw()==initial);
        ink.move(128,180);
        assert(ink.fitted() && draw()!=initial);
        ink.move(176,162);
        auto adjusted=draw();
        ink.move(endX,endY);
        assert(draw()==initial);
        ink.move(176,162);
        assert(draw()==adjusted);
        auto preview=draw();
        ink.end();
        assert(preview==draw() && preview!=raw);
        ink.undo();assert(draw()==raw);
        ink.undo();assert(!ink.canUndo());
        ink.redo();assert(draw()==raw);
        ink.redo();assert(draw()==preview);
        ink.clear();ink.undo();assert(draw()==preview);
    };
    start(15,35);ink.move(55,39);ink.move(180,35);verify(Tool::Line,180,35);
    for(float angle:{0.f,.625f,1.57f})for(float ry:{79.f,40.f}) {
        float endX=0,endY=0;
        for(int i=0;i<=120;++i) {
            float t=i*6.22f/120;
            float x=(80+2*std::sin(3*t))*std::cos(t),y=ry*std::sin(t);
            float u=128+x*std::cos(angle)-y*std::sin(angle);
            float v=128+y*std::cos(angle)+x*std::sin(angle);
            endX=u;endY=v;
            if(i==0)start(u,v);
            else ink.move(u,v);
            if(i==72)assert(ink.snapShape()==Tool::Pen);
        }
        verify(ry>60?Tool::Circle:Tool::Ellipse,endX,endY);
    }
    start(80,32);ink.move(198,35);ink.move(200,171);ink.move(29,169);
    ink.move(31,32);ink.move(79,34);verify(Tool::Rect,79,34);
    start(30,70);ink.move(155,23);ink.move(195,126);ink.move(67,172);
    ink.move(31,69);verify(Tool::Rect,31,69);
    start(28,181);ink.move(220,184);ink.move(147,38);ink.move(30,178);
    verify(Tool::Triangle,30,178);
    start(30,30);ink.move(220,220);ink.move(30,220);ink.move(220,30);ink.move(30,30);
    assert(ink.snapShape()==Tool::Pen);
    start(30,30);ink.move(41,30);assert(ink.snapShape()==Tool::Pen);
    ink.move(150,29);auto original=draw();assert(ink.snapShape()==Tool::Line);
    ink.move(30,150);ink.end();
    assert(draw()[100*256+30]==red && draw()[30*256+120]==bg);
    ink.undo();assert(draw()==original);
    ink.undo();assert(!ink.canUndo());
    start(22,22);ink.move(165,24);assert(ink.snapShape()==Tool::Line);
    ink.cancel();assert(!ink.active() && !ink.canUndo());
    puts("PASS held shapes: scale, rotate, fixed endpoint, jitter, cancel and undo/redo");
}
void bench() {
    Ink ink;
    ink.reset(3840,2160);
    auto a = std::chrono::steady_clock::now();
    auto ms = [&]{
        auto b = std::chrono::steady_clock::now();
        const auto diff = std::chrono::duration<double,std::milli>(b-a).count();
        a=b; return diff;
    };
    ink.begin(Tool::Pen,white,10,0,1200);
    printf("4K init %.1f ms\n",ms());
    for (int i=0;i<10000;++i) ink.move(float(i%3800),1200.f+115.f*std::sin(i*.04f),.6f);
    ink.end();
    printf("10,000 samples %.1f ms\n",ms());
    ink.begin(Tool::Rect,red,4,0,0); ink.move(3839,2159); ink.end();
    printf("4K rectangle %.1f ms\n",ms());
    ink.undo(); ink.redo();
    printf("Replay %.1f ms\n",ms());
    for (auto w : {1280,1920,3840}){
        int h=w*9/16;
        Bitmap bmp(w,h,PixelFormat32bppPARGB);
        Graphics g(&bmp);
        ink.paint(g,RectF(0,0,float(w),float(h)));
        printf("4K first paint %d x %d %.1f ms\n",w,h,ms());
        ink.begin(Tool::Pen,red,8,350,160);
        for (int j=0;j<32;++j) {
            ink.move(350+float(j)*10,160+float(j)*8);
            ink.paint(g,RectF(0,0,float(w),float(h)));
        }
        ink.end();
        g.Flush(FlushIntentionSync);
        printf("4K paint at %d x %d %.2f ms/frame\n",w,h,ms()/32.);
    }
}
int main() { _set_error_mode(_OUT_TO_STDERR); _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    ULONG_PTR token;
    GdiplusStartupInput options;
    GdiplusStartup(&token,&options,nullptr);
    tests();
    shapeTests();
    selectionTests();
    bench();
    GdiplusShutdown(token);
}
