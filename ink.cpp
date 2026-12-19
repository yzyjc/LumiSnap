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
    if (s.tool == Tool::Rect) g.DrawRectangle(&pen, r);
    else g.DrawEllipse(&pen, r);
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
    auto& points = pending.points;
    if (pending.shape()) {
        const Point a = points.front();
        if (constrain) {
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

void Ink::commit(Stroke&& s) {
    history.resize(cursor);
    history.push_back(std::move(s));
    ++cursor;
}

void Ink::end() {
    if (!active()) return;
    if (pending.shape()) {
        const auto a = pending.points.front(), b = pending.points.back();
        if (a.x == b.x || a.y == b.y) { cancel(); return; }
        replay(pending);
    }
    commit(std::move(pending));
    pending = {};
}

void Ink::cancel() {
    if (!active()) return;
    if (!pending.shape()) rebuild();
    pending = {};
}

void Ink::replay(const Stroke& s) {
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
            for (auto p : s.points) include(p.x, p.y, p.radius);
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
    for (size_t i = first; i < cursor; ++i) replay(history[i]);
}

void Ink::undo() {
    if (active()) { cancel(); return; }
    if (canUndo()) { --cursor; rebuild(); }
}

void Ink::redo() {
    if (!active() && canRedo()) replay(history[cursor++]);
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
    if (active() && pending.shape()) drawShape(g, pending);
    g.Restore(saved);
}
