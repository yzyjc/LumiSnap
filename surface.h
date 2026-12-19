#pragma once
#include <windows.h>

// Render only on changes, using premultiplied alpha for the rounded edges.
struct Surface {
    HDC dc=CreateCompatibleDC(nullptr);
    HBITMAP dib{};
    HGDIOBJ previous{};
    void* bits{};
    Surface(int w,int h) {
        BITMAPINFO info{};
        auto& b=info.bmiHeader;
        b.biSize=sizeof(b);b.biPlanes=1;b.biBitCount=32;
        b.biWidth=w;b.biHeight=-h;b.biCompression=BI_RGB;
        if(dc)dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if(dib)previous=SelectObject(dc,dib);
    }
    ~Surface() {
        if(previous)SelectObject(dc,previous);
        if(dib)DeleteObject(dib);
        if(dc)DeleteDC(dc);
    }
};
