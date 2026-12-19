#pragma once
#include "frame.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <new>

namespace cameraZoom {
inline constexpr float maxZoom=4.f;

// This rectangle is also the live preview's source. No per-frame copy is needed.
inline RECT crop(const Frame& image,float zoom) {
    if (image.width<=0 || image.height<=0) return {};
    if (!(zoom>1.f)) return {0,0,image.width,image.height};
    const double scale=std::min(zoom,maxZoom);
    const int w=std::max(1,int(std::lround(image.width/scale)));
    const int h=std::max(1,int(std::lround(image.height/scale)));
    const int x=(image.width-w)/2, y=(image.height-h)/2;
    return {x,y,x+w,y+h};
}

inline std::shared_ptr<const Frame> capture(const std::shared_ptr<const Frame>& image,float zoom) {
    if (!image || image->width<=0 || image->height<=0 ||
        uint64_t(image->width)*image->height!=image->pixels.size()) return {};
    const RECT r=crop(*image,zoom);
    const int w=image->width, h=image->height;
    if (r.right-r.left==w && r.bottom-r.top==h) return image;

    // Map pixel centers into the crop and extend its edge pixels. With 12 bits
    // per axis, the complete bilinear sum fits in 32 bits with one final round.
    constexpr uint32_t unit=1u<<12;
    struct Sample { int a,b; uint32_t t; };
    auto sample=[=](int i,int count,int first,int end) -> Sample {
        const double p=std::clamp(first+(i+.5)*(end-first)/count-.5,double(first),double(end-1));
        const int a=int(p);
        return {a,std::min(a+1,end-1),uint32_t((p-a)*unit+.5)};
    };
    try {
        auto result=std::make_shared<Frame>();
        result->width=w;
        result->height=h;
        result->pixels.resize(image->pixels.size());
        std::vector<Sample> columns(w);
        for (int x=0;x<w;++x) columns[x]=sample(x,w,r.left,r.right);
        for (int y=0;y<h;++y) {
            const auto row=sample(y,h,r.top,r.bottom);
            const auto top=image->pixels.data()+size_t(row.a)*w;
            const auto bottom=image->pixels.data()+size_t(row.b)*w;
            auto out=result->pixels.data()+size_t(y)*w;
            for (auto col:columns) {
                const uint32_t wa=(unit-col.t)*(unit-row.t), wb=col.t*(unit-row.t);
                const uint32_t wc=(unit-col.t)*row.t, wd=col.t*row.t;
                auto channel=[&](int shift) {
                    const uint32_t sum=((top[col.a]>>shift)&255)*wa+((top[col.b]>>shift)&255)*wb+
                        ((bottom[col.a]>>shift)&255)*wc+((bottom[col.b]>>shift)&255)*wd;
                    return (sum+unit*unit/2)/(unit*unit);
                };
                *out++=0xff000000u | (channel(16)<<16) | (channel(8)<<8) | channel(0);
            }
        }
        return result;
    } catch (const std::bad_alloc&) {
        return {};
    }
}
}
