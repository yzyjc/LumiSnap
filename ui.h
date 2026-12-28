#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <initializer_list>
#include <cmath>
#include <algorithm>
#include "frame.h"

namespace ui {
using Box = Gdiplus::RectF;
using Pt = Gdiplus::PointF;
using Color = uint32_t;
constexpr Color pine = 0xff12584e, dark = 0xff153731, dim = 0xff57716d, mute = 0xff738884,
    mint = 0xffdff4ec, white = 0xffffffff, bg = 0xfff5f8f7, edge = 0xffe1eae7, gold = 0xffffcf64,
    red = 0xffcc473b, pale = 0xffedf3f1;
constexpr Color inks[] = {0xffed483d,0xffffad18,0xff39c5bb,0xff3480f4,0xff182835,white};
constexpr Color themePresets[]={pine,0xff39c5bb,0xff3366d6,0xff8051c8,0xffca4678,0xffe78336};
// Only interface elements consume these colours. Pixel buffers, drawing
// tools and composited exports always retain their original ARGB values.
struct Theme {
    Color accent=pine, onAccent=white, hover=0xff136e5d, pressed=0xff0a473c;
    Color ink=pine, text=dark, secondary=dim, muted=mute;
    Color surface=bg, line=edge, faint=pale, soft=mint, softHover=0xffc4ebdf;
    Color outline=0xffb7d5cc, focus=0xff509d8c, highlight=0xff1cd89f;
    Color inverse=0xff153731, light=0xffa4e8ce;
};
Theme themeFor(Color accent);
constexpr Color opacity(Color color,unsigned alpha) {return (color&0xffffffu)|(alpha<<24);}
inline constexpr Color inkColor(int index,Color custom) {
    return index==6?custom:inks[index];
}
constexpr float sizes[] = {2.f,5.f,10.f};
enum class Glyph {
    Logo, Close, Screen, Camera, Arrow, Clock, Folder, Power, Keys, Check, Back, Next, Switch,
    Pen, Line, Rectangle, Ellipse, Eraser, Undo, Redo, Delete, Save, Copy, Crop, Reset, Plus, Minus,
    Expand, Restore, Refresh, Minimize, Fit, LongShot, Mirror, FloatingBar, Hand, Magnify, Text, Qr, WideShot, SelectTool
};

enum Id {
    None=0, Close, Screen, Camera, Hot0, Hot1, Start, Folder, Power, Shot, Switch, Retry, Retake,
    Pen, Line, Rectangle, Ellipse, Eraser, Crop, Reset, Undo, Redo, Clear, Save, Copy, Minus, Fit, Plus,
    Expand, Minimize, KeepEditing, Discard, Dismiss, BarHandle, LongShot, ScrollDone, ScrollCancel,
    Mirror, BarAlways, BarAuto, BarTablet, BarOff, Hand, Magnify, ColorMode, InfraredMode, Color0=50, Size0=60,
    Theme0=63, ThemePick=69,
    LensMinus=70, LensPlus, LensReset, LensSlider, FloatingShot,
    TextTool, TextAccept, TextCancel, ScanQr, CustomColor, WideShot, RotateCamera, SelectTool, BindPhone, QrCopy=100, QrOpen, QrItem0
};
struct Hit { Box box; int id; std::wstring tip; };
struct Canvas {
    Gdiplus::Graphics& g;
    std::vector<Hit>& hits;
    int hover;
    float w,h;
    Theme theme;
    Canvas(Gdiplus::Graphics& graphics,std::vector<Hit>& buttons,int hot,int width,int height,float scale);
    void path(std::initializer_list<Pt> pts, Color c, float width=1.7f);
    void box(Box r,float radius,Color fill,Color outline=0,float stroke=1);
    void dot(float x,float y,float r,Color fill,Color line=0,float stroke=1);
    void text(const std::wstring& s,Box r,float size,Color color, bool bold=false, int align=0, bool latin=false);
    void icon(Glyph ico,float cx,float cy,float size,Color c);
    void button(int id,Box r,Glyph ico,const wchar_t* tip,bool selected=false,bool enabled=true);
    void swatch(int index,float x,float y,float radius,Color custom,bool selected);
    void link(int id,Box r,const std::wstring& tip=L"");
    void frame(const Frame& image,Box dest,bool precise=false,const RECT* region=nullptr);
};
inline Box pad(Box x,float inset) { x.Inflate(-inset,-inset); return x; }
}
