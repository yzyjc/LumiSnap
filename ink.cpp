#include "ink.h"
#include <algorithm>
#include <cmath>
#include <utility>

#pragma comment(lib, "gdiplus.lib")

namespace {
// Multiply two packed bytes in parallel by n / 255, rounding to nearest.
uint32_t pairScale(uint32_t pair, uint32_t n) {
    constexpr uint32_t mask = 0x00ff00ff;
    const uint32_t t = (pair & mask) * n + 0x00800080;
    return ((t + ((t >> 8) & mask)) >> 8) & mask;
}

uint32_t scale(uint32_t c, uint32_t n) {
    return pairScale(c, n) | (pairScale(c >> 8, n) << 8);
}

float radiusFor(Tool tool, float size, float pressure) {
    return size * .5f * (tool == Tool::Pen ? std::clamp(pressure, .18f, 1.f) : 1.f);
}

const Gdiplus::FontFamily* labelFace(const Gdiplus::FontFamily& family) {
    return family.GetLastStatus()==Gdiplus::Ok ? &family : Gdiplus::FontFamily::GenericSansSerif();
}
}

Ink::Label Ink::layoutLabel(std::wstring text, uint32_t color, float size,
                            Gdiplus::PointF origin, RECT crop, bool mirrored) {
    using namespace Gdiplus;
    const auto end=text.find_last_not_of(L" \t\r\n\u3000");
    if (end==std::wstring::npos || IsRectEmpty(&crop)) return {};
    text.resize(end+1);
    const float w=float(crop.right-crop.left), h=float(crop.bottom-crop.top);
    // Measure in source pixels. Wrap long lines to the crop width, then
    // shift the entire block inward if the insertion point is near an edge.
    Bitmap probe(1,1,PixelFormat32bppPARGB);
    Graphics g(&probe);
    g.SetPageUnit(UnitPixel);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    FontFamily family(L"Microsoft YaHei UI");
    const auto face=labelFace(family);
    StringFormat format;
    format.SetTrimming(StringTrimmingNone);
    RectF measured;
    for (;;) {
        Font font(face,size,FontStyleBold,UnitPixel);
        // Zero height allows GDI+ to measure all lines, including explicit breaks.
        g.MeasureString(text.c_str(),-1,&font,RectF(0,0,w,0),&format,&measured);
        if (measured.Height<=h && measured.Width<=w) break;
        if (size<=4) break;
        size=std::max(4.f,std::floor(size*.85f));
    }
    const float width=std::min(w,std::ceil(measured.Width)+2);
    const float height=std::min(h,std::ceil(measured.Height)+2);
    const float x=std::clamp(std::round(origin.X)-(mirrored?width:0),
                             float(crop.left),float(crop.right)-width);
    const float y=std::clamp(std::round(origin.Y),float(crop.top),float(crop.bottom)-height);
    return {std::move(text),{x,y,width,height},size,color,mirrored};
}

void Ink::drawLabel(Gdiplus::Graphics& g,const Label& label) {
    using namespace Gdiplus;
    if (label.value.empty()) return;
    const auto state=g.Save();
    g.SetClip(label.rect,CombineModeIntersect);
    // The editor reflects the whole layer. Pre-reflect text inserted into
    // a mirrored photo to keep the reading direction seen while typing.
    if (label.mirrored) {
        g.TranslateTransform(label.rect.X+label.rect.GetRight(),0);
        g.ScaleTransform(-1,1);
    }
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    FontFamily family(L"Microsoft YaHei UI");
    Font font(labelFace(family),label.size,FontStyleBold,UnitPixel);
    StringFormat format;
    format.SetTrimming(StringTrimmingNone);
    SolidBrush brush(Color(label.color));
    g.DrawString(label.value.c_str(),-1,&font,label.rect,&format,&brush);
    g.Restore(state);
}

bool Ink::addLabel(Label label) {
    if (!width || !height || label.value.empty() || label.rect.IsEmptyArea()) return false;
    cancel();
    Stroke command;
    command.label=std::make_unique<Label>(std::move(label));
    replay(command);
    commit(std::move(command));
    return true;
}

void Ink::reset(int w, int h) {
    *this = Ink{};
    width = std::max(0, w);
    height = std::max(0, h);
}

void Ink::include(float x, float y, float radius) {
    // A Shift-constrained shape can extend past the image. Keep the visible
    // portion in the dirty rectangle even when one corner is fully outside.
    x = std::clamp(x, 0.f, float(width - 1));
    y = std::clamp(y, 0.f, float(height - 1));
    // Leave transparent padding for the interpolation filter at fractional zoom.
    radius += 2;
    const RECT r{std::max(0L, LONG(x - radius)), std::max(0L, LONG(y - radius)),
                 std::min(LONG(width), LONG(x + radius + 1)),
                 std::min(LONG(height), LONG(y + radius + 1))};
    UnionRect(&bounds, &bounds, &r);
    UnionRect(&damage, &damage, &r);
}

void Ink::segment(Point a, Point b, uint32_t color) {
    // Scan just the rows and columns covered by a round, tapered segment.
    // Transparent SourceCopy in GDI+ leaves hard edges. Applying the same
    // fractional coverage to destination alpha gives the eraser a soft edge.
    if (pixels.empty()) pixels.resize(size_t(width) * height);
    include(a.x, a.y, a.radius);
    include(b.x, b.y, b.radius);
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float invLength2 = 1.f / std::max(.000001f, dx * dx + dy * dy);
    const float reach = std::max(a.radius, b.radius) + .5f;
    const int top = std::max(0, int(std::min(a.y, b.y) - reach));
    const int bottom = std::min(height - 1, int(std::max(a.y, b.y) + reach));
    const auto unit = [](float v) { return std::clamp(v, 0.f, 1.f); };
    for (int y = top; y <= bottom; ++y) {
        const float py = y - a.y;
        const float x0 = dy ? a.x + dx * unit((py - reach) / dy) : a.x;
        const float x1 = dy ? a.x + dx * unit((py + reach) / dy) : b.x;
        const int left = std::max(0, int(std::min(x0, x1) - reach));
        const int right = std::min(width - 1, int(std::max(x0, x1) + reach));
        auto row = pixels.data() + size_t(y) * width;
        for (int x = left; x <= right; ++x) {
            const float px = x - a.x;
            const float t = unit((px * dx + py * dy) * invLength2);
            const float u = px - t * dx, v = py - t * dy;
            const float r = a.radius + t * (b.radius - a.radius);
            const float coverage = unit(r + .5f - std::sqrt(u * u + v * v));
            if (coverage <= 0.f) continue;
            const auto alpha = uint32_t(coverage * (color ? (color >> 24) : 255) + .5f);
            row[x] = scale(row[x], 255 - alpha) + (color ? scale(color | 0xff000000, alpha) : 0);
        }
    }
}

void Ink::drawShape(Gdiplus::Graphics& g, const Stroke& s) {
    const auto a = s.points.front(), b = s.points.back();
    const Gdiplus::RectF r(std::min(a.x,b.x), std::min(a.y,b.y),
                          std::abs(a.x-b.x), std::abs(a.y-b.y));
    Gdiplus::Pen pen(Gdiplus::Color(s.color), a.radius * 2);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeDefault);
    if (s.tool == Tool::Line) {
        pen.SetLineCap(Gdiplus::LineCapRound,Gdiplus::LineCapRound,Gdiplus::DashCapRound);
        g.DrawLine(&pen,a.x,a.y,b.x,b.y);
    } else if(s.tool==Tool::Triangle || (s.tool==Tool::Rect && s.replaces)) {
        Gdiplus::PointF corners[4];
        for(size_t i=0;i<s.points.size();++i)corners[i]={s.points[i].x,s.points[i].y};
        g.DrawPolygon(&pen,corners,int(s.points.size()));
    } else if (s.tool == Tool::Rect) g.DrawRectangle(&pen, r);
    else if(s.rotation!=0) {
        const auto state=g.Save();
        g.TranslateTransform((a.x+b.x)/2,(a.y+b.y)/2);
        g.RotateTransform(s.rotation);
        g.DrawEllipse(&pen,-r.Width/2,-r.Height/2,r.Width,r.Height);
        g.Restore(state);
    } else g.DrawEllipse(&pen, r);
}

void Ink::begin(Tool tool, uint32_t argb, float size, float x, float y, float pressure) {
    cancel();
    if (!width || !height || (tool == Tool::Eraser && IsRectEmpty(&bounds))) return;
    diameter = std::max(1.f, size);
    pending.tool = tool;
    pending.color = tool == Tool::Eraser ? 0 : argb;
    const Point p{x, y, radiusFor(tool, diameter, pressure)};
    pending.points.push_back(p);
    if (!pending.shape()) segment(p, p, pending.color);
}

void Ink::move(float x, float y, float pressure, bool constrain) {
    if (!active()) return;
    if (snapped.replaces) { adjustShape(x,y); return; }
    auto& points = pending.points;
    if (pending.shape()) {
        const Point a = points.front();
        if (constrain && pending.tool==Tool::Line) {
            const float dx=x-a.x,dy=y-a.y;
            constexpr float threshold=.41421356f; // tan(22.5 degrees)
            if (std::abs(dy)<=std::abs(dx)*threshold) y=a.y;
            else if (std::abs(dx)<=std::abs(dy)*threshold) x=a.x;
            else {
                const float side=(std::abs(dx)+std::abs(dy))*.5f;
                x=a.x+std::copysign(side,dx);
                y=a.y+std::copysign(side,dy);
            }
        } else if (constrain) {
            const float side = std::max(std::abs(x - a.x), std::abs(y - a.y));
            x = a.x + std::copysign(side, x - a.x);
            y = a.y + std::copysign(side, y - a.y);
        }
        points.resize(2);
        points.back() = {x, y, a.radius};
    } else {
        const Point a = points.back();
        if (a.x == x && a.y == y) return;
        const float radius = radiusFor(pending.tool, diameter, pressure);
        const Point b{x, y, a.radius + .55f * (radius - a.radius)};
        segment(a, b, pending.color);
        points.push_back(b);
    }
}

Tool Ink::snapShape(float tolerance) {
    if(!freehand() || snapped.replaces)return snapped.tool;
    const auto& raw=pending.points;
    if(raw.size()<2)return Tool::Pen;
    const float radius=diameter/2;
    auto point=[&](float x,float y){return Point{x,y,radius};};
    auto dist=[](Point a,Point b){return std::hypot(a.x-b.x,a.y-b.y);};
    auto deviation=[&](Point a,Point b,Point p) {
        const float x=b.x-a.x,y=b.y-a.y;
        float t=((p.x-a.x)*x+(p.y-a.y)*y)/std::max(.0001f,x*x+y*y);
        t=std::clamp(t,0.f,1.f);
        return dist(p,point(a.x+t*x,a.y+t*y));
    };
    auto accept=[&](Tool kind,std::initializer_list<Point> points,float rotation=0.f) {
        snapped.points=points;
        snapped.tool=kind;
        snapped.color=pending.color;
        snapped.rotation=rotation;
        snapped.replaces=true;
        std::copy(points.begin(),points.end(),fitStart);
        fitRotation=rotation;
        fitTolerance=tolerance;
        pivot=fitStart[0];
        if(kind!=Tool::Line) {
            pivot={};
            for(auto p:points){pivot.x+=p.x;pivot.y+=p.y;}
            pivot.x/=float(points.size());pivot.y/=float(points.size());
        }
        rebuild();
        return kind;
    };
    float length=0;
    for(size_t i=1;i<raw.size();++i)length+=dist(raw[i-1],raw[i]);
    const float gap=dist(raw.front(),raw.back());
    if(length<std::max(16.f,diameter*3))return Tool::Pen;
    if(gap>.88f*length) {
        for(auto p:raw)if(deviation(raw.front(),raw.back(),p)>std::max(1.6f,gap*.052f))return Tool::Pen;
        return accept(Tool::Line,{point(raw.front().x,raw.front().y),point(raw.back().x,raw.back().y)});
    }
    if(gap>.09f*length || raw.size()<4)return Tool::Pen;

    // Uniform arc length keeps slow corners and pen jitter from dominating the fit.
    constexpr int n=96;
    Point pts[n];
    size_t k=0;
    float travelled=0;
    double mx=0,my=0;
    for(int i=0;i<n;++i) {
        const float at=(length+gap)*i/n;
        while(k+1<raw.size() && travelled+dist(raw[k],raw[k+1])<at) {
            travelled+=dist(raw[k],raw[k+1]);++k;
        }
        auto a=raw[k],b=raw[(k+1)%raw.size()];
        float t=std::clamp((at-travelled)/std::max(.0001f,dist(a,b)),0.f,1.f);
        pts[i]=point(a.x+t*(b.x-a.x),a.y+t*(b.y-a.y));
        mx+=pts[i].x;my+=pts[i].y;
    }
    mx/=n;my/=n;
    float span=0,area=0;
    int corners[5]{};
    double xx=0,yy=0,xy=0;
    for(int i=0;i<n;++i) {
        auto a=pts[i],b=pts[(i+1)%n];
        const double x=a.x-mx,y=a.y-my;
        xx+=x*x;yy+=y*y;xy+=x*y;
        area+=float(x*(b.y-my)-y*(b.x-mx));
        for(int j=i+1;j<n;++j) {
            float d=dist(a,pts[j]);
            if(d>span){span=d;corners[0]=i;corners[1]=j;}
        }
    }
    if(span<std::max(16.f,diameter*2) || length>4.3f*span ||
       gap>.26f*span || std::abs(area)<.23f*span*span)return Tool::Pen;

    // Split the worst edge until the closed path has three or four straight sides.
    for(int count=2;count<=4;++count) {
        float worst=0,sum=0;
        int split=0;
        for(int j=0;j<count;++j) {
            const int start=corners[j],end=j+1<count?corners[j+1]:corners[0]+n;
            for(int i=start+1;i<end;++i) {
                float d=deviation(pts[start],pts[end%n],pts[i%n]);
                sum+=d*d;
                if(d>worst){worst=d;split=i%n;}
            }
        }
        if(count>=3 && worst<.078f*span && sum<n*.00145f*span*span) {
            auto a=pts[corners[0]],b=pts[corners[1]],c=pts[corners[2]];
            if(count==3 && std::min({dist(a,b),dist(b,c),dist(c,a)})>.22f*span)
                return accept(Tool::Triangle,{a,b,c});
            if(count==4) {
                auto d=pts[corners[3]];
                // Average opposite edges, then project the second axis onto the normal.
                float u=(b.x-a.x+c.x-d.x)/4,v=(b.y-a.y+c.y-d.y)/4;
                const float w=std::hypot(u,v);
                if(w<.085f*span)break;
                float h=((d.y-a.y+c.y-b.y)*u-(d.x-a.x+c.x-b.x)*v)/(4*w);
                const float x=(a.x+b.x+c.x+d.x)/4,y=(a.y+b.y+c.y+d.y)/4;
                const float dx=-v*h/w,dy=u*h/w;
                auto p=point(x-u-dx,y-v-dy),q=point(x+u-dx,y+v-dy);
                auto r=point(x+u+dx,y+v+dy),s=point(x-u+dx,y-v+dy);
                if(std::abs(h)>.085f*span &&
                   std::max({dist(p,a),dist(q,b),dist(r,c),dist(s,d)})<.088f*span)
                    return accept(Tool::Rect,{p,q,r,s});
            }
        }
        if(count==4 || worst==0)break;
        int j=count;
        while(j && corners[j-1]>split){corners[j]=corners[j-1];--j;}
        corners[j]=split;
    }
    // Principal axes allow a tilted ellipse. Measure error in unit-circle coordinates.
    if(raw.size()<10)return Tool::Pen;
    const float angle=float(.5*std::atan2(2*xy,xx-yy));
    const float co=std::cos(angle),si=std::sin(angle);
    float a=0,b=0;
    for(auto& p:pts) {
        const float x=float(p.x-mx),y=float(p.y-my);
        p=point(x*co+y*si,y*co-x*si);
        a=std::max(a,std::abs(p.x));b=std::max(b,std::abs(p.y));
    }
    if(b<std::max(6.f,a*.18f) || a<6)return Tool::Pen;
    const bool circle=std::min(a,b)>.84f*std::max(a,b);
    if(circle)a=b=(a+b)/2;
    float error=0;
    for(auto p:pts) {
        float e=std::hypot(p.x/a,p.y/b)-1;
        if(std::abs(e)>.25f)return Tool::Pen;
        error+=e*e;
    }
    if(error>n*.011f || std::abs(area)<5.0f*a*b)return Tool::Pen;
    return accept(circle?Tool::Circle:Tool::Ellipse,
        {point(float(mx)-a,float(my)-b),point(float(mx)+a,float(my)+b)},circle?0:angle*57.29578f);
}

void Ink::commit(Stroke&& s) {
    history.resize(cursor);
    history.push_back(std::move(s));
    ++cursor;
}

void Ink::end() {
    if (!active()) return;
    if(snapped.replaces) {
        replay(snapped);
        commit(std::move(pending));
        commit(std::move(snapped));
        pending={};snapped={};
        return;
    }
    if (pending.shape()) {
        const auto a = pending.points.front(), b = pending.points.back();
        const bool empty=pending.tool==Tool::Line ? (a.x==b.x && a.y==b.y) : (a.x==b.x || a.y==b.y);
        if (empty) { cancel(); return; }
        replay(pending);
    }
    commit(std::move(pending));
    pending = {};
}

void Ink::cancel() {
    deselect();
    if (!active()) return;
    if (!pending.shape() && !snapped.replaces) rebuild();
    pending = {};snapped={};
}

void Ink::adjustShape(float x,float y) {
    // Always transform the initial fit, never the last preview. Returning to
    // the hold point restores the exact geometry even after many rotations.
    const auto start=pending.points.back();
    auto& points=snapped.points;
    if(std::hypot(x-start.x,y-start.y)<=fitTolerance) {
        std::copy_n(fitStart,points.size(),points.begin());
        snapped.rotation=fitRotation;
        return;
    }
    if(snapped.tool==Tool::Line) {
        points[1]={x,y,fitStart[1].radius};
        return;
    }
    const float ax=start.x-pivot.x,ay=start.y-pivot.y;
    const float bx=x-pivot.x,by=y-pivot.y;
    const float initial=std::hypot(ax,ay),current=std::hypot(bx,by);
    if(initial<.001f)return;
    const float factor=std::max(current,1.f)/initial;
    const float dot=current<.001f?1.f:(ax*bx+ay*by)/(initial*current);
    const float cross=current<.001f?0.f:(ax*by-ay*bx)/(initial*current);
    const bool oval=snapped.tool==Tool::Ellipse || snapped.tool==Tool::Circle;
    // An ellipse stores an unrotated bounding box and a separate angle.
    if(snapped.tool==Tool::Ellipse)
        snapped.rotation=fitRotation+std::atan2(cross,dot)*57.29578f;
    const float u=oval?factor:factor*dot;
    const float v=oval?0.f:factor*cross;
    for(size_t i=0;i<points.size();++i) {
        const float dx=fitStart[i].x-pivot.x,dy=fitStart[i].y-pivot.y;
        points[i].x=pivot.x+u*dx-v*dy;
        points[i].y=pivot.y+v*dx+u*dy;
    }
}

Gdiplus::RectF Ink::extent(const Stroke& s) {
    if(s.label)return s.label->rect;
    const auto a=s.points.front(),b=s.points.back();
    if(s.rotation!=0) {
        const float angle=s.rotation*.017453293f,c=std::cos(angle),d=std::sin(angle);
        const float w=std::hypot((b.x-a.x)*c,(b.y-a.y)*d)+2*a.radius;
        const float h=std::hypot((b.x-a.x)*d,(b.y-a.y)*c)+2*a.radius;
        return {(a.x+b.x-w)/2,(a.y+b.y-h)/2,w,h};
    }
    float l=a.x,r=l,t=a.y,bottom=t;
    for(auto p:s.points) {
        l=std::min(l,p.x-p.radius);r=std::max(r,p.x+p.radius);
        t=std::min(t,p.y-p.radius);bottom=std::max(bottom,p.y+p.radius);
    }
    return {l,t,r-l,bottom-t};
}

// Prefer actual ink over the empty interior of enclosing shapes.
int Ink::hitStroke(const Stroke& s,Gdiplus::PointF p,float tolerance) {
    using namespace Gdiplus;
    auto box=extent(s);
    box.Inflate(tolerance,tolerance);
    if(!box.Contains(p))return 0;
    if(s.label)return 2;
    const auto a=s.points.front(),b=s.points.back();
    if(!s.shape() || s.tool==Tool::Line) {
        auto prev=a;
        for(auto q:s.points) {
            float dx=q.x-prev.x,dy=q.y-prev.y,x=p.X-prev.x,y=p.Y-prev.y;
            float t=std::clamp((x*dx+y*dy)/std::max(.000001f,dx*dx+dy*dy),0.f,1.f);
            if(std::hypot(x-t*dx,y-t*dy)<=tolerance+prev.radius+t*(q.radius-prev.radius))return 2;
            prev=q;
        }
        return 0;
    }
    GraphicsPath path;
    RectF rect(std::min(a.x,b.x),std::min(a.y,b.y),std::abs(a.x-b.x),std::abs(a.y-b.y));
    if(s.points.size()>2) {
        PointF corners[4];
        for(size_t i=0;i<s.points.size();++i)corners[i]={s.points[i].x,s.points[i].y};
        path.AddPolygon(corners,int(s.points.size()));
    } else if(s.tool==Tool::Rect)path.AddRectangle(rect);
    else {
        path.AddEllipse(rect);
        Matrix m;
        m.RotateAt(s.rotation,{(a.x+b.x)/2,(a.y+b.y)/2});
        path.Transform(&m);
    }
    Pen pen(Color(0xff000000),2*(a.radius+tolerance));
    return path.IsOutlineVisible(p,&pen)?2:path.IsVisible(p)?1:0;
}

void Ink::paintSelection(Gdiplus::Graphics& g,Gdiplus::RectF dest,uint32_t color) const {
    using namespace Gdiplus;
    if(!selected() || dest.IsEmptyArea())return;
    const auto box=extent(history[selection]);
    float z=dest.Width/width;
    RectF frame(dest.X+box.X*z,dest.Y+box.Y*z,box.Width*z,box.Height*z);
    frame.Inflate(5,5);
    const auto state=g.Save();
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    Pen halo(Color(0xe6ffffff),3.f),edge(Color(color),1.5f);
    SolidBrush white(Color(0xffffffff));
    g.DrawRectangle(&halo,frame);
    g.DrawRectangle(&edge,frame);
    for(float x:{frame.X,frame.GetRight()})for(float y:{frame.Y,frame.GetBottom()}) {
        g.FillEllipse(&white,x-4,y-4,8.f,8.f);
        g.DrawEllipse(&edge,x-4,y-4,8.f,8.f);
    }
    g.Restore(state);
}

bool Ink::pick(Gdiplus::PointF p,float ratio) {
    if(active() || ratio<=0)return false;
    finishEdit(false);
    press=p;editRatio=ratio;resizingObject=false;
    if(selected()) {
        auto box=extent(history[selection]);
        const float pad=5/ratio;
        const float touch=std::min(8.f,std::min(box.Width,box.Height)*ratio*.5f+4.f);
        for(float x:{box.X,box.GetRight()})for(float y:{box.Y,box.GetBottom()}) {
            const float hx=x+(x==box.X?-pad:pad),hy=y+(y==box.Y?-pad:pad);
            if(std::hypot(hx-p.X,hy-p.Y)*ratio<=touch) {
                fixed={x==box.X?box.GetRight():box.X,y==box.Y?box.GetBottom():box.Y};
                resizingObject=true;
                return true;
            }
        }
    }
    const size_t previous=selection;
    selection=none;
    for(size_t i=cursor;i>0;) {
        const auto& s=history[--i];
        if(s.clears())break;
        if(s.alternate || s.removed || (i+1<cursor && history[i+1].replaces))continue;
        if(s.tool==Tool::Eraser) {
            if(hitStroke(s,p,0))break;
            continue;
        }
        int hit=hitStroke(s,p,5/ratio);
        if(hit==2){selection=i;break;}
        if(hit && !selected())selection=i;
    }
    if(!selected() && previous<cursor && extent(history[previous]).Contains(p))selection=previous;
    return selected();
}

void Ink::startEdit() {
    auto& s=history[selection];
    original=std::make_unique<Stroke>();
    original->points=s.points;
    original->tool=s.tool;original->color=s.color;
    original->rotation=s.rotation;original->replaces=s.replaces;
    if(s.label)original->label=std::make_unique<Label>(*s.label);
}

void Ink::transform(Gdiplus::PointF p,RECT crop) {
    if(!selected())return;
    float dx=p.X-press.X,dy=p.Y-press.Y;
    if(std::hypot(dx,dy)*editRatio<2) {
        if(original)finishEdit(false);
        return;
    }
    if(!original)startEdit();
    auto& s=history[selection];
    auto r=extent(*original);
    float k=1;
    if(resizingObject) {
        // Project the drag onto the diagonal, excluding the visual handle padding.
        const float x=fixed.X==r.X?r.Width:-r.Width,y=fixed.Y==r.Y?r.Height:-r.Height;
        const float len=std::max(.001f,x*x+y*y);
        float maxX=((x>0?crop.right:crop.left)-fixed.X)/x;
        float maxY=((y>0?crop.bottom:crop.top)-fixed.Y)/y;
        float minK=std::min(1.f,2.f/std::max(r.Width,r.Height));
        if(s.label)minK=std::min(1.f,std::max(minK,4.f/original->label->size));
        k=std::clamp(1+(x*dx+y*dy)/len,minK,std::max(1.f,std::min(maxX,maxY)));
        dx=fixed.X*(1-k);dy=fixed.Y*(1-k);
    } else {
        auto limit=[](float delta,float lo,float hi) {
            return std::clamp(delta,std::min(0.f,lo),std::max(0.f,hi));
        };
        dx=limit(dx,crop.left-r.X,crop.right-r.GetRight());
        dy=limit(dy,crop.top-r.Y,crop.bottom-r.GetBottom());
    }
    changed=dx!=0 || dy!=0 || k!=1;
    if(s.label) {
        s.label->rect={r.X*k+dx,r.Y*k+dy,r.Width*k,r.Height*k};
        s.label->size=original->label->size*k;
    } else for(size_t i=0;i<s.points.size();++i) {
        auto q=original->points[i];
        s.points[i]={q.x*k+dx,q.y*k+dy,q.radius*k};
    }
    rebuild();
}

bool Ink::finishEdit(bool accept) {
    if(!original)return false;
    if(!accept || !changed) {
        history[selection]=std::move(*original);
        original.reset();
        if(changed)rebuild();
        changed=false;
        return false;
    }
    Stroke edit;
    edit.target=selection;
    edit.alternate=std::move(original);
    commit(std::move(edit));
    changed=false;
    return true;
}

void Ink::swapEdit(Stroke& edit) {
    if(edit.alternate)std::swap(history[edit.target],*edit.alternate);
}

void Ink::deselect() {
    finishEdit(false);
    selection=none;
}

bool Ink::deleteSelected() {
    if(!selected() || original)return false;
    startEdit();
    history[selection].removed=changed=true;
    finishEdit(true);
    selection=none;
    rebuild();
    return true;
}

void Ink::replay(const Stroke& s) {
    if(s.alternate || s.removed)return;
    if (s.clears()) {
        pixels.clear();
        scaled.clear();
        damage = bounds = {};
    } else if (s.label || s.shape()) {
        if (pixels.empty()) pixels.resize(size_t(width) * height);
        Gdiplus::Bitmap layer(width, height, width * 4, PixelFormat32bppPARGB,
                              reinterpret_cast<BYTE*>(pixels.data()));
        Gdiplus::Graphics g(&layer);
        if (s.label) {
            drawLabel(g,*s.label);
            const auto& r=s.label->rect;
            include(r.X,r.Y,0);
            include(r.GetRight(),r.GetBottom(),0);
        } else {
            drawShape(g, s);
            if(s.rotation!=0) {
                auto a=s.points.front(),b=s.points.back();
                include((a.x+b.x)/2,(a.y+b.y)/2,std::max(b.x-a.x,b.y-a.y)/2+a.radius);
            } else for (auto p : s.points) include(p.x, p.y, p.radius);
        }
    } else {
        Point previous = s.points.front();
        for (auto p : s.points) {
            segment(previous, p, s.color);
            previous = p;
        }
    }
}

void Ink::rebuild() {
    pixels.clear();
    scaled.clear();
    damage = bounds = {};
    size_t first = cursor;
    while (first && !history[first - 1].clears()) --first;
    // The raw stroke stays one undo step below the fitted shape.
    for (size_t i = first; i < cursor; ++i)
        if(i+1==cursor || !history[i+1].replaces)replay(history[i]);
}

void Ink::undo() {
    deselect();
    if (active()) { cancel(); return; }
    if (canUndo()) { swapEdit(history[--cursor]); rebuild(); }
}

void Ink::redo() {
    if (!active() && canRedo()) {
        deselect();
        auto& entry=history[cursor++];
        swapEdit(entry);
        if(entry.alternate || entry.replaces)rebuild();
        else replay(history[cursor-1]);
    }
}

void Ink::clear() {
    cancel();
    if (IsRectEmpty(&bounds)) return;
    commit({});
    replay(history.back());
}

void Ink::paintLayer(Gdiplus::Graphics& g, bool resizing) {
    using namespace Gdiplus;
    Bitmap layer(width, height, width * 4, PixelFormat32bppPARGB,
                 reinterpret_cast<BYTE*>(pixels.data()));
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    Matrix world;
    REAL m[6]{};
    g.GetTransform(&world);
    world.GetElements(m);
    const int w = int(width * std::abs(m[0]) + .5f), h = int(height * m[3] + .5f);
    // Export, 1:1, magnification and large canvases use the original layer.
    if (resizing || w <= 0 || h <= 0 || w >= width || h >= height || m[1] || m[2] ||
        size_t(w) * h > 4 * 1024 * 1024) {
        const Rect r(bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top);
        g.DrawImage(&layer, r, r.X, r.Y, r.Width, r.Height, UnitPixel);
        return;
    }

    // Refilter only the portion changed since the preceding screen paint.
    if (scaled.empty() || scaledW != w || scaledH != h) {
        scaledW = w;
        scaledH = h;
        scaled.assign(size_t(w) * h, 0);
        damage = bounds;
    }
    Bitmap preview(w, h, w * 4, PixelFormat32bppPARGB,
                   reinterpret_cast<BYTE*>(scaled.data()));
    if (!IsRectEmpty(&damage)) {
        Graphics filter(&preview);
        const float sx = float(w) / width, sy = float(h) / height;
        const int x = int(damage.left * sx) - 2, y = int(damage.top * sy) - 2;
        filter.SetClip(Rect(x, y, int(damage.right * sx) - x + 3,
                                  int(damage.bottom * sy) - y + 3));
        filter.SetCompositingMode(CompositingModeSourceCopy);
        filter.SetInterpolationMode(InterpolationModeHighQualityBilinear);
        filter.SetPixelOffsetMode(PixelOffsetModeHalf);
        filter.DrawImage(&layer, Rect(0, 0, w, h), 0, 0, width, height, UnitPixel);
        damage = {};
    }
    g.DrawImage(&preview, Rect(0, 0, width, height), 0, 0, w, h, UnitPixel);
}

void Ink::paint(Gdiplus::Graphics& g, Gdiplus::RectF dest, bool resizing) {
    if (!width || !height || dest.IsEmptyArea()) return;
    const auto saved = g.Save();
    g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
    g.SetClip(dest, Gdiplus::CombineModeIntersect);
    g.TranslateTransform(dest.X, dest.Y);
    g.ScaleTransform(dest.Width / width, dest.Height / height);
    if (!IsRectEmpty(&bounds)) paintLayer(g,resizing);
    if (snapped.replaces)drawShape(g,snapped);
    else if (active() && pending.shape()) drawShape(g, pending);
    g.Restore(saved);
}
