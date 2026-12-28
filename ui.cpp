#include "ui.h"
#pragma comment(lib, "gdiplus.lib")
using namespace Gdiplus;
namespace ui {
namespace {
Color blend(Color a,Color b,float t) {
    const auto part=[&](int shift) {
        return Color(std::lround(((a>>shift)&255)*(1-t)+((b>>shift)&255)*t))<<shift;
    };
    return 0xff000000u|part(16)|part(8)|part(0);
}
float luminance(Color value) {
    const auto channel=[&](int shift) {
        float v=((value>>shift)&255)/255.f;
        return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);
    };
    return .2126f*channel(16)+.7152f*channel(8)+.0722f*channel(0);
}
}

Theme themeFor(Color accent) {
    Theme t;
    accent|=0xff000000u;
    if(accent==pine)return t;
    constexpr Color black=0xff000000u;
    const float y=luminance(accent);
    const bool bright=y>.179f;
    t.accent=accent;
    t.onAccent=bright?black:white;
    // Preserve the exact requested RGB on filled controls. Make a darker
    // companion for lettering on pale surfaces, even for yellow and white.
    t.ink=accent;
    if(y>.115f) {
        float lo=0,hi=1;
        for(int i=0;i<9;++i) {
            const float mid=(lo+hi)/2;
            if(luminance(blend(black,accent,mid))>.115f)hi=mid;
            else lo=mid;
        }
        t.ink=blend(black,accent,lo);
    }
    const Color toward=y<.06f?white:y>.37f?black:bright?white:black;
    t.hover=blend(accent,toward,.09f);
    t.pressed=blend(accent,toward,.16f);
    t.text=blend(0xff202226,t.ink,.36f);
    t.secondary=blend(0xff65676c,t.ink,.24f);
    t.muted=blend(0xff86898e,t.ink,.19f);
    const Color tint=blend(accent,t.ink,.6f);
    t.surface=blend(white,tint,.042f);
    t.line=blend(white,tint,.15f);
    t.faint=blend(white,tint,.085f);
    t.soft=blend(white,tint,.16f);
    t.softHover=blend(white,tint,.235f);
    t.outline=blend(white,t.ink,.34f);
    t.focus=blend(white,t.ink,.72f);
    t.highlight=y<.35f?blend(accent,white,.49f):accent;
    t.inverse=blend(0xff1c1d20,t.ink,.54f);
    t.light=blend(white,accent,.35f);
    return t;
}

Canvas::Canvas(Graphics& graphics,std::vector<Hit>& buttons,int hot,int width,int height,float scale)
    : g(graphics),hits(buttons),hover(hot),w(width/scale),h(height/scale) {
    hits.clear();
    g.SetPageUnit(UnitPixel);
    g.ScaleTransform(scale,scale);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeDefault);
}
void Canvas::link(int id,Box r,const std::wstring& tip) { hits.push_back({r,id,tip}); }
void Canvas::path(std::initializer_list<Pt> pts,Color c,float width) {
    Gdiplus::Pen p(c,width);
    p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    p.SetLineJoin(LineJoinRound);
    g.DrawLines(&p,pts.begin(),INT(pts.size()));
}
void Canvas::box(Box r,float radius,Color fill,Color line,float width) {
    float d=std::min({2*radius,r.Width,r.Height});
    GraphicsPath p;
    if(d<=0.f) p.AddRectangle(r);
    else {
        float x=r.X,y=r.Y,u=r.GetRight()-d,v=r.GetBottom()-d;
        p.AddArc(x,y,d,d,180.f,90.f); p.AddArc(u,y,d,d,270.f,90.f);
        p.AddArc(u,v,d,d,0.f,90.f); p.AddArc(x,v,d,d,90.f,90.f);
        p.CloseFigure();
    }
    if(fill){SolidBrush b(fill);g.FillPath(&b,&p);}
    if(line){Gdiplus::Pen pen(line,width);g.DrawPath(&pen,&p);}
}
void Canvas::dot(float x,float y,float r,Color fill,Color line,float width) {
    if(fill){SolidBrush b(fill);g.FillEllipse(&b,x-r,y-r,r*2,r*2);}
    if(line){Gdiplus::Pen p(line,width);g.DrawEllipse(&p,x-r,y-r,r*2,r*2);}
}

void Canvas::text(const std::wstring& s,Box r,float size,Color c,bool bold,int align,bool latin) {
    if(s.empty()||r.Width<=0) return;
    StringFormat f(StringFormat::GenericTypographic());
    f.SetFormatFlags(StringFormatFlagsNoWrap);
    f.SetTrimming(StringTrimmingEllipsisCharacter);
    f.SetAlignment(static_cast<StringAlignment>(align));
    f.SetLineAlignment(StringAlignmentCenter);
    Font font(latin?L"Segoe UI":L"Microsoft YaHei UI",size,bold?FontStyleBold:FontStyleRegular,UnitPixel);
    SolidBrush b(c);
    if(font.GetLastStatus()==Ok) g.DrawString(s.c_str(),-1,&font,r,&f,&b);
    else {
        Font fallback(FontFamily::GenericSansSerif(),size,FontStyleRegular,UnitPixel);
        g.DrawString(s.c_str(),-1,&fallback,r,&f,&b);
    }
}
void Canvas::button(int id,Box r,Glyph ico,const wchar_t* tip,bool selected,bool enabled) {
    if(enabled) link(id,r,tip);
    if(selected || (hover==id && enabled)) box(r,9, selected?theme.soft:id==Close?0xfffce7e4:theme.faint);
    icon(ico,r.X+r.Width/2,r.Y+r.Height/2,21,enabled?(selected?theme.ink:id==Close&&hover==id?red:theme.text):theme.outline);
}
void Canvas::swatch(int index,float x,float y,float radius,Color custom,bool selected) {
    const int id=index==6?CustomColor:Color0+index;
    const auto color=inkColor(index,custom);
    const auto light=54*((color>>16)&255)+183*((color>>8)&255)+19*(color&255);
    wchar_t hex[12]{};
    swprintf_s(hex,L"#%06X",color&0xffffffu);
    const float width=radius*2+6;
    link(id,{x-width/2,y-17,width,34},index==6?std::wstring(L"自定义颜色   ")+hex:hex);
    if(selected)dot(x,y,radius+3,0,theme.ink,1.65f);
    dot(x,y,hover==id?radius+1:radius,color,light>56000?0xffafbfba:0);
    if(index==6)icon(Glyph::Plus,x,y,radius*1.7f,light>41500?dark:white);
}
void Canvas::frame(const Frame& image,Box dest,bool precise,const RECT* region) {
    // A view into the original camera buffer avoids a per-frame crop or resize.
    const RECT r=region?*region:RECT{0,0,image.width,image.height};
    const int width=r.right-r.left,height=r.bottom-r.top;
    auto pixels=image.pixels.data()+size_t(r.top)*image.width+r.left;
    Bitmap bitmap(width,height,image.width*4,PixelFormat32bppRGB,
        reinterpret_cast<BYTE*>(const_cast<uint32_t*>(pixels)));
    auto saved=g.Save();
    g.SetInterpolationMode(precise?InterpolationModeNearestNeighbor:InterpolationModeBilinear);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.DrawImage(&bitmap,dest,0,0,REAL(width),REAL(height),UnitPixel);
    g.Restore(saved);
}

void Canvas::icon(Glyph ico,float cx,float cy,float size,Color c) {
    auto s=g.Save();
    g.TranslateTransform(cx-size/2,cy-size/2);
    g.ScaleTransform(size/24,size/24);
    using I=Glyph;
    auto focus=[&](Color ink,float sw) {
        path({{3,9},{3,5},{5,3},{9,3}},ink,sw);
        path({{15,3},{19,3},{21,5},{21,9}},ink,sw);
        path({{3,15},{3,19},{5,21},{9,21}},ink,sw);
        path({{15,21},{19,21},{21,19},{21,15}},ink,sw);
    };
    switch(ico) {
    case I::Logo:
        box({0,0,24,24},6,theme.accent,theme.onAccent==white?0:theme.outline,.8f);
        g.TranslateTransform(3.4f,3.4f);g.ScaleTransform(.715f,.715f);
        focus(theme.onAccent,2.4f);dot(12,12,4.15f,theme.onAccent==white?gold:theme.ink);break;
    case I::Screen: focus(c,1.9f);box({7,8,10,8},1.4f,0,c,1.65f);break;
    case I::FloatingBar:
        box({2,4,20,16},3,0,c,1.7f);
        box({16,8,3,8},1.5f,c);break;
    case I::WideShot:
        path({{8,5},{3,5},{3,19},{8,19}},c,1.9f);
        path({{16,5},{21,5},{21,19},{16,19}},c,1.9f);
        path({{7,12},{17,12}},c,1.9f);path({{13,8},{17,12},{13,16}},c,1.9f);break;
    case I::LongShot:
        path({{5,8},{5,3},{19,3},{19,8}},c,1.9f);
        path({{5,16},{5,21},{19,21},{19,16}},c,1.9f);
        path({{12,7},{12,17}},c,1.9f);path({{8,13},{12,17},{16,13}},c,1.9f);break;
    case I::Camera:
        path({{4,7},{7,7},{9,4},{15,4},{17,7},{20,7},{22,9},{22,18},{20,20},{4,20},{2,18},{2,9},{4,7}},c,1.8f);
        dot(12,13,4,0,c,1.8f);break;
    case I::Mirror:
        path({{8.5f,5},{2,19},{8.5f,19},{8.5f,5}},c,1.75f);
        path({{15.5f,5},{22,19},{15.5f,19},{15.5f,5}},c,1.75f);
        for(float top=2;top<22;top+=6)path({{12,top},{12,top+2}},c,1.6f);
        break;
    case I::Close: path({{6,6},{18,18}},c);path({{6,18},{18,6}},c);break;
    case I::Arrow: path({{5,19},{18,6}},c);path({{6,6},{18,6},{18,18}},c);break;
    case I::Clock: dot(12,12,9,0,c,1.8f);path({{12,7},{12,12},{15,14}},c);break;
    case I::Folder:
        path({{3,19},{2,6},{3,5},{9,5},{11,7},{20,7},{21,8},{21,10}},c);
        path({{3,19},{6,10},{22,10},{19,19},{3,19}},c);break;
    case I::Power: {
        Gdiplus::Pen arc(c,1.9f); g.DrawArc(&arc,3.5f,4.f,17.f,17.f,-55.f,290.f);
        path({{12,2},{12,12}},c,2);break;}
    case I::Keys:
        box({2,5,20,14},3,0,c,1.7f);
        for(int i=0;i<4;i++){dot(6.f+i*4,9,.85f,c);dot(6.f+i*4,12,.85f,c);}
        path({{8,15},{16,15}},c,1.5f);break;
    case I::Check:path({{5,12},{10,17},{19,7}},c,2.3f);break;
    case I::Back:path({{15,6},{9,12},{15,18}},c);break;
    case I::Next:path({{9,6},{15,12},{9,18}},c);break;
    case I::Switch:
        path({{3,8},{20,8},{16,4}},c);path({{21,16},{4,16},{8,20}},c);break;
    case I::SelectTool:
        path({{4,3},{20,12},{13,13},{17,20},{14,22},{10,15},{5,20},{4,3}},c,1.8f);break;
    case I::Pen:
        path({{3,21},{4,16},{17,3},{21,7},{8,20},{3,21}},c,1.8f);
        path({{14,6},{18,10}},c);break;
    case I::Text:
        path({{4,8},{4,4},{20,4},{20,8}},c,2);
        path({{12,4},{12,20}},c,2);
        path({{8,20},{16,20}},c,2);break;
    case I::Qr:
        for(auto pt:{Pt{2.5f,2.5f},Pt{14.5f,2.5f},Pt{2.5f,14.5f}}) {
            box({pt.X,pt.Y,7,7},1,0,c,1.8f);
            box({pt.X+2.5f,pt.Y+2.5f,2,2},.3f,c);
        }
        path({{14,14},{17,14},{17,18},{21,18},{21,21}},c,2);
        box({13,19,2.7f,2.7f},.3f,c);box({19,13,2.7f,2.7f},.3f,c);break;
    case I::Line:
        path({{4,20},{20,4}},c,1.9f);
        dot(4,20,2.1f,c);dot(20,4,2.1f,c);break;
    case I::Rectangle:box({3,4,18,16},2,0,c,1.9f);break;
    case I::Ellipse:dot(12,12,9,0,c,1.9f);break;
    case I::Eraser:
        path({{8,20},{3,15},{3,13},{13,3},{15,3},{21,9},{21,11},{12,20},{8,20}},c);
        path({{7,10},{15,18}},c);path({{9,20},{21,20}},c);break;
    case I::Undo: case I::Redo:{
        if(ico==I::Redo){g.TranslateTransform(24,0);g.ScaleTransform(-1,1);}
        path({{9,5},{3,11},{9,17}},c,1.8f);
        Gdiplus::Pen pen(c,1.8f);pen.SetEndCap(LineCapRound);
        g.DrawBezier(&pen,4,11,13,11,20,9,21,18);break;}
    case I::Delete:
        path({{3,6},{21,6}},c);path({{9,5},{9,3},{15,3},{15,5}},c);
        path({{5,7},{6,20},{18,20},{19,7}},c);path({{10,10},{10,16}},c);path({{14,10},{14,16}},c);break;
    case I::Save:
        path({{4,15},{4,20},{20,20},{20,15}},c,1.8f);
        path({{12,3},{12,15}},c,1.8f);path({{7,10},{12,15},{17,10}},c,1.8f);break;
    case I::Copy:
        box({8,8,13,13},2.5f,0,c,1.8f);
        path({{4,16},{3,15},{3,5},{5,3},{15,3},{16,4}},c);break;
    case I::Crop:
        path({{6,2},{6,18},{22,18}},c,1.9f);path({{2,6},{18,6},{18,22}},c,1.9f);break;
    case I::Plus: path({{12,5},{12,19}},c);[[fallthrough]];
    case I::Minus:path({{5,12},{19,12}},c);break;
    case I::Minimize:path({{5,16},{19,16}},c);break;
    case I::Reset: case I::Refresh:{
        Gdiplus::Pen arc(c,1.8f);g.DrawArc(&arc,4,4,16,16,-148,299);
        path({{4,3},{4,9},{10,9}},c);break;}
    case I::Expand:box({4,4,16,16},1.7f,0,c,1.7f);break;
    case I::Restore:box({4,7,13,13},1.6f,0,c,1.7f);path({{7,4},{20,4},{20,17}},c);break;
    case I::Fit:focus(c,1.7f);break;
    case I::Magnify:
        dot(10,10,7,0,c,1.8f);
        path({{15,15},{21,21}},c,2);
        path({{7,10},{13,10}},c);path({{10,7},{10,13}},c);break;
    case I::Hand: {
        GraphicsPath hand;
        hand.AddLine(6.f,13.f,6.f,6.f);
        hand.AddArc(6.f,4.f,3.6f,3.6f,180.f,180.f);
        hand.AddLine(9.6f,10.f,9.6f,3.8f);
        hand.AddArc(9.6f,2.f,3.6f,3.6f,180.f,180.f);
        hand.AddLine(13.2f,10.f,13.2f,5.3f);
        hand.AddArc(13.2f,3.5f,3.6f,3.6f,180.f,180.f);
        hand.AddLine(16.8f,11.f,16.8f,7.8f);
        hand.AddArc(16.8f,6.f,3.6f,3.6f,180.f,180.f);
        hand.AddLine(20.4f,7.8f,20.4f,14.f);
        hand.AddBezier(20.4f,14.f,20.4f,23.7f,11.f,24.f,6.7f,19.3f);
        hand.AddLine(6.7f,19.3f,2.4f,13.7f);
        hand.AddBezier(2.4f,13.7f,0.7f,11.2f,3.6f,10.2f,6.f,13.f);
        Gdiplus::Pen outline(c,1.7f);
        outline.SetLineJoin(LineJoinRound);
        g.DrawPath(&outline,&hand);break;}
    }
    g.Restore(s);
}
}
