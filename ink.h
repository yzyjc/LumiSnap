#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

enum class Tool { Pen, Rect, Ellipse, Eraser };

// Coordinates and brush diameters are in source pixels. The backdrop never
// enters this class, so erasing and undoing cannot change the original image.
class Ink {
public:
    struct Label {
        std::wstring value;
        Gdiplus::RectF rect;
        float size = 0;
        uint32_t color = 0;
        bool mirrored = false;
    };
    static Label layoutLabel(std::wstring value, uint32_t color, float size,
                             Gdiplus::PointF origin, RECT crop, bool mirrored);
    static void drawLabel(Gdiplus::Graphics& g, const Label& label);
    bool addLabel(Label label);
    void reset(int width, int height);
    void begin(Tool tool, uint32_t argb, float size, float x, float y, float pressure = 1.f);
    void move(float x, float y, float pressure = 1.f, bool constrain = false);
    void end();
    void cancel();
    bool active() const { return !pending.points.empty(); }
    bool canUndo() const { return cursor > 0; }
    bool canRedo() const { return cursor < history.size(); }
    void undo();
    void redo();
    void clear();
    void paint(Gdiplus::Graphics& g, Gdiplus::RectF dest, bool resizing=false);

private:
    struct Point { float x, y, radius; };
    struct Stroke {
        Tool tool = Tool::Pen;
        uint32_t color = 0;
        std::vector<Point> points;
        std::unique_ptr<Label> label;
        bool clears() const { return !label && points.empty(); }
        bool shape() const { return tool == Tool::Rect || tool == Tool::Ellipse; }
    };

    int width = 0, height = 0;
    float diameter = 0;
    Stroke pending;
    std::vector<Stroke> history;
    size_t cursor = 0;

    // One transparent premultiplied BGRA cache for all strokes. Rebuild only
    // when going backwards, and restrict the composited area to ink bounds.
    std::vector<uint32_t> pixels;
    RECT bounds{};
    std::vector<uint32_t> scaled;
    int scaledW = 0, scaledH = 0;
    RECT damage{};
    void include(float x, float y, float radius);
    void paintLayer(Gdiplus::Graphics& g, bool resizing);
    void segment(Point a, Point b, uint32_t color);
    void drawShape(Gdiplus::Graphics& g, const Stroke& s);
    void replay(const Stroke& s);
    void rebuild();
    void commit(Stroke&& s);
};
