#pragma once
#include <shlwapi.h>
#include <memory>
#include "frame.h"
#pragma comment(lib,"shlwapi.lib")

// The helper passes an anonymous, inherited mapping. No image paths, global
// clipboard, temporary image files or IPC listener are needed.
inline std::shared_ptr<Frame> readMobilePhoto(HANDLE mapping,unsigned length){
    if(length<4 || length>32*1024*1024)return {};
    auto view=(const BYTE*)MapViewOfFile(mapping,FILE_MAP_READ,0,0,length);
    if(!view)return {};
    IStream* raw=SHCreateMemStream(view,length);
    UnmapViewOfFile(view);
    if(!raw)return {};
    std::unique_ptr<IStream,void(*)(IStream*)> stream(raw,[](IStream* s){s->Release();});
    Gdiplus::Bitmap image(raw);
    if(image.GetLastStatus()!=Gdiplus::Ok || !image.GetWidth() || !image.GetHeight() ||
        uint64_t(image.GetWidth())*image.GetHeight()>64000000)return {};
    const auto size=image.GetPropertyItemSize(PropertyTagOrientation);
    if(size>=sizeof(Gdiplus::PropertyItem) && size<1024){
        alignas(Gdiplus::PropertyItem) BYTE storage[1024];
        auto prop=reinterpret_cast<Gdiplus::PropertyItem*>(storage);
        if(image.GetPropertyItem(PropertyTagOrientation,size,prop)==Gdiplus::Ok && prop->length>=2 && prop->value){
            const WORD rotation=*static_cast<WORD*>(prop->value);
            if(rotation==6)image.RotateFlip(Gdiplus::Rotate90FlipNone);
            if(rotation==3)image.RotateFlip(Gdiplus::Rotate180FlipNone);
            if(rotation==8)image.RotateFlip(Gdiplus::Rotate270FlipNone);
        }
    }
    auto frame=std::make_shared<Frame>();
    int w=frame->width=image.GetWidth(),h=frame->height=image.GetHeight();
    frame->pixels.resize(size_t(w)*h);
    Gdiplus::Bitmap target(w,h,w*4,PixelFormat32bppARGB,(BYTE*)frame->pixels.data());
    Gdiplus::Graphics g(&target);
    if(g.DrawImage(&image,0,0,w,h)!=Gdiplus::Ok)return {};
    return frame;
}
