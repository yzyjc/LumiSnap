#include "app.h"
#include <array>

using namespace ui;
namespace {
constexpr int cols=21,rows=13;
constexpr int midX=cols/2,midY=rows/2;
constexpr float clearance=22;
}

App::Loupe App::loupeAt(Pt at) const {
    // Keep every source pixel on an integral screen-pixel grid at any DPI.
    const auto bounds=overlay?monitorBox:area;
    const POINT p=physical(at),lo=physical({bounds.X,bounds.Y}),
                hi=physical({bounds.GetRight(),bounds.GetBottom()});
    const LONG border=std::lround(7*scale),pad=std::lround(5*scale);
    const LONG footer=std::lround(32*scale),gap=std::lround(clearance*scale);
    const LONG cell=std::min({std::lround(8*scale),(hi.x-lo.x-2*border-2*pad)/cols,
                              (hi.y-lo.y-2*border-pad-footer)/rows});
    if(cell<3)return {};
    const LONG w=cols*cell+2*pad,h=rows*cell+pad+footer;

    // Prefer the outside of a growing selection. Flip independently on each
    // axis near screen edges, keeping the entire panel on this monitor.
    const bool sizing=(overlay && picker.revealed()) || drag==Drag::Crop;
    const auto side=[](LONG v,LONG low,LONG high,LONG size,LONG gapPx,bool before) {
        const LONG a=v-gapPx-size,b=v+gapPx;
        if(a>=low && (before || b+size>high))return std::min(a,high-size);
        return std::clamp(b,low,high-size);
    };
    const LONG x=side(p.x,lo.x+border,hi.x-border,w,gap,sizing &&
        (overlay?at.X<visible.X+visible.Width/2:at.X<anchor.X));
    const LONG y=side(p.y,lo.y+border,hi.y-border,h,gap,sizing &&
        (overlay?at.Y<visible.Y+visible.Height/2:at.Y<anchor.Y));
    const RECT panel{x,y,x+w,y+h};
    if(PtInRect(&panel,p))return {};
    return {panel,{x+pad,y+pad,x+pad+cols*cell,y+pad+rows*cell},int(cell)};
}

void App::refreshLoupe(Pt previous) {
    if(!hwnd)return;
    for(const auto& p:{previous,cursor}) {
        auto r=loupeAt(p).panel;
        if(IsRectEmpty(&r))continue;
        const int halo=int(std::ceil(8*scale));
        InflateRect(&r,halo,halo);
        InvalidateRect(hwnd,&r,FALSE);
    }
}

void App::drawLoupe(Canvas& c) {
    if(!source)return;
    if(overlay) {
        if(picker.locked() && !picker.selecting())return;
    } else {
        if(tool!=Crop || handMode || space || (drag!=Drag::Idle && drag!=Drag::Crop))return;
        if(drag!=Drag::Crop && (!area.Contains(cursor) || !visible.Contains(cursor) ||
            scrollTrack.Contains(cursor)))return;
    }
    const auto layout=loupeAt(cursor);
    if(!layout.cell)return;

    // Sample the original frame before compositing ink, selection handles and
    // the dimmed desktop. The loupe itself never enters a captured image.
    RECT bounds{0,0,source->width,source->height},selection{};
    POINT focus{},label{};
    if(overlay) {
        focus=picker.focusPixel(physical(cursor));
        label={focus.x+desktop.left,focus.y+desktop.top};
        if(picker.revealed())selection=crop;
    } else {
        bounds=crop;
        const auto at=world(cursor);
        focus={mirrored?LONG(std::ceil(at.X))-1:LONG(std::floor(at.X)),LONG(std::floor(at.Y))};
        if(drag==Drag::Crop) {
            selection=cropPreview();
            const auto start=world(anchor);
            if(selection.right>selection.left)focus.x=at.X<start.X?selection.left:selection.right-1;
            if(selection.bottom>selection.top)focus.y=at.Y<start.Y?selection.top:selection.bottom-1;
        }
        focus.x=std::clamp(focus.x,bounds.left,bounds.right-1);
        focus.y=std::clamp(focus.y,bounds.top,bounds.bottom-1);
        label={mirrored?bounds.right-1-focus.x:focus.x-bounds.left,focus.y-bounds.top};
    }
    const bool mark=!IsRectEmpty(&selection);
    std::array<uint32_t,cols*rows> pixels{};
    for(int row=0;row<rows;++row)for(int col=0;col<cols;++col) {
        const POINT q{focus.x+(mirrored?midX-col:col-midX),focus.y+row-midY};
        uint32_t rgb=((row+col)&1)?0xff494949:0xff3e3e3e;
        if(PtInRect(&bounds,q)) {
            rgb=source->pixels[size_t(q.y)*source->width+q.x];
            if(mark && (row!=midY || col!=midX) && !PtInRect(&selection,q))
                rgb=0xff000000u|((rgb&0xfefefeu)>>1);
        }
        pixels[row*cols+col]=rgb;
    }

    const auto& r=layout.panel;
    const auto& image=layout.image;
    const float cell=float(layout.cell),x=float(image.left),y=float(image.top);
    const float w=cols*cell,h=rows*cell,cx=x+midX*cell,cy=y+midY*cell;
    const auto saved=c.g.Save();
    c.g.ScaleTransform(1/scale,1/scale);
    const Box panel{float(r.left),float(r.top),float(r.right-r.left),float(r.bottom-r.top)};
    for(int i=1;i<=4;i++) {
        auto shadow=pad(panel,-i*scale);
        shadow.Y+=scale*2;
        c.box(shadow,(10+i)*scale,0x1407110f);
    }
    c.box(panel,10*scale,c.theme.inverse,c.theme.light,1);
    Gdiplus::Bitmap map(cols,rows,cols*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(pixels.data()));
    c.g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
    c.g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    c.g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
    c.g.DrawImage(&map,Box{x,y,w,h},0.f,0.f,float(cols),float(rows),Gdiplus::UnitPixel);
    c.g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeDefault);
    for(int i=1;i<cols;i++)c.path({{x+i*cell,y},{x+i*cell,y+h-1}},0x30000000,1);
    for(int i=1;i<rows;i++)c.path({{x,y+i*cell},{x+w-1,y+i*cell}},0x30000000,1);

    // A two-tone reticle stays legible over both white and black. Leave the
    // target and adjacent pixels unobstructed for checking 1px boundaries.
    const float mx=cx+std::floor(cell/2),my=cy+std::floor(cell/2);
    auto cross=[&](uint32_t color,float stroke){
        c.path({{x,my},{cx-cell,my}},color,stroke);
        c.path({{cx+2*cell,my},{x+w-1,my}},color,stroke);
        c.path({{mx,y},{mx,cy-cell}},color,stroke);
        c.path({{mx,cy+2*cell},{mx,y+h-1}},color,stroke);
        c.box({cx,cy,cell,cell},0,0,color,stroke);
    };
    cross(opacity(c.theme.inverse,214),3);
    cross(c.theme.highlight,1);
    c.g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const float ty=y+h,th=float(r.bottom)-ty;
    c.dot(x+12*scale,ty+th/2,6*scale,pixels[midY*cols+midX],0xc0ffffff,1);
    const float tx=x+26*scale,tw=(w-26*scale)/2;
    auto coordinate=[&](float left,const wchar_t* axis,LONG value) {
        c.text(axis,{left,ty,13*scale,th},11.5f*scale,c.theme.light,true,0,true);
        c.text(std::to_wstring(value),{left+14*scale,ty,tw-14*scale,th},13*scale,white,true,0,true);
    };
    coordinate(tx,L"X",label.x);
    coordinate(tx+tw,L"Y",label.y);
    c.g.Restore(saved);
}
