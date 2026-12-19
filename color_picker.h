#pragma once
#include "ui.h"

struct ColorPicker {
    enum Id { Plane=80, Hue, Hex, R, G, B, Original, Cancel, Accept, Close, Sample };
    HWND edit[4]{};
    RECT bounds[4]{};
    HFONT font{};
    int fontHeight=0;
    ui::Color original=0, color=0;
    float hue=0,saturation=0,value=0;
    ui::Box plane{},strip{};
    int invalid=-1;
    bool syncing=false;
    bool forTheme=false;
    bool active() const { return edit[0]!=nullptr; }
};
