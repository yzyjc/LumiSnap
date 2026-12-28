#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

enum class Tool { Pen, Line, Rect, Ellipse, Eraser, Triangle, Circle };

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
    bool selected() const { return selection<cursor; }
    void deselect();
    bool pick(Gdiplus::PointF p,float ratio);
    void transform(Gdiplus::PointF p,RECT crop);
    bool finishEdit(bool accept);
    bool deleteSelected();
    void paintSelection(Gdiplus::Graphics& g,Gdiplus::RectF dest,uint32_t color) const;
    void reset(int width, int height);
    void begin(Tool tool, uint32_t argb, float size, float x, float y, float pressure = 1.f);
    void move(float x, float y, float pressure = 1.f, bool constrain = false);
    Tool snapShape(float tolerance=0);
    bool freehand() const { return active() && pending.tool==Tool::Pen; }
    bool fitted() const { return snapped.replaces; }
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
        bool replaces=false;
        float rotation=0;
        std::unique_ptr<Label> label;
        // An edit swaps its saved geometry with the original slot on undo/redo.
        std::unique_ptr<Stroke> alternate;
        size_t target=0;
        bool removed=false;
        bool clears() const { return !alternate && !label && points.empty(); }
        bool shape() const { return tool!=Tool::Pen && tool!=Tool::Eraser; }
    };

    int width = 0, height = 0;
    float diameter = 0;
    Stroke pending,snapped;
    Point fitStart[4]{},pivot{};
    float fitRotation=0,fitTolerance=0;
    void adjustShape(float x,float y);
    std::vector<Stroke> history;
    size_t cursor = 0;
    static constexpr size_t none=size_t(-1);
    size_t selection=none;
    std::unique_ptr<Stroke> original;
    Gdiplus::PointF press{},fixed{};
    float editRatio=1;
    bool resizingObject=false,changed=false;
    static Gdiplus::RectF extent(const Stroke& s);
    static int hitStroke(const Stroke& s,Gdiplus::PointF p,float tolerance);
    void startEdit();
    void swapEdit(Stroke& edit);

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
