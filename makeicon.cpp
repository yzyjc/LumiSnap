#include "ui.h"
#include <cstdio>
#include <array>

// Produce application + notification icons from the very same vector mark.
#pragma pack(push,2)
struct Entry { BYTE w,h,colors,reserved; WORD planes,bits; DWORD size,offset; };
#pragma pack(pop)
int main() {
    Gdiplus::GdiplusStartupInput opt;
    ULONG_PTR token{};
    if(Gdiplus::GdiplusStartup(&token,&opt,nullptr)!=Gdiplus::Ok) return 1;
    const int dims[]={16,20,24,32,40,48,64,128};
    WORD header[]={0,1,WORD(std::size(dims))};
    std::array<Entry,std::size(dims)> entries{};
    DWORD offset=sizeof(header)+sizeof(entries);
    size_t k=0;
    for(int d:dims) {
        DWORD bytes=sizeof(BITMAPINFOHEADER)+d*(4*d+4*((d+31)/32));
        entries[k++]={BYTE(d),BYTE(d),0,0,1,32,bytes,offset};
        offset+=bytes;
    }
    FILE* out=nullptr;
    if(fopen_s(&out,"LumiSnap.ico","wb")) return 1;
    fwrite(header,sizeof(header),1,out);
    fwrite(entries.data(),sizeof(entries),1,out);
    for(int d:dims) {
        BITMAPINFOHEADER dib{sizeof(BITMAPINFOHEADER),d,d*2,1,32,BI_RGB};
        fwrite(&dib,sizeof(dib),1,out);
        std::vector<uint32_t> pixels(d*d);
        std::vector<ui::Hit> hits;
        {
            Gdiplus::Bitmap map(d,d,d*4,PixelFormat32bppARGB,reinterpret_cast<BYTE*>(pixels.data()));
            Gdiplus::Graphics g(&map);
            ui::Canvas c(g,hits,0,d,d,1);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            c.icon(ui::Glyph::Logo,d/2.f,d/2.f,float(d),0);
        }
        for(int y=d-1;y>=0;--y) fwrite(pixels.data()+d*y,4,d,out);
        std::vector<BYTE> mask(d*4*((d+31)/32));
        fwrite(mask.data(),1,mask.size(),out);
    }
    Gdiplus::GdiplusShutdown(token);
    return ferror(out)||fclose(out);
}
