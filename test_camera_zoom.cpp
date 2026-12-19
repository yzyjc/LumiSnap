#include "camera_zoom.h"
#include <cassert>
#include <cstdio>
#include <limits>

int main() {
    assert(!cameraZoom::capture(nullptr,2));
    auto image=std::make_shared<Frame>();
    assert(!cameraZoom::capture(image,1));
    image->width=1920;
    image->height=1080;
    assert(!cameraZoom::capture(image,2)); // Truncated sample.
    auto r=cameraZoom::crop(*image,1.5f);
    assert(r.left==320 && r.right==1600 && r.top==180 && r.bottom==900);
    r=cameraZoom::crop(*image,8);
    assert(r.left==720 && r.right==1200 && r.top==405 && r.bottom==675);

    // The dark outer ring must never leak into the enlarged center.
    *image={4,4,std::vector<uint32_t>(16,0xff000000)};
    image->pixels[5]=0xffff0000;
    image->pixels[6]=0xff00ff00;
    image->pixels[9]=0xff0000ff;
    image->pixels[10]=0xffffffff;
    const auto original=image->pixels;
    for (float z:{-1.f,1.f,std::numeric_limits<float>::quiet_NaN()})
        assert(cameraZoom::capture(image,z)==image);
    auto result=cameraZoom::capture(image,2);
    assert(result && result!=image && result->width==4 && result->height==4);
    assert(image->pixels==original);
    const auto& p=result->pixels;
    assert(p.size()==16 && p[0]==original[5] && p[3]==original[6]);
    assert(p[12]==original[9] && p[15]==original[10]);
    assert(p[5]==0xff9f4040 && p[10]==0xff9fbfbf); // Fractional centers on both axes.

    // Odd dimensions, fractional zoom, rotated sensors and one-pixel crops.
    for (int w:{1,3,7,18,31}) for (int h:{1,2,5,8,17}) {
        *image={w,h,std::vector<uint32_t>(w*h)};
        for (int y=0;y<h;++y) for (int x=0;x<w;++x)
            image->pixels[y*w+x]=0xff0000ffu | (x*8u<<16) | (y*12u<<8);
        for (float z:{1.1f,1.75f,2.f,3.6f,cameraZoom::maxZoom}) {
            r=cameraZoom::crop(*image,z);
            assert(r.left>=0 && r.top>=0 && r.right<=w && r.bottom<=h);
            assert(r.right>r.left && r.bottom>r.top);
            assert(std::abs(w-r.left-r.right)<=1 && std::abs(h-r.top-r.bottom)<=1);
            auto zoomed=cameraZoom::capture(image,z);
            assert(zoomed && zoomed->width==w && zoomed->height==h);
            for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
                double sx=r.left+(x+.5)*(r.right-r.left)/w-.5;
                double sy=r.top+(y+.5)*(r.bottom-r.top)/h-.5;
                sx=std::clamp(sx,double(r.left),double(r.right-1));
                sy=std::clamp(sy,double(r.top),double(r.bottom-1));
                uint32_t pixel=zoomed->pixels[y*w+x];
                assert((pixel&0xff0000ffu)==0xff0000ffu);
                assert(std::abs(((pixel>>16)&255)-8*sx)<.51);
                assert(std::abs(((pixel>>8)&255)-12*sy)<.51);
            }
        }
    }
    puts("PASS / digital zoom framing, pixel centers, bilinear colors, edge clamps and invalid inputs");
}
