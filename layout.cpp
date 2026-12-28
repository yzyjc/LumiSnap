#include "app.h"
#include "camera_zoom.h"

using namespace ui;
using std::wstring;
using std::to_wstring;
using I=Glyph;
namespace {
void action(Canvas& c,int id,Box b,I icon,const wchar_t* label,bool primary=false,const wchar_t* tip=nullptr) {
    c.link(id,b,tip?tip:L"");
    const bool hot=c.hover==id;
    c.box(b,9,primary?(hot?c.theme.hover:c.theme.accent):(hot?c.theme.faint:white),
        primary?(c.theme.onAccent==white?0:c.theme.outline):c.theme.line);
    auto color=primary?c.theme.onAccent:c.theme.text;
    float center=b.X+b.Width/2;
    c.icon(icon,center-20,b.Y+b.Height/2,18,color);
    c.text(label,{center-6,b.Y,40,b.Height},14,color,true,1);
}
void rule(Canvas& c,float x,float y,float h) { c.path({{x,y},{x,y+h}},c.theme.line,1); }
void div(Canvas& c,float x,float y,float width) { c.path({{x,y},{x+width,y}},c.theme.line,1); }
Box inBounds(Pt a,Pt b) {
    return {std::min(a.X,b.X),std::min(a.Y,b.Y),std::abs(b.X-a.X),std::abs(b.Y-a.Y)};
}
}
void App::render(Canvas& c) {
    c.theme=themeFor(palette.active() && palette.forTheme ? palette.color:prefs.themeColor);
    if(!overlay)c.g.Clear(mode==Mode::Home ? c.theme.surface : white);
    if(overlay)drawOverlay(c);
    else if(mode==Mode::Home) home(c);
    else if(mode==Mode::Preview) preview(c);
    else editor(c);
    if(mode==Mode::Editor && !pendingExit && !scrolling && !textInput.active())drawLoupe(c);
    if(pendingExit)drawPrompt(c);
    else if(!scrolling)status(c);
    if(textInput.active() && !palette.active())drawTextInput(c);
    if(palette.active())drawPalette(c);
    if(!maximized && !overlay) c.box({.5f,.5f,c.w-1,c.h-1},0,0,opacity(c.theme.muted,48));
}

void App::drawPrompt(Canvas& c) {
    c.hits.clear();
    c.box({0,0,c.w,c.h},0,0x65202020);
    const bool retake=pendingExit==Retake, quit=pendingExit==Power;
    const wchar_t* heading=retake?L"重新拍照？":quit?L"退出拾光？":L"结束编辑？";
    const wstring description=wstring(retake?L"重拍后，":quit?L"退出后，":L"关闭后，")+
        (photo?L"未保存的照片和标注将无法恢复。":L"未保存的截图和标注将无法恢复。");
    const wchar_t* discard=retake?L"放弃并重拍":quit?L"放弃并退出":L"放弃并关闭";
    const Box screen=overlay?monitorBox:Box{0,0,c.w,c.h};
    const float x=std::round(screen.X+(screen.Width-408)/2),y=std::round(screen.Y+(screen.Height-184)/2);
    const Box card{x,y,408,184};
    Box shadow=card;
    shadow.Y+=6;
    for(int i=1;i<=14;i++)c.box(pad(shadow,-float(i)),18.f+i,0x04051f1c);
    c.box(card,18,white,c.theme.line);
    c.box({x+24,y+22,38,38},11,c.theme.soft);
    c.icon(retake?I::Refresh:quit?I::Power:photo?I::Camera:I::Screen,x+43,y+41,22,c.theme.ink);
    c.text(heading,{x+74,y+20,257,42},19,c.theme.text,true);
    c.button(Dismiss,{x+358,y+17,33,33},I::Close,L"");
    c.text(description,{x+25,y+68,358,30},14,c.theme.secondary);
    const Box left{x+24,y+118,174,42},right{x+210,y+118,174,42};
    c.link(Discard,left);
    c.link(KeepEditing,right);
    if(keyboardFocus)c.box(pad(dialogFocus==Discard?left:right,-3),13,0,
        dialogFocus==Discard?0xffdf8f82:c.theme.focus,1.7f);
    const bool danger=hover==Discard;
    c.box(left,10,danger?(pressed==Discard?0xfff8dbd5:0xfffdf0ed):white,
         danger?0xffefb7ae:c.theme.line);
    c.text(discard,left,14,0xffb24034,true,1);
    c.box(right,10,hover==KeepEditing?(pressed==KeepEditing?c.theme.pressed:c.theme.hover):c.theme.accent,c.theme.outline);
    c.icon(I::Pen,right.X+51,right.Y+21,17,c.theme.onAccent);
    c.text(L"继续编辑",{right.X+67,right.Y,85,42},14,c.theme.onAccent,true);
}

void App::home(Canvas& c) {
    c.icon(I::Logo,45,42,40,c.theme.ink);
    c.text(L"拾光",{77,20,64,41},23,c.theme.text,true);
    c.text(L"LumiSnap",{137,23,98,40},16,c.theme.secondary,false,0,true);
    const bool ok=bound[0]&&(!cameraPresent || bound[1])&&tray;
    c.dot(335,43,3.6f,ok?0xff18a375:0xffef9c38);
    c.text(!tray?L"托盘未连接":ok?L"托盘运行中":L"热键冲突",{347,24,88,37},13,c.theme.secondary);
    c.button(Close,{438,24,35,35},I::Close,L"收起到托盘");
    const int actions=cameraPresent?2:1;
    const float extra=cameraPresent?0.f:56.f;
    for(int i=0;i<actions;++i) {
        const float x=i?256.f:24.f;
        const int id=i?ui::Camera:Screen;
        const bool hot=hover==id;
        const Box card{x,82,cameraPresent?216.f:448.f,116+extra};
        const auto fg=i?c.theme.ink:c.theme.onAccent;
        c.link(id,card);
        c.box(card,17,i?(hot?c.theme.softHover:c.theme.soft):(hot?c.theme.hover:c.theme.accent),
              !i && fg!=white?c.theme.outline:0);
        auto saved=c.g.Save();
        Gdiplus::GraphicsPath clip;
        clip.AddRectangle(Box{x,82,card.Width,card.Height-18});
        clip.AddRectangle(Box{x,card.GetBottom()-18,card.Width-20,18});
        clip.SetFillMode(Gdiplus::FillModeWinding);
        c.g.SetClip(&clip);
        const auto line=opacity(fg,i?35:44);
        for(int j=0;j<4;++j)c.dot(card.GetRight()-4,card.GetBottom(),32.f+extra+j*11,0,line,1.2f);
        c.g.Restore(saved);
        c.icon(i?I::Camera:I::Screen,x+35,115+extra/2,29,!i && fg==white?c.theme.light:fg);
        c.icon(I::Arrow,card.GetRight()-31,112,19,fg);
        c.text(i?L"打开相机":L"截取屏幕",{x+21,144+extra/2,153,39},20,fg,true);
    }
    c.text(L"全局快捷键",{26,211+extra,134,32},14,c.theme.text,true);
    if(hint.empty()) c.text(recording>=0?L"按 Esc 取消录入":L"点击键位即可修改",{157,211+extra,312,32},12.8f,c.theme.secondary,false,2);
    else c.text(hint,{140,210+extra,330,33},12.6f,red,false,2);
    c.box({24,250+extra,448,112-extra},15,white,c.theme.line);
    if(cameraPresent)div(c,44,306,408);
    for(int i=0;i<actions;i++) {
        float y=250.f+extra+i*56;
        bool listenNow=recording==i;
        c.icon(i?I::Camera:I::Screen,55,y+28,20,c.theme.secondary);
        c.text(i?L"相机":L"截图",{78,y,77,56},15,c.theme.text);
        if(!bound[i] && !listenNow) c.text(L"已占用",{133,y,66,56},12,red);
        const wstring label=listenNow?L"请按下组合键":prefs.hotkey[i].display();
        float width=std::clamp(float(label.size())*7.7f+29,135.f,243.f);
        Box r{452-width,y+11,width,34};
        c.link(Hot0+i,{29,y+1,438,54});
        bool hot=hover==Hot0+i;
        c.box(r,8,(listenNow||hot)?c.theme.soft:c.theme.surface,listenNow?c.theme.ink:c.theme.line);
        c.text(label,r,14,listenNow?c.theme.ink:c.theme.text,true,1,!listenNow);
    }
    c.box({24,377,448,242},15,white,c.theme.line);
    c.icon(I::Power,55,415,20,c.theme.secondary);
    c.text(L"开机自启动",{78,388,224,28},15,c.theme.text,true);
    c.text(startup==Autostart::Relocated?L"自启指向另一份拾光，打开即可切换到当前目录":
        startup==Autostart::Other?L"同名启动项无法识别，已保留原文件":
        startup==Autostart::Unavailable?L"当前用户的启动文件夹不可用":L"仅开启时在 Windows 启动文件夹创建快捷方式",
        {78,414,315,26},12.3f,c.theme.secondary);
    bool on=startup==Autostart::On;
    c.link(Start,{28,380,440,70});
    c.box({407,403,45,24},12,on?(hover==Start?c.theme.hover:c.theme.accent):(hover==Start?0xffadb5b7:0xffcad0d1),
          on && c.theme.onAccent!=white?c.theme.outline:0);
    c.dot(on?440.f:419.f,415,9,on?c.theme.onAccent:white);
    div(c,44,453,408);
    c.icon(I::FloatingBar,55,478,21,c.theme.secondary);
    c.text(L"悬浮条",{78,462,95,32},15,c.theme.text,true);
    const int selected=BarAlways+int(prefs.edgeMode);
    const wchar_t* info=selected==BarOff?(cameraPresent?L"可从托盘打开截图和相机":L"可从托盘打开截图"):
        selected==BarAlways?L"拖动可移位，靠近屏幕两侧自动吸附":
        selected==BarTablet?(tabletMode?L"当前为平板形态，忽略外接键盘":L"当前非平板形态，悬浮条已隐藏"):
        keyboardState==keyboard::State::Present?L"已检测到键盘或接收器，悬浮条已隐藏":
        keyboardState==keyboard::State::Absent?L"未检测到键盘，拖动可移位":L"键盘状态未知，暂时显示悬浮条";
    c.text(info,{158,462,294,32},12.3f,c.theme.secondary,false,2);
    c.box({44,499,408,38},10,c.theme.faint);
    const wchar_t* options[]={L"始终显示",L"无键盘时",L"平板形态",L"关闭"};
    const wchar_t* tips[]={L"可自由拖动，靠近两侧吸附",L"检测到键盘接口时自动隐藏",L"跟随 Windows 平板形态，忽略外接键盘",L"隐藏悬浮条，保留托盘入口"};
    for(int i=0;i<4;i++) {
        const int id=BarAlways+i;
        Box b{44.f+i*102,499,102,38};
        c.link(id,b,tips[i]);
        if(selected==id)c.box(pad(b,2),8,white,c.theme.outline);
        else if(hover==id)c.box(pad(b,2),8,c.theme.soft);
        c.text(options[i],b,13.5f,selected==id?c.theme.ink:c.theme.secondary,selected==id,1);
    }
    div(c,44,550,408);
    c.dot(55,584,9,0,c.theme.secondary,1.6f);
    c.dot(55,580,2,c.theme.secondary);
    c.dot(51.5f,586,2,c.theme.secondary);
    c.dot(58.5f,586,2,c.theme.secondary);
    c.text(L"主题色",{78,561,76,25},15,c.theme.text,true);
    wchar_t hex[12]{};
    swprintf_s(hex,L"#%06X",c.theme.accent&0xffffffu);
    c.text(hex,{78,584,76,22},12.5f,c.theme.secondary,false,0,true);
    const wchar_t* names[]={L"墨绿 · 恢复默认",L"青绿",L"蓝色",L"紫色",L"玫红",L"橙色"};
    bool custom=true;
    for(int i=0;i<6;++i) {
        const float x=171.f+i*32;
        const Color color=themePresets[i];
        const bool checked=c.theme.accent==color;
        const int id=Theme0+i;
        swprintf_s(hex,L"#%06X",color&0xffffffu);
        c.link(id,{x-16,564,32,40},wstring(names[i])+L"   "+hex);
        if(checked) {
            c.dot(x,584,13.6f,0,c.theme.ink,1.7f);
            custom=false;
        }
        c.dot(x,584,hover==id?11.6f:10.5f,color);
        if(checked)c.icon(I::Check,x,584,14,c.theme.onAccent);
    }
    const Box pick{355,566,97,36};
    c.link(ThemePick,pick,L"选择主题色或输入色号");
    c.box(pick,9,hover==ThemePick?c.theme.softHover:custom?c.theme.soft:c.theme.faint);
    if(custom)c.dot(374,584,8,c.theme.accent,c.theme.outline);
    else c.icon(I::Pen,374,584,16,c.theme.ink);
    c.text(L"自定义",{390,566,59,36},14,c.theme.ink,true);
    const Box phone{222,641,146,42};
    c.link(BindPhone,phone,L"扫码配对或管理无线摄像头");
    c.box(phone,11,hover==BindPhone?c.theme.softHover:c.theme.soft);
    c.icon(I::Qr,249,662,20,c.theme.ink);
    c.text(L"绑定手机",{267,641,92,42},15,c.theme.ink,true,1);
    c.link(Folder,{24,634,188,57});
    if(hover==Folder) c.box({24,634,188,57},10,c.theme.faint);
    c.icon(I::Folder,48,662,22,c.theme.ink);
    c.text(L"打开图片文件夹",{69,637,143,27},14,c.theme.ink,true);
    c.text(L".\\Captures",{69,659,143,26},13,c.theme.secondary,false,0,true);
    c.link(Power,{385,642,86,40});
    if(hover==Power)c.box({385,642,86,40},10,0xfffbe9e4);
    c.text(L"退出程序",{385,642,86,40},13,hover==Power?red:c.theme.secondary,false,1);
}

void App::preview(Canvas& c) {
    if(frameReady) {
        frameReady=false;
        source=camera.latest();
        if(source)scanCodes();
        else clearCodes();
        if(!source && (drag==Drag::Lens || drag==Drag::Pinch || pressed==Shot || pressed==FloatingShot))abortDrag();
    }
    const float w=c.w,h=c.h;
    const auto error=camera.error(), name=camera.name();
    c.icon(I::Camera,33,31,24,c.theme.ink);
    c.text(L"相机",{55,8,68,46},17,c.theme.text,true);
    const bool showModes=infrared || camera.hasInfrared();
    c.text(infrared && name.empty()?L"红外摄像头":name,{109,8,showModes?w/2-199:w-445,46},14,c.theme.secondary);
    if(showModes) {
        const Box modes{w/2-72,11,144,40};
        c.box(modes,12,c.theme.faint);
        for(int i=0;i<2;++i) {
            const bool ir=i==1,chosen=ir==infrared;
            const int id=ir?InfraredMode:ColorMode;
            Box b{modes.X+72*i,modes.Y,72,modes.Height};
            c.link(id,b,ir?L"使用摄像头提供的红外灰度画面":L"使用普通彩色摄像头");
            if(chosen || hover==id)c.box(pad(b,3),9,chosen?c.theme.accent:c.theme.soft,chosen?c.theme.outline:0);
            c.text(ir?L"红外":L"彩色",b,14,chosen?c.theme.onAccent:c.theme.secondary,chosen,1);
        }
    }
    if(source)c.text(to_wstring(source->width)+L" × "+to_wstring(source->height),
                     {w-324,8,94,46},13,c.theme.secondary,false,2,true);
    if(cameraPresent && camera.count()>1) {
        Box b{w-216,13,112,36};
        c.link(Switch,b);
        c.box(b,9,hover==Switch?c.theme.soft:c.theme.faint);
        c.icon(I::Switch,b.X+21,31,18,c.theme.ink);
        c.text(L"切换设备",{b.X+39,13,70,36},14,c.theme.ink);
    }
    c.button(Expand,{w-90,13,35,35},maximized?I::Restore:I::Expand,L"调整窗口");
    c.button(Close,{w-48,13,35,35},I::Close,L"关闭摄像头  Esc");
    const float bottom=h-98;
    area={0,62,w,bottom-62};
    c.box(area,0,c.theme.inverse);
    const float cy=(62+bottom)/2;
    if(source) {
        float k=std::min(w/source->width,(bottom-62)/source->height);
        float fw=source->width*k,fh=source->height*k;
        const RECT view=cameraZoom::crop(*source,lens);
        const Box image{(w-fw)/2,cy-fh/2,fw,fh};
        c.frame(*source,image,false,&view);
        const bool held=infrared && camera.holding();
        c.box({20,81,held?124.f:87.f,30},15,opacity(c.theme.inverse,220));
        c.dot(36,96,4,held?gold:0xff60e4aa);
        c.text(held?L"已保留上一帧":L"预览中",{48,81,held?92.f:55.f,30},13,white);
        const bool moving=drag==Drag::Shutter;
        const bool floating=!externalShutter() && (moving || (prefs.shutterX>=0 && prefs.shutterY>=0));
        const Pt center=floatingCenter();
        const float x=center.X,y=center.Y;
        if(floating && qrChoice<0)
            c.link(FloatingShot,{x-35,y-35,70,70},L"轻点拍照，拖动移位，拖回底部快门收起");
        drawCodes(c,image,area);
        if(floating && qrChoice<0) {
            c.dot(x,y+2,35,0x40000000);
            c.dot(x,y,32,opacity(c.theme.inverse,130),white,2.5f);
            c.dot(x,y,hover==FloatingShot || moving?27.f:25.f,opacity(c.theme.accent,232));
            c.icon(I::Camera,x,y,25,c.theme.onAccent);
        }
        if(moving) {
            const bool dock=dockingShutter();
            c.dot(w/2,bottom+49,40,c.theme.soft,c.theme.ink,dock?3.f:1.f);
            c.box({w/2-78,bottom-47,156,32},12,opacity(c.theme.inverse,230));
            c.text(dock?L"松手收起":L"拖回底部快门收起",{w/2-78,bottom-47,156,32},13,white,true,1);
        }
    } else {
        c.icon(I::Camera,w/2,cy-48,43,c.theme.light);
        c.text(error.empty()?(infrared?L"正在等待有效红外画面…":L"正在连接摄像头…"):error,
               {20,cy-10,w-40,38},17,white,false,1);
        if(!error.empty()) action(c,Retry,{w/2-50,cy+47,100,38},I::Refresh,L"重试");
    }
    const float bx=w/2, by=bottom+49;
    lensTrack={};
    if(source) {
        c.link(Shot,{bx-38,by-38,76,76},L"轻点拍照，可拖到取景区或窗口外");
        const float left=std::max(22.f,bx/2-154);
        Box value{left,by-20,66,40};
        c.link(LensReset,value,L"恢复 1 倍取景");
        c.box(value,11,hover==LensReset?c.theme.softHover:c.theme.soft);
        wchar_t label[16];
        swprintf_s(label,L"%.1f×",lens);
        c.text(label,value,15,c.theme.ink,true,1,true);
        c.button(LensMinus,{left+76,by-21,42,42},I::Minus,L"缩小取景",false,lens>1);
        lensTrack={left+129,by-2,140,4};
        c.link(LensSlider,{lensTrack.X-11,by-23,lensTrack.Width+22,46},L"拖动变焦，也可双指缩放或滚动滚轮");
        const float thumb=lensTrack.X+lensTrack.Width*(lens-1)/(cameraZoom::maxZoom-1);
        c.box(lensTrack,2,c.theme.line);
        if(thumb>lensTrack.X)c.box({lensTrack.X,by-2,thumb-lensTrack.X,4},2,c.theme.ink);
        if(hover==LensSlider || drag==Drag::Lens)c.dot(thumb,by,15,opacity(c.theme.ink,32));
        c.dot(thumb,by,9,white,c.theme.ink,2.6f);
        c.button(LensPlus,{left+280,by-21,42,42},I::Plus,L"放大取景",false,lens<cameraZoom::maxZoom);
    }
    c.dot(bx,by,32,0,source?c.theme.ink:c.theme.line,2.7f);
    c.dot(bx,by,hover==Shot?27.f:25.f,source?c.theme.accent:c.theme.line);
    c.icon(I::Camera,bx,by,25,source?c.theme.onAccent:white);
    const float right=bx*1.5f-97;
    if(source)c.button(RotateCamera,{right+222,by-23,46,46},I::Refresh,L"顺时针旋转画面 90°");
    c.box({right,by-14,46,28},7,c.theme.surface,c.theme.line);
    c.text(L"空格",{right,by-14,46,28},13,c.theme.secondary,false,1);
    c.text(L"拍照",{right+55,by-17,44,34},14,c.theme.secondary);
    c.box({right+111,by-14,42,28},7,c.theme.surface,c.theme.line);
    c.text(L"Esc",{right+111,by-14,42,28},13,c.theme.secondary,false,1,true);
    c.text(L"退出",{right+162,by-17,44,34},14,c.theme.secondary);
}

void App::fit() { factor=1; pan={}; zoomed=handMode=fingerDraw=false; }
void App::zoom(float value,Pt center) {
    if(drag!=Drag::Idle || !source || ratio<=0) return;
    zoomFrom(value,factor,pan,center,center);
}
void App::zoomFrom(float value,float startZoom,Pt startPan,Pt from,Pt to) {
    value=std::clamp(value,1.f,32.f);
    if(value<=1.001f) fit();
    else {
        const float step=value/startZoom;
        pan.X=startPan.X*step+(from.X-area.X-area.Width/2)*(1-step)+to.X-from.X;
        pan.Y=startPan.Y*step+(from.Y-area.Y-area.Height/2)*(1-step)+to.Y-from.Y;
        factor=value;
        zoomed=true;
    }
    updateView();
    refresh();
}
void App::setView(float w,float h) {
    area={0,64,w,h-140};
    updateView();
}
void App::updateView() {
    if(!source || area.IsEmptyArea() || IsRectEmpty(&crop))return;
    const float w=area.Width;
    const float cw=float(crop.right-crop.left),ch=float(crop.bottom-crop.top);
    const float byWidth=std::min((area.Width-40)/cw,1.f/scale);
    const float base=std::min(byWidth,(area.Height-36)/ch);
    if(openAtTop) {
        openAtTop=false;
        const float initial=horizontal?std::min((area.Height-36)/ch,1.f/scale):byWidth;
        factor=std::clamp(initial/base,1.f,32.f);
        zoomed=factor>1.001f;
        if(horizontal)pan.X=cw*initial;
        else pan.Y=ch*initial;
    }
    ratio=base*factor;
    const float fw=cw*ratio,fh=ch*ratio;
    const float mx=(fw-area.Width)/2+20,my=(fh-area.Height)/2+18;
    // Small selections can still fit after zooming. Allow moving them to
    // either edge, and keep larger images covering the viewport as usual.
    const float limitX=zoomed?std::abs(mx):0,limitY=zoomed?std::abs(my):0;
    pan.X=std::clamp(pan.X,-limitX,limitX);
    pan.Y=std::clamp(pan.Y,-limitY,limitY);
    visible={area.X+(area.Width-fw)/2+pan.X,area.Y+(area.Height-fh)/2+pan.Y,fw,fh};
    whole={visible.X-crop.left*ratio,visible.Y-crop.top*ratio,source->width*ratio,source->height*ratio};
    scrollTrack=scrollThumb={};
    if(longImage && horizontal && mx>.1f) {
        const float track=area.Width-20;
        const float thumb=std::max(24.f,track*area.Width/(visible.Width+40));
        const float t=(mx-pan.X)/(2*mx);
        scrollTrack={10,area.GetBottom()-18,track,17};
        scrollThumb={10+t*(track-thumb),scrollTrack.Y,thumb,17};
    } else if(longImage && !horizontal && my>.1f) {
        const float track=area.Height-20;
        const float thumb=std::max(24.f,track*area.Height/(visible.Height+36));
        const float t=(my-pan.Y)/(2*my);
        scrollTrack={w-18,area.Y+10,17,track};
        scrollThumb={w-18,scrollTrack.Y+t*(track-thumb),17,thumb};
    }
}
void App::editor(Canvas& c) {
    const float w=c.w,h=c.h;
    setView(w,h);
    c.box(area,0,0xffededed);
    auto state=c.g.Save();
    c.g.SetClip(area);
    for(int i=1;i<=5;i++) c.box({visible.X-i,visible.Y-i/2.f,visible.Width+2*i,visible.Height+2*i},i*1.f,0x08173833);
    c.g.SetClip(visible,Gdiplus::CombineModeIntersect);
    // Reflect both layers around the crop centre. The crop handles and
    // toolbar stay in screen coordinates, even when zoomed and panned.
    const auto layers=c.g.Save();
    if(mirrored) {
        c.g.TranslateTransform(visible.X+visible.GetRight(),0);
        c.g.ScaleTransform(-1,1);
    }
    // Avoid rebuilding both high-quality caches at intermediate zoom levels.
    const bool resizing=wheelZoom || drag==Drag::Pinch || (drag==Drag::Pan && fingers.distance>0);
    int pw=int(std::round(whole.Width*scale)),ph=int(std::round(whole.Height*scale));
    if(resizing)c.frame(*source,whole,true);
    else if(pw>0 && ph>0 && pw<source->width && ph<source->height && uint64_t(pw)*ph<=6000000) {
        if(thumbnail.width!=pw || thumbnail.height!=ph) {
            thumbnail.width=pw;
            thumbnail.height=ph;
            thumbnail.pixels.resize(size_t(pw)*ph);
            Gdiplus::Bitmap target(pw,ph,pw*4,PixelFormat32bppRGB,reinterpret_cast<BYTE*>(thumbnail.pixels.data()));
            Gdiplus::Bitmap image(source->width,source->height,source->width*4,PixelFormat32bppRGB,
                reinterpret_cast<BYTE*>(const_cast<uint32_t*>(source->pixels.data())));
            Gdiplus::Graphics filter(&target);
            filter.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            filter.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
            filter.DrawImage(&image,0,0,pw,ph);
        }
        c.frame(thumbnail,whole,true);
    } else c.frame(*source,whole,true);
    ink.paint(c.g,whole,resizing);
    if(tool==SelectTool && !handMode)ink.paintSelection(c.g,whole,c.theme.ink);
    c.g.Restore(layers);
    if(drag==Drag::Crop) {
        const auto r=inBounds(anchor,cursor);
        c.g.ExcludeClip(r);
        c.box(visible,0,0x741c1c1c);
        c.g.SetClip(area);
        c.box(r,0,0,white,1.8f);
        c.box(pad(r,2),0,0,c.theme.ink,1.f);
    }
    c.g.Restore(state);
    if(drag!=Drag::Crop && drag!=Drag::Ink)drawCodes(c,visible,area);
    if(!scrollTrack.IsEmptyArea() && horizontal) {
        c.box({scrollTrack.X,scrollTrack.Y+6,scrollTrack.Width,5},2.5f,opacity(c.theme.ink,25));
        c.box({scrollThumb.X,scrollThumb.Y+6,scrollThumb.Width,5},2.5f,drag==Drag::Scrollbar?c.theme.ink:opacity(c.theme.ink,153));
    } else if(!scrollTrack.IsEmptyArea()) {
        c.box({w-12,scrollTrack.Y,5,scrollTrack.Height},2.5f,opacity(c.theme.ink,25));
        c.box({w-12,scrollThumb.Y,5,scrollThumb.Height},2.5f,drag==Drag::Scrollbar?c.theme.ink:opacity(c.theme.ink,153));
    }
    div(c,0,64,w);div(c,0,h-76,w);
    c.icon(photo?I::Camera:longImage?(horizontal?I::WideShot:I::LongShot):I::Screen,32,32,24,c.theme.ink);
    c.text(photo?L"照片":longImage?L"长截图":L"屏幕截图",{53,10,92,44},17,c.theme.text,true);
    const bool compact=photo && w<930;
    float x=photo?(compact?96.f:106.f):144.f;
    c.text(to_wstring(crop.right-crop.left)+L" × "+to_wstring(crop.bottom-crop.top),
        {x,10,compact?98.f:111.f,44},13.5f,c.theme.secondary,false,0,true);
    if(photo) {
        Box b{compact?198.f:217.f,14,compact?72.f:76.f,36};
        if(cameraPresent) {
            c.link(Retake,b,L"重新打开相机");
            c.box(b,9,hover==Retake?c.theme.soft:c.theme.faint);
            c.icon(I::Refresh,b.X+17,32,17,c.theme.ink);c.text(L"重拍",{b.X+32,14,41,36},14,c.theme.ink);
            b.X=b.GetRight()+(compact?6:8);
        }
        c.link(Mirror,b,mirrored?L"恢复原方向   M":L"左右镜像   M");
        c.box(b,9,mirrored?c.theme.soft:hover==Mirror?c.theme.softHover:c.theme.faint,mirrored?c.theme.ink:0);
        c.icon(I::Mirror,b.X+17,32,19,c.theme.ink);
        c.text(L"镜像",{b.X+32,14,40,36},14,c.theme.ink,mirrored);
    }
    x=w/2-75;
    c.button(Minus,{x,15,34,34},I::Minus,L"缩小",false,zoomed);
    c.link(Fit,{x+38,14,74,36},L"适应窗口  Ctrl + 0");
    if(hover==Fit)c.box({x+38,14,74,36},9,c.theme.faint);
    c.text(to_wstring(int(std::round(ratio*scale*100)))+L"%",{x+38,14,74,36},14,c.theme.ink,true,1,true);
    c.button(Plus,{x+116,15,34,34},I::Plus,L"放大",false,factor<32);
    action(c,Copy,{w-332,13,92,38},I::Copy,L"复制",false,L"复制到剪贴板   Ctrl + C");
    action(c,Save,{w-231,13,92,38},I::Save,L"保存",true,L"保存为 PNG   Ctrl + S");
    c.button(Minimize,{w-127,14,35,35},I::Minimize,L"最小化");
    c.button(Expand,{w-88,14,35,35},maximized?I::Restore:I::Expand,L"调整窗口");
    c.button(Close,{w-49,14,35,35},I::Close,L"结束编辑  Esc");
    constexpr float stripWidth=1007;
    const float s=std::min(1.f,(w-20)/stripWidth);
    const float left=(w-stripWidth*s)/2,top=h-38;
    const auto first=c.hits.size();
    const auto strip=c.g.Save();
    c.g.TranslateTransform(left,top);
    c.g.ScaleTransform(s,s);
    const float y=0;
    x=0;
    c.button(Hand,{x,y-20,40,40},I::Hand,handMode?L"返回上一个标注工具  H":L"拖动画布  H",handMode,zoomed);
    x+=43;
    c.button(SelectTool,{x,y-20,40,40},I::SelectTool,L"选择标注  V  ·  拖动移动，拖角缩放",!handMode && tool==SelectTool);
    x+=43;
    const I glyphs[]={I::Pen,I::Line,I::Rectangle,I::Ellipse,I::Eraser,I::Crop};
    const wchar_t* labels[]={L"画笔  B  ·  停笔识别图形",L"直线  D  ·  Shift 锁定角度",L"矩形  R  ·  Shift 正方形",L"椭圆  O  ·  Shift 正圆",L"橡皮  E",L"拖动裁剪  X"};
    for(int i=0;i<6;i++,x+=43)
        c.button(ui::Pen+i,{x,y-20,40,40},glyphs[i],labels[i],!handMode && tool==ui::Pen+i);
    c.button(TextTool,{x,y-20,40,40},I::Text,L"插入文字   T",!handMode && tool==TextTool);
    x+=43;
    bool cropped=!EqualRect(&crop,&editBounds);
    c.button(Reset,{x,y-19,37,38},I::Reset,L"取消裁剪",false,cropped);
    x+=51;rule(c,x,y-13,26);x+=14;
    for(int i=0;i<7;++i)c.swatch(i,x+15+i*29,y,10,prefs.customColor,i==prefs.color);
    x+=204;
    x+=14;rule(c,x,y-13,26);x+=16;
    for(int i=0;i<3;i++,x+=36) {
        const wchar_t* tip[]={L"细线   2 px",L"中线   5 px",L"粗线   10 px"};
        const bool type=tool==TextTool && !handMode;
        c.link(Size0+i,{x,y-17,34,34},type?L"字号   "+to_wstring(int(textSizes[i]))+L" px":tip[i]);
        if(i==prefs.thickness || hover==Size0+i)c.box({x,y-17,34,34},9,i==prefs.thickness?c.theme.soft:c.theme.faint);
        if(type)c.text(L"A",{x,y-17,34,34},12.f+4*i,c.theme.text,true,1,true);
        else c.dot(x+17,y,sizes[i]/2+1.2f,c.theme.text);
    }
    x+=14;rule(c,x,y-13,26);x+=16;
    c.button(Undo,{x,y-20,40,40},I::Undo,L"撤销   Ctrl + Z",false,ink.canUndo());
    c.button(Redo,{x+43,y-20,40,40},I::Redo,L"重做   Ctrl + Y",false,ink.canRedo());
    c.button(Clear,{x+86,y-20,40,40},I::Delete,L"清空标注",false,ink.canUndo());
    c.button(ScanQr,{x+129,y-20,40,40},I::Qr,
        codes.empty()?L"识别二维码   Q":L"隐藏识别结果   Q",scanning || !codes.empty());
    c.g.Restore(strip);
    for(size_t i=first;i<c.hits.size();++i) {
        auto& b=c.hits[i].box;
        b={left+b.X*s,top+b.Y*s,b.Width*s,b.Height*s};
    }
}
void App::status(Canvas& c) {
    if(!note.empty()) {
        float width=std::min(c.w-38,std::max(163.f,32.f+float(note.size())*14));
        Box b{(c.w-width)/2,mode==Mode::Home?c.h-80:80,width,40};
        if(overlay) {
            b.Width=std::min(width,monitorBox.Width-24);
            b.X=monitorBox.X+(monitorBox.Width-b.Width)/2;b.Y=monitorBox.Y+83;
        }
        c.box(b,12,warning?0xffa93d31:opacity(c.theme.inverse,245));
        c.text(note,pad(b,3),13.5f,white,false,1);
    } else if(showTip && hover && !pressed && drag==Drag::Idle) {
        for(auto& item:hits) if(item.id==hover && !item.tip.empty()) {
            float width=std::min(c.w-10,25.f+float(item.tip.size())*12.5f);
            auto r=item.box;
            Box b{std::clamp(r.X+r.Width/2-width/2,5.f,c.w-width-5),r.Y>c.h/2?r.Y-42:r.GetBottom()+9,width,32};
            c.box(b,8,opacity(c.theme.inverse,245));
            c.text(item.tip,b,13,white,false,1);
            break;
        }
    }
}
