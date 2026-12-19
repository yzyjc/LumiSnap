#pragma once
#include "ui.h"

// GDI+ must be running. The caller owns the returned handle and must
// call DestroyIcon once all window and tray references have been replaced.
inline HICON makeThemeIcon(ui::Color accent, int pixels) {
    if (pixels<=0) return nullptr;
    Gdiplus::Bitmap bitmap(pixels,pixels,PixelFormat32bppARGB);
    if (bitmap.GetLastStatus()!=Gdiplus::Ok) return nullptr;
    {
        Gdiplus::Graphics g(&bitmap);
        if (g.Clear(Gdiplus::Color(0u))!=Gdiplus::Ok) return nullptr;
        std::vector<ui::Hit> hits;
        ui::Canvas c(g,hits,0,pixels,pixels,1.f);
        c.theme=ui::themeFor(accent);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        c.icon(ui::Glyph::Logo,pixels/2.f,pixels/2.f,float(pixels),accent);
        if (g.GetLastStatus()!=Gdiplus::Ok) return nullptr;
    }
    HICON icon=nullptr;
    return bitmap.GetHICON(&icon)==Gdiplus::Ok ? icon : nullptr;
}
