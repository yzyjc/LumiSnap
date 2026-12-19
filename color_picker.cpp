#include "app.h"
#include <commctrl.h>

#pragma comment(lib,"comctl32.lib")

namespace {
using P=ColorPicker;
using namespace ui;
constexpr Color samples[]={
    0xffff0000,0xffff8000,0xffffff00,0xff00ff00,0xff00ffff,
    0xff0000ff,0xffff00ff,0xff000000,0xff808080,0xffffffff
};

Color fromHsv(float h,float s,float v) {
    const auto channel=[&](float shift) {
        const float k=std::fmod(h*6+shift,6.f);
        return uint32_t(std::lround(255*v*(1-s*std::clamp(std::min(k,4-k),0.f,1.f))));
    };
    return 0xff000000u | (channel(5)<<16) | (channel(3)<<8) | channel(1);
}

void setRgb(P& p,Color color) {
    p.color=color;
    const float r=float((color>>16)&255),g=float((color>>8)&255),b=float(color&255);
    const float hi=std::max({r,g,b}),delta=hi-std::min({r,g,b});
    p.value=hi/255.f;
    p.saturation=hi?delta/hi:0;
    if (!delta) return; // Keep the chosen hue while the colour is achromatic.
    const float h=hi==r?(g-b)/delta : hi==g?2+(b-r)/delta : 4+(r-g)/delta;
    p.hue=(h<0?h+6:h)/6;
}

void updateFields(P& p,int except=-1) {
    p.syncing=true;
    p.invalid=-1;
    for (int i=0;i<4;++i) {
        if (i==except) continue;
        wchar_t next[12]{},old[12]{};
        if (i) swprintf_s(next,L"%u",(p.color>>(24-8*i))&255);
        else swprintf_s(next,L"%06X",p.color&0xffffffu);
        GetWindowTextW(p.edit[i],old,12);
        if (wcscmp(next,old)) SetWindowTextW(p.edit[i],next);
    }
    p.syncing=false;
}

void selectField(P& p,int i) {
    SetFocus(p.edit[i]);
    SendMessageW(p.edit[i],EM_SETSEL,0,-1);
}

LRESULT CALLBACK fieldProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
    auto& app=*reinterpret_cast<App*>(data);
    if (msg==WM_KEYDOWN) {
        if (w==VK_RETURN || w==VK_ESCAPE || w==VK_TAB) {
            app.paletteKey(UINT(w));
            return 0;
        }
        if (w=='A' && (GetKeyState(VK_CONTROL)&0x8000)) {
            SendMessageW(h,EM_SETSEL,0,-1);
            return 0;
        }
    }
    if (msg==WM_CHAR) {
        if (w==1 || w==VK_RETURN || w==VK_TAB || w==VK_ESCAPE) return 0;
        if (w>=32 && !(w>='0' && w<='9') &&
            !(h==app.palette.edit[0] && ((w>='A' && w<='F') || (w>='a' && w<='f')))) return 0;
    }
    if (msg==WM_SETFOCUS || msg==WM_KILLFOCUS) app.refresh();
    return DefSubclassProc(h,msg,w,l);
}

void placeFields(App& app,Canvas& c,float x,float y,float scale) {
    auto& p=app.palette;
    const int height=std::max(1,int(std::lround(15*app.scale*scale)));
    if (height!=p.fontHeight) {
        HFONT font=CreateFontW(-height,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        if (font) {
            for (auto edit:p.edit) SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
            if (p.font) DeleteObject(p.font);
            p.font=font;
            p.fontHeight=height;
        }
    }
    const wchar_t* labels[]={L"#",L"R",L"G",L"B"};
    for (int i=0;i<4;++i) {
        const Box box{i?170.f+93*(i-1):24.f,274,i?84.f:136.f,40};
        const bool focus=GetFocus()==p.edit[i],bad=i==p.invalid;
        c.link(P::Hex+i,box);
        c.box(box,9,white,bad?red:focus?c.theme.ink:0xffd3dfdc,bad||focus?1.6f:1);
        c.text(labels[i],{box.X+11,box.Y,17,40},14,c.theme.secondary,true,0,true);
        const Box inside{box.X+29,box.Y+10,box.Width-37,22};
        const auto a=app.physical({x+scale*inside.X,y+scale*inside.Y});
        const auto b=app.physical({x+scale*inside.GetRight(),y+scale*inside.GetBottom()});
        RECT next{a.x,a.y,b.x,b.y};
        if (!EqualRect(&next,&p.bounds[i])) {
            p.bounds[i]=next;
            SetWindowPos(p.edit[i],nullptr,a.x,a.y,b.x-a.x,b.y-a.y,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);
        }
#ifdef LUMI_TEST
        wchar_t value[20]{};
        GetWindowTextW(p.edit[i],value,20);
        c.text(value,inside,15,c.theme.text,false,0,true);
#endif
    }
}

void spectrum(Canvas& c,Box box,float radius,bool hue,float h) {
    using namespace Gdiplus;
    GraphicsPath path;
    const float d=radius*2,x=box.X,y=box.Y,r=box.GetRight()-d,b=box.GetBottom()-d;
    path.AddArc(x,y,d,d,180.f,90.f); path.AddArc(r,y,d,d,270.f,90.f);
    path.AddArc(r,b,d,d,0.f,90.f); path.AddArc(x,b,d,d,90.f,90.f);
    path.CloseFigure();
    LinearGradientBrush base(box,white,fromHsv(h,1,1),LinearGradientModeHorizontal);
    base.SetWrapMode(WrapModeTileFlipXY);
    if (hue) {
        Gdiplus::Color colors[7];
        float stops[7];
        for (int i=0;i<=6;++i) {
            stops[i]=i/6.f;
            colors[i]=fromHsv(stops[i],1,1);
        }
        base.SetInterpolationColors(colors,stops,7);
    }
    c.g.FillPath(&base,&path);
    if (!hue) {
        LinearGradientBrush darken(box,0,0xff000000,LinearGradientModeVertical);
        darken.SetWrapMode(WrapModeTileFlipXY);
        c.g.FillPath(&darken,&path);
        c.box(box,radius,0,0x1c000000);
    }
}
}

void App::openPalette() {
    if (palette.active() || pendingExit || scrolling ||
        (mode!=Mode::Home && (mode!=Mode::Editor || !source))) return;
    auto& p=palette;
    p.forTheme=mode==Mode::Home;
    p.original=p.forTheme?prefs.themeColor:ui::inkColor(prefs.color,prefs.customColor);
    setRgb(p,p.forTheme?p.original:prefs.customColor);
    if (textInput.active()) ShowWindow(textInput.edit,SW_HIDE);
    p.syncing=true;
    for (int i=0;i<4;++i) {
        auto& h=p.edit[i];
        h=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL|(i?ES_NUMBER:ES_UPPERCASE),
                          0,0,1,1,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!h || !SetWindowSubclass(h,fieldProc,1,reinterpret_cast<DWORD_PTR>(this))) {
            closePalette(false);
            notify(L"无法打开调色板",true);
            return;
        }
        SendMessageW(h,EM_SETLIMITTEXT,16,0);
    }
    updateFields(p);
    hover=pressed=0;
    hits.clear();
    showTip=space=false;
    note.clear();
    SetFocus(hwnd);
    refresh();
}

void App::closePalette(bool commit) {
    auto& p=palette;
    if (!p.active() && !p.syncing) return;
    if (commit && p.invalid>=0) {
        selectField(p,p.invalid);
        refresh();
        return;
    }
    const auto chosen=p.color;
    const bool forTheme=p.forTheme;
    p.syncing=true;
    for (auto edit:p.edit) if (edit) {
        RemoveWindowSubclass(edit,fieldProc,1);
        DestroyWindow(edit);
    }
    if (p.font) DeleteObject(p.font);
    p={};
    pressed=hover=0;
    hits.clear();
    if (GetCapture()==hwnd) ReleaseCapture();
    if (textInput.active()) ShowWindow(textInput.edit,SW_SHOWNOACTIVATE);
    if (IsWindowVisible(hwnd)) SetFocus(textInput.active()?textInput.edit:hwnd);
    if (commit && forTheme)changeTheme(chosen);
    else if (commit) {
        prefs.customColor=chosen;
        invoke(ui::Color0+6);
    }
    refresh();
}

void App::paletteChanged(HWND edit) {
    auto& p=palette;
    if (!p.active() || p.syncing) return;
    int index=0;
    while (index<4 && p.edit[index]!=edit) ++index;
    if (index==4) return;
    uint32_t rgb=0;
    bool hash=false;
    for (int i=index?1:0;i<(index?4:1);++i) {
        wchar_t buf[20]{};
        const int length=GetWindowTextW(p.edit[i],buf,20);
        hash=!i && buf[0]==L'#';
        unsigned value=0;
        bool valid=i?(length>=1 && length<=3):(length==6+int(hash));
        for (int k=int(hash);valid && k<length;++k) {
            const auto ch=buf[k];
            if (ch>=L'0' && ch<=L'9') value=value*(i?10:16)+ch-L'0';
            else if (!i && ch>=L'A' && ch<=L'F') value=value*16+ch-L'A'+10;
            else if (!i && ch>=L'a' && ch<=L'f') value=value*16+ch-L'a'+10;
            else valid=false;
        }
        if (!valid || (i && value>255)) {
            p.invalid=i;refresh();return;
        }
        rgb=(rgb<<8)|value;
    }
    setRgb(p,0xff000000|rgb);
    updateFields(p,hash?-1:index);
    if (hash) SendMessageW(edit,EM_SETSEL,6,6);
    refresh();
}

void App::paletteKey(UINT vk) {
    if (!palette.active()) return;
    if (vk==VK_ESCAPE) closePalette(false);
    else if (vk==VK_RETURN) closePalette(true);
    else if (vk==VK_TAB) {
        const bool back=(GetKeyState(VK_SHIFT)&0x8000)!=0;
        int i=0;
        while (i<4 && GetFocus()!=palette.edit[i]) ++i;
        selectField(palette,i==4?(back?3:0):(i+(back?3:1))%4);
    } else if (vk=='V' && (GetKeyState(VK_CONTROL)&0x8000)) {
        selectField(palette,0);
        SendMessageW(palette.edit[0],WM_PASTE,0,0);
    }
}

void App::paletteDown(ui::Pt at) {
    const int id=hit(at);
    if (id>=P::Hex && id<=P::B) {
        selectField(palette,id-P::Hex);
        return;
    }
    if (!id) return;
    pressed=id;
    if (!pointer) SetCapture(hwnd);
    paletteMove(at);
    refresh();
}
void App::paletteMove(ui::Pt at) {
    auto& p=palette;
    if (pressed==P::Plane || pressed==P::Hue) {
        const auto& box=pressed==P::Plane?p.plane:p.strip;
        if (box.IsEmptyArea()) return;
        const float x=std::clamp((at.X-box.X)/box.Width,0.f,1.f);
        if (pressed==P::Hue) p.hue=x;
        else {
            p.saturation=x;
            p.value=1-std::clamp((at.Y-box.Y)/box.Height,0.f,1.f);
        }
        p.color=fromHsv(p.hue,p.saturation,p.value);
        updateFields(p);
    } else {
        const int id=hit(at);
        if (hover==id) return;
        hover=id;
    }
    refresh();
}
void App::paletteUp(ui::Pt at) {
    const int id=pressed;
    paletteMove(at);
    pressed=0;
    if (GetCapture()==hwnd) ReleaseCapture();
    if (id && id==hit(at)) {
        if (id==P::Cancel || id==P::Close || id==P::Accept) {
            closePalette(id==P::Accept);
            return;
        }
        if (id==P::Original || (id>=P::Sample && id<P::Sample+10)) {
            setRgb(palette,id==P::Original?palette.original:samples[id-P::Sample]);
            updateFields(palette);
        }
    }
    refresh();
}

void App::drawPalette(ui::Canvas& c) {
    using namespace ui;
    auto& p=palette;
    if (!p.active()) return;
    c.hits.clear();
    c.box({0,0,c.w,c.h},0,0x65202020);
    const auto view=overlay?monitorBox:Box{0,0,c.w,c.h};
    constexpr float width=464,height=446;
    const float s=std::clamp(std::min((view.Width-20)/width,(view.Height-20)/height),.1f,1.f);
    const float x=std::round(view.X+(view.Width-width*s)/2),y=std::round(view.Y+(view.Height-height*s)/2);
    const auto saved=c.g.Save();
    c.g.TranslateTransform(x,y);
    c.g.ScaleTransform(s,s);
    for (int i=1;i<=12;++i) c.box(pad({0,5,width,height},-float(i)),18.f+i,0x05051f1c);
    c.box({0,0,width,height},18,white,c.theme.line);
    c.text(p.forTheme?L"自定义主题色":L"自定义颜色",{24,12,133,36},19,c.theme.text,true);
    if (p.invalid>=0) c.text(p.invalid?L"请输入 0 到 255 之间的整数":L"请输入 6 位十六进制色值",
        {160,14,238,32},13,red,false,2);
    c.button(P::Close,{410,13,34,34},Glyph::Close,L"");
    const Box plane{24,60,416,166},strip{24,241,416,14};
    c.link(P::Plane,plane);
    c.link(P::Hue,{24,232,416,32});
    spectrum(c,plane,10,false,p.hue);
    spectrum(c,strip,7,true,p.hue);
    auto indicator=[&](float cx,float cy,float r,Color color) {
        c.dot(cx,cy,r+1.5f,0,0x65202420,1.4f);
        c.dot(cx,cy,r,color,white,2.5f);
    };
    indicator(plane.X+p.saturation*plane.Width,plane.Y+(1-p.value)*plane.Height,8,p.color);
    indicator(strip.X+p.hue*strip.Width,248,9,fromHsv(p.hue,1,1));
    placeFields(*this,c,x,y,s);
    c.text(L"常用色",{24,327,58,36},13,c.theme.secondary);
    for (int i=0;i<10;++i) {
        const float cx=91.f+i*37;
        c.link(P::Sample+i,{cx-18,327,36,36});
        c.dot(cx,345,hover==P::Sample+i?13.f:12.f,samples[i],i==9?0xffb6c8c3:0);
        if (p.color==samples[i]) c.dot(cx,345,15,0,c.theme.ink,1.65f);
    }
    c.path({{24,374},{440,374}},c.theme.line,1);
    c.link(P::Original,{19,387,78,40});
    c.box({24,393,28,28},8,p.original,hover==P::Original?c.theme.ink:0x340e2922);
    c.text(L"原色",{60,387,38,40},13,c.theme.secondary);
    c.icon(Glyph::Arrow,107,407,16,c.theme.muted);
    c.box({126,393,28,28},8,p.color,0x340e2922);
    c.text(L"新色",{162,387,38,40},13,c.theme.text,true);
    const Box cancel{238,387,92,40},accept{340,387,100,40};
    c.link(P::Cancel,cancel); c.link(P::Accept,accept);
    c.box(cancel,10,hover==P::Cancel?c.theme.faint:white,c.theme.line);
    c.text(L"取消",cancel,14,c.theme.secondary,false,1);
    c.box(accept,10,p.invalid>=0?c.theme.muted:hover==P::Accept?c.theme.hover:c.theme.accent,c.theme.outline);
    const auto fg=p.invalid>=0?white:c.theme.onAccent;
    c.icon(Glyph::Check,369,407,17,fg);
    c.text(L"确定",{386,387,41,40},14,fg,true);
    c.g.Restore(saved);
    const auto map=[&](Box b) {return Box{x+b.X*s,y+b.Y*s,b.Width*s,b.Height*s};};
    for (auto& h:c.hits) h.box=map(h.box);
    p.plane=map(plane);
    p.strip=map(strip);
}
