#pragma once
#include "ui.h"

namespace ui {
inline constexpr float textSizes[]{20.f,32.f,48.f};
}

struct TextInput {
    HWND edit{};
    HFONT font{};
    int fontHeight=0;
    bool composing=false;
    ui::Pt origin{};
    ui::Box panel{};
    RECT bounds{};
    bool active() const { return edit!=nullptr; }
};
