#include "app.h"
#include "camera_zoom.h"
#include <cstring>
#include <string_view>
#include <urlmon.h>
#include <wrl/client.h>

#pragma comment(lib,"urlmon.lib")
#pragma comment(lib,"delayimp.lib")

using namespace ui;
namespace {
#ifndef LUMI_TEST
bool copyText(HWND owner,const std::wstring& text) {
    const size_t n=(text.size()+1)*sizeof(wchar_t);
    HGLOBAL block=GlobalAlloc(GMEM_MOVEABLE,n);
    if(!block)return false;
    if(void* p=GlobalLock(block)) {
        std::memcpy(p,text.c_str(),n);
        GlobalUnlock(block);
        if(OpenClipboard(owner)) {
            const bool copied=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,block);
            CloseClipboard();
            if(copied)return true;
        }
    }
    GlobalFree(block);
    return false;
}
#endif

// Never pass a raw QR payload to the shell. Only plain, unambiguous web
// addresses can get an Open button. Copy always uses the original payload.
std::wstring webAddress(std::wstring_view text) {
    const auto trim=[&] {
        while(!text.empty() && (text.front()==0xfeff || text.front()==L' '))text.remove_prefix(1);
        while(!text.empty() && text.back()==L' ')text.remove_suffix(1);
    };
    const auto starts=[&](const wchar_t* s) {
        const size_t n=wcslen(s);
        return text.size()>=n && !_wcsnicmp(text.data(),s,n);
    };
    trim();
    if(starts(L"url:")) {text.remove_prefix(4);trim();}
    const bool bare=starts(L"www.");
    const size_t prefix=bare?0:starts(L"https://")?8:starts(L"http://")?7:0;
    if(!bare && !prefix)return {};
    for(wchar_t ch:text)
        if(ch<=32 || (ch>=127 && ch<=159) || ch==0xfeff || (ch>=0x200b && ch<=0x200f) ||
           (ch>=0x2028 && ch<=0x202e) || (ch>=0x2060 && ch<=0x206f) || iswspace(ch))return {};
    if(text.find_first_of(L"\\\"<>|")!=text.npos)return {};
    const auto domain=text.substr(prefix);
    const auto authority=domain.substr(0,domain.find_first_of(L"/?#"));
    if(authority.empty() || authority.front()==L'.' || authority.find_first_of(L"@%")!=text.npos ||
       (bare && authority.size()<=4))return {};
    std::wstring url=bare?L"https://":L"";
    url.append(text);
    Microsoft::WRL::ComPtr<IUri> uri;
    DWORD host=0;
    if(FAILED(CreateUri(url.c_str(),Uri_CREATE_CANONICALIZE|Uri_CREATE_NO_IE_SETTINGS,0,&uri)) ||
       FAILED(uri->GetPropertyLength(Uri_PROPERTY_HOST,&host,0)) || !host)return {};
    return url;
}

// Keep cards out of the toolbar. Prefer a short stem below the code,
// then try above and to either side when space is limited.
Box placeCard(Box qr,Box viewport,const std::vector<Box>& reserved,bool expanded) {
    viewport=pad(viewport,8);
    const float w=std::min(expanded?292.f:232.f,viewport.Width),h=expanded?106.f:58.f;
    if(w<90 || viewport.Height<h)return {};
    const float x=qr.X+(qr.Width-w)/2, y=qr.Y+(qr.Height-h)/2;
    const auto fit=[&](float px,float py) {
        return Box{std::clamp(px,viewport.X,viewport.GetRight()-w),
                   std::clamp(py,viewport.Y,viewport.GetBottom()-h),w,h};
    };
    const Box choices[]={fit(x,qr.GetBottom()+15),fit(x,qr.Y-h-15),
        fit(qr.GetRight()+15,y),fit(qr.X-w-15,y),fit(x,viewport.GetBottom()-h),fit(x,viewport.Y),
        fit(viewport.X,y),fit(viewport.GetRight()-w,y)};
    Box fallback{};
    for(auto b:choices) {
        if(std::any_of(reserved.begin(),reserved.end(),[&](Box r){return r.IntersectsWith(b);}))continue;
        if(!b.IntersectsWith(qr))return b;
        if(fallback.IsEmptyArea())fallback=b;
    }
    return fallback;
}

Pt along(Pt p,Pt to,float distance) {
    const float dx=to.X-p.X,dy=to.Y-p.Y;
    const float t=std::min(.3f,distance/std::max(1.f,std::hypot(dx,dy)));
    return {p.X+t*dx,p.Y+t*dy};
}
}

void App::clearCodes() {
    scanner.reset();
    codes.clear();
    qrChoice=-1;qrUrl.clear();
    scanning=false;scanRegion={};
    hits.erase(std::remove_if(hits.begin(),hits.end(),[](const Hit& h){return h.id>=QrCopy;}),hits.end());
    if(hover>=QrCopy)hover=None;
}

void App::scanCodes() {
    if(!source || scrolling || mode==Mode::Home)return;
    const bool live=mode==Mode::Preview;
    const RECT region=live?cameraZoom::crop(*source,lens):crop;
    if(!EqualRect(&region,&scanRegion))clearCodes();
    scanRegion=region;
    if(!live) {scanning=true;note.clear();}
    scanner.submit(hwnd,QR_READY,source,region,live);
}

void App::receiveCodes() {
    std::vector<qr::Code> next;
    if(!scanner.take(next) || scrolling || !source || mode==Mode::Home)return;
    if(mode==Mode::Preview) {
        // Keep the target of a tap stable. The worker tracks each symbol.
        if(pressed>=QrItem0)return;
        if(next.empty() && codes.empty())return;
    } else {
        if(!scanning || !EqualRect(&scanRegion,&crop))return;
        scanning=false;
        if(next.empty())notify(L"当前范围内未识别到二维码");
    }
    codes=std::move(next);
    // A tall screenshot can be scrolled well past the first match.
    if(mode==Mode::Editor && !overlay && zoomed && !codes.empty()) {
        auto center=[&](const qr::Code& code) {
            Pt p{whole.X+(code.corners[0].x+code.corners[2].x)*ratio*.5f,
                 whole.Y+(code.corners[0].y+code.corners[2].y)*ratio*.5f};
            if(mirrored)p.X=visible.X+visible.GetRight()-p.X;
            return p;
        };
        if(std::none_of(codes.begin(),codes.end(),[&](const qr::Code& code){return area.Contains(center(code));})) {
            auto p=center(codes.front());
            pan.X+=area.X+area.Width/2-p.X;
            pan.Y+=area.Y+area.Height/2-p.Y;
            updateView();
        }
    }
    refresh();
}

void App::copyCode(size_t index) {
    if(index>=codes.size() || pendingExit || scrolling)return;
#ifdef LUMI_TEST
    lastQrCopy=codes[index].text;
#else
    if(!copyText(hwnd,codes[index].text)) {notify(L"暂时无法写入剪贴板，请重试",true);return;}
#endif
    notify(L"已复制二维码完整内容");
}

void App::chooseCode(int index) {
    qrChoice=index>=0 && size_t(index)<codes.size()?index:-1;
    qrUrl=qrChoice>=0?webAddress(codes[qrChoice].text):L"";
    hits.erase(std::remove_if(hits.begin(),hits.end(),[](const Hit& h){return h.id>=QrCopy;}),hits.end());
    showTip=false;hover=None;
    KillTimer(hwnd,TIMER_TIP);
    refresh();
}

void App::codeAction(int id) {
    if(pendingExit || scrolling || palette.active() || textInput.active() || drag!=Drag::Idle)return;
    if(id>=QrItem0) {
        const int n=id-QrItem0;
        if(size_t(n)>=codes.size())return;
        if(mode==Mode::Preview)copyCode(n);
        else if(mode==Mode::Editor)chooseCode(qrChoice==n?-1:n);
        return;
    }
    if(mode!=Mode::Editor || qrChoice<0 || size_t(qrChoice)>=codes.size())return;
    if(id==QrCopy) {
        copyCode(qrChoice);
        chooseCode(-1);
    } else if(id==QrOpen && !qrUrl.empty()) {
        const auto url=qrUrl;
        chooseCode(-1);
#ifdef LUMI_TEST
        lastQrOpen=url;
#else
        // Let the browser come forward without discarding the topmost editor.
        ShowWindow(hwnd,SW_MINIMIZE);
        if(INT_PTR(ShellExecuteW(hwnd,L"open",url.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32) {
            activate();
            notify(L"无法打开浏览器，请复制网址后重试",true);
        }
#endif
    }
}

void App::drawCodes(Canvas& c,Box image,Box viewport) {
    if(pendingExit || textInput.active() || IsRectEmpty(&scanRegion))return;
    if(scanning) {
        Box badge{viewport.X+(viewport.Width-166)/2,viewport.Y+18,166,36};
        c.box(badge,11,opacity(c.theme.inverse,239));
        c.icon(Glyph::Qr,badge.X+21,badge.Y+18,17,c.theme.light);
        c.text(L"正在识别二维码…",{badge.X+39,badge.Y,122,36},13,white);
    }
    if(codes.empty())return;
    const float sx=image.Width/(scanRegion.right-scanRegion.left);
    const float sy=image.Height/(scanRegion.bottom-scanRegion.top);
    std::vector<Box> reserved;
    if(overlay)reserved.push_back(pad(barBox,-5));
    if(mode==Mode::Preview)reserved.push_back({16,77,132,38});
    if(longImage && !scrollTrack.IsEmptyArea())reserved.push_back(scrollTrack);
    std::vector<Hit> targets;
    // Draw the active card last. A code underneath a card must never intercept
    // taps intended for the card's buttons.
    for(size_t pass=0;pass<codes.size();++pass) {
        const size_t i=qrChoice<0 || pass<size_t(qrChoice)?pass:
            pass+1==codes.size()?size_t(qrChoice):pass+1;
        const bool expanded=qrChoice==int(i);
        const int id=QrItem0+int(i);
        const auto& code=codes[i];
        Pt points[4];
        float l=image.GetRight(),r=image.X,t=image.GetBottom(),b=image.Y;
        for(int k=0;k<4;++k) {
            const auto v=code.corners[k];
            const float dx=(v.x-scanRegion.left)*sx;
            points[k]={mirrored?image.GetRight()-dx:image.X+dx,image.Y+(v.y-scanRegion.top)*sy};
            l=std::min(l,points[k].X); r=std::max(r,points[k].X);
            t=std::min(t,points[k].Y); b=std::max(b,points[k].Y);
        }
        const Box box{l,t,r-l,b-t};
        Box view=viewport;
        if(overlay && !view.Contains((l+r)/2,(t+b)/2)) {
            POINT at=physical({(l+r)/2,(t+b)/2});
            at.x+=desktop.left;at.y+=desktop.top;
            MONITORINFO info{sizeof(info)};
            if(GetMonitorInfoW(MonitorFromPoint(at,MONITOR_DEFAULTTONEAREST),&info)) {
                const RECT m=info.rcMonitor;
                view={(m.left-desktop.left)/scale,(m.top-desktop.top)/scale,
                    (m.right-m.left)/scale,(m.bottom-m.top)/scale};
            }
        }
        if(!box.IntersectsWith(view))continue;
        const auto saved=c.g.Save();
        c.g.SetClip(view,Gdiplus::CombineModeIntersect);
        if(overlay)c.g.ExcludeClip(barBox);
        const Box card=qrChoice<0 || expanded?placeCard(box,view,reserved,expanded):Box{};
        if(mode==Mode::Editor) {
            auto target=box;
            target.Intersect(view);
            targets.push_back({target,id,L""});
        }
        const auto accent=c.theme.highlight;
        if(!card.IsEmptyArea() && !card.IntersectsWith(box)) {
            const float x=std::clamp((l+r)/2,card.X,card.GetRight());
            const float y=std::clamp((t+b)/2,card.Y,card.GetBottom());
            Pt stem{std::clamp(x,l,r),std::clamp(y,t,b)};
            c.path({stem,{x,y}},opacity(c.theme.inverse,175),3);
            c.path({stem,{x,y}},accent,1.5f);
        }
        for(int k=0;k<4;++k) {
            const auto p=points[k];
            const auto a=along(p,points[(k+3)%4],18),z=along(p,points[(k+1)%4],18);
            c.path({a,p,z},opacity(c.theme.inverse,204),5.2f);
            c.path({a,p,z},accent,2.8f);
        }
        if(!card.IsEmptyArea()) {
            reserved.push_back(pad(card,-5));
            const bool live=mode==Mode::Preview;
            Box shadow=card;shadow.Y+=3;
            for(int j=1;j<=5;++j)c.box(pad(shadow,-float(j)),12.f+j,0x0c06261f);
            c.box(card,12,hover==id && !expanded?c.theme.faint:0xfcffffff,c.theme.outline);
            const float x=card.X+14,y=card.Y,w=card.Width-60;
            auto label=qr::summary(code.text);
            if(expanded && !qrUrl.empty() && qr::type(code.text)==L"网址") {
                const size_t end=qrUrl.find_first_of(L"/?#",qrUrl.find(L"://")+3);
                label=qrUrl.substr(0,end);
                if(end!=qrUrl.npos && end+1<qrUrl.size())label+=L"/…";
            }
            c.text(label,{x,y+5,w,25},14,c.theme.text,true);
            c.icon(Glyph::Qr,x+7,y+41,14,c.theme.ink);
            c.text(qr::type(code.text),{x+20,y+29,w-20,23},12,c.theme.secondary);
            c.box({card.GetRight()-40,y+13,32,32},9,c.theme.soft);
            c.icon(live?Glyph::Copy:expanded?Glyph::Close:Glyph::Next,card.GetRight()-24,y+29,17,c.theme.ink);
            if(expanded) {
                auto action=[&](int key,float left,float width,Glyph glyph,const wchar_t* caption,bool primary) {
                    const Box button{left,y+59,width,37};
                    c.link(key,button);
                    const auto fg=primary?c.theme.onAccent:c.theme.ink;
                    c.box(button,9,primary?(hover==key?c.theme.hover:c.theme.accent):
                        (hover==key?c.theme.softHover:c.theme.soft),primary?c.theme.outline:0);
                    const float cx=left+width/2;
                    if(width>108)c.icon(glyph,cx-7.f*float(wcslen(caption))-4,y+77.5f,17,fg);
                    c.text(caption,{left+(width>108?20.f:0),y+59,width-(width>108?20.f:0),37},13,fg,true,1);
                };
                const float width=qrUrl.empty()?card.Width-20:(card.Width-28)/2;
                action(QrCopy,card.X+10,width,Glyph::Copy,L"复制内容",true);
                if(!qrUrl.empty())action(QrOpen,card.X+18+width,width,Glyph::Arrow,L"浏览器打开",false);
            }
            c.link(id,card,live?L"复制二维码完整内容":expanded?L"":L"点击查看操作");
        }
        c.g.Restore(saved);
    }
    hits.insert(hits.end(),targets.begin(),targets.end());
}
