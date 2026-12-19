#pragma once
#include <windows.h>
#include <vector>

// init takes screen rectangles in physical pixels. All interaction thereafter
// is relative to the captured frame, with exclusive right and bottom edges.
struct RegionPicker {
    void init(RECT virtualDesktop, HWND exclude);
    void init(RECT virtualDesktop, std::vector<RECT> windows, std::vector<RECT> monitors);
    void reset();
    void hover(POINT p);
    void begin(POINT p, float dpi);
    void move(POINT p);
    bool end(POINT p);
    bool cancel();
    void selectAll();
    RECT preview() const { return box; }
    bool selecting() const { return action != HTNOWHERE; }
    bool revealed() const { return fixed || (action==HTCLIENT && dragged); }
    bool locked() const { return fixed; }
    int grip(POINT p, float dpi) const;
    POINT focusPixel(POINT cursor) const;

private:
    std::vector<RECT> targets, displays;
    RECT frame{}, box{}, previous{};
    POINT origin{};
    int action = HTNOWHERE, threshold = 0;
    bool fixed = false, wasFixed = false, dragged = false;
    RECT targetAt(POINT p) const;
};
