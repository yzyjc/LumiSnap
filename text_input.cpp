#include "app.h"
#include <commctrl.h>

#pragma comment(lib,"comctl32.lib")

namespace {
using ui::Box;
using ui::Pt;

LRESULT CALLBACK editProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
    auto& app=*reinterpret_cast<App*>(data);
    if (msg==WM_IME_STARTCOMPOSITION) app.textInput.composing=true;
    if (msg==WM_IME_ENDCOMPOSITION) app.textInput.composing=false;
    if (msg==WM_KEYDOWN && !app.textInput.composing) {
        // While the IME is open Enter and Escape belong to its candidate list.
        if (w==VK_ESCAPE || (w==VK_RETURN && !(GetKeyState(VK_SHIFT)&0x8000))) {
            SendMessageW(app.hwnd,WM_KEYDOWN,w,l);
            return 0;
        }
        if (w=='A' && (GetKeyState(VK_CONTROL)&0x8000)) {
            SendMessageW(h,EM_SETSEL,0,-1);
            return 0;
        }
    }
    if (msg==WM_CHAR && w==1) return 0;
    return DefSubclassProc(h,msg,w,l);
}

Ink::Label currentLabel(const App& app) {
    const auto h=app.textInput.edit;
    std::wstring text(GetWindowTextLengthW(h)+1,L'\0');
    text.resize(GetWindowTextW(h,text.data(),int(text.size())));
    return Ink::layoutLabel(std::move(text),ui::inkColor(app.prefs.color,app.prefs.customColor),
        ui::textSizes[app.prefs.thickness],app.textInput.origin,app.crop,app.mirrored);
}

Pt insertion(const App& app) {
    const auto at=app.textInput.origin;
    const float x=app.whole.X+at.X*app.ratio;
    return {app.mirrored ? app.visible.X+app.visible.GetRight()-x : x,app.whole.Y+at.Y*app.ratio};
}

// Keep the native edit control (IME, paste, touch keyboard) alongside the
// actual label. Its size does not depend on the current canvas magnification.
void positionInput(App& app) {
    auto& input=app.textInput;
    const auto origin=insertion(app);
    const auto view=ui::pad(app.overlay?app.monitorBox:app.area,8);
    const float width=std::clamp(view.Width,232.f,370.f), height=158;
    const auto bound=[](float v,float lo,float hi) { return std::clamp(v,lo,std::max(lo,hi)); };
    const float x=bound(origin.X-16,view.X,view.GetRight()-width);
    const float above=origin.Y-height-12,below=origin.Y+std::min(90.f,64*app.ratio)+10;
    const bool avoidBar=app.overlay && !app.barHidden;
    auto fits=[&](float y) {
        return y>=view.Y && y+height<=view.GetBottom() &&
               !(avoidBar && app.barBox.IntersectsWith(Box(x,y,width,height)));
    };
    float y=above;
    if (!fits(above)) {
        if (fits(below)) y=below;
        else if (below+height<=view.GetBottom() || above<view.Y)
            y=bound(below,view.Y,view.GetBottom()-height);
    }
    input.panel={x,y,width,height};
    const int fontHeight=std::max(1,int(std::lround(17*app.scale)));
    if (input.fontHeight!=fontHeight) {
        HFONT font=CreateFontW(-fontHeight,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
        if (font) {
            SendMessageW(input.edit,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
            if (input.font) DeleteObject(input.font);
            input.font=font;
            input.fontHeight=fontHeight;
        }
    }
    const auto a=app.physical({x+22,y+45}), b=app.physical({x+width-22,y+99});
    const RECT r{a.x,a.y,b.x,b.y};
    if (!EqualRect(&input.bounds,&r)) {
        input.bounds=r;
        SetWindowPos(input.edit,nullptr,a.x,a.y,b.x-a.x,b.y-a.y,SWP_NOACTIVATE|SWP_NOZORDER);
    }
}
}

void App::beginText(ui::Pt p) {
    if (textInput.active() || !source || mode!=Mode::Editor || pendingExit || scrolling) return;
    if (crop.right-crop.left<10 || crop.bottom-crop.top<12) {
        notify(L"选区太小，请扩大选区再插入文字",true);
        return;
    }
    textInput.origin=world(p);
    auto h=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,
                           0,0,1,1,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!h || !SetWindowSubclass(h,editProc,1,reinterpret_cast<DWORD_PTR>(this))) {
        if (h) DestroyWindow(h);
        notify(L"无法打开文字输入框",true);
        return;
    }
    textInput.edit=h;
    SendMessageW(h,EM_SETLIMITTEXT,1024,0);
    note.clear();
    showTip=space=false;
    hover=0;
    positionInput(*this);
    ShowWindow(h,SW_SHOWNOACTIVATE);
    SetFocus(h);
    refresh();
}

void App::endText(bool commit) {
    auto& input=textInput;
    if (!input.active()) return;
    if (commit && source && ink.addLabel(currentLabel(*this))) dirty=true;
    const bool focus=GetFocus()==input.edit;
    RemoveWindowSubclass(input.edit,editProc,1);
    DestroyWindow(input.edit);
    if (input.font) DeleteObject(input.font);
    input={};
    hits.erase(std::remove_if(hits.begin(),hits.end(),[](const ui::Hit& h){
        return h.id==ui::TextAccept || h.id==ui::TextCancel;
    }),hits.end());
    hover=0;
    showTip=false;
    if (focus && IsWindowVisible(hwnd)) SetFocus(hwnd);
    refresh();
}

void App::drawTextInput(ui::Canvas& c) {
    using namespace ui;
    if (!textInput.active()) return;
    const auto label=currentLabel(*this);
    const auto state=c.g.Save();
    c.g.SetClip(area,Gdiplus::CombineModeIntersect);
    c.g.SetClip(visible,Gdiplus::CombineModeIntersect);
    if (overlay && !barHidden) c.g.ExcludeClip(barBox);
    if (label.value.empty()) {
        const auto at=insertion(*this);
        c.dot(at.X,at.Y,4.5f,inkColor(prefs.color,prefs.customColor),white,1.8f);
    } else {
        if (mirrored) {
            c.g.TranslateTransform(visible.X+visible.GetRight(),0);
            c.g.ScaleTransform(-1,1);
        }
        c.g.TranslateTransform(whole.X,whole.Y);
        c.g.ScaleTransform(ratio,ratio);
        Ink::drawLabel(c.g,label);
    }
    c.g.Restore(state);
    positionInput(*this);
    const auto b=textInput.panel;
    const float x=b.X,y=b.Y,right=b.GetRight();
    Box shadow=b;
    shadow.Y+=3;
    for (int i=1;i<=8;++i) c.box(pad(shadow,-float(i)),14.f+i,0x0a05221c);
    c.box(b,14,white,c.theme.line);
    c.dot(x+22,y+20,6,inkColor(prefs.color,prefs.customColor),prefs.color>=5?0xffb0bebb:0);
    c.text(L"文字",{x+36,y+4,42,32},14,c.theme.text,true);
    const int size=int(label.value.empty()?textSizes[prefs.thickness]:label.size);
    c.text(std::to_wstring(size)+L" px",{x+76,y+4,66,32},13,c.theme.secondary,false,0,true);
    if (b.Width>=285) c.text(L"Shift + Enter 换行",{right-158,y+4,143,32},12.5f,c.theme.secondary,false,2);
    c.box({x+12,y+37,b.Width-24,68},8,white,c.theme.focus,1.4f);
    // Also paint the text in the offscreen test surface, which has no child windows.
#ifdef LUMI_TEST
    c.text(label.value,{x+22,y+45,b.Width-44,26},17,c.theme.text);
#endif
    const Box cancel{right-176,y+113,76,34}, accept{right-92,y+113,80,34};
    c.box(cancel,8,hover==TextCancel?c.theme.faint:white,c.theme.line);
    c.text(L"取消",cancel,14,c.theme.secondary,false,1);
    c.box(accept,8,hover==TextAccept?c.theme.hover:c.theme.accent,c.theme.outline);
    c.icon(Glyph::Check,accept.X+19,accept.Y+17,17,c.theme.onAccent);
    c.text(L"确定",{accept.X+34,accept.Y,40,34},14,c.theme.onAccent,true);
    c.hits.insert(c.hits.begin(),{{cancel,TextCancel,{}},{accept,TextAccept,{}}});
}
