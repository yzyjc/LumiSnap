#pragma once
#include "frame.h"

// Synthetic QR targets generated offline with OpenCV QRCodeEncoder. Each
// row starts at its least significant bit, with four quiet modules per side.
template<size_t N>
inline Frame qrTestPattern(const uint64_t (&rows)[N], int scale) {
    if (scale<1 || scale>64) return {};
    const int size=int(N+8)*scale;
    Frame image{size,size,std::vector<uint32_t>(size_t(size)*size,0xffffffffu)};
    for (int y=4*scale;y<size-4*scale;++y)
        for (int x=4*scale;x<size-4*scale;++x)
            if ((rows[y/scale-4] >> (x/scale-4))&1)
                image.pixels[y*size+x]=0xff000000u;
    return image;
}

inline constexpr wchar_t qrFixtureText[]=L"https://example.org/LumiSnap/QR-preview/check-in?ticket=SNAP-2026&section=42";
inline Frame qrFixture(int scale=6) {
    constexpr uint64_t rows[]={
        0x1fcfdde7full, 0x104379141ull, 0x17530825dull, 0x17502a35dull,
        0x1749fb85dull, 0x10546c541ull, 0x1fd55557full, 0x000e14000ull,
        0x0abee2fdfull, 0x1ccffdb8aull, 0x0a631b27dull, 0x045e80f3bull,
        0x03a63bbd7ull, 0x1847fcd19ull, 0x08e158050ull, 0x057398a19ull,
        0x09b8b3e78ull, 0x1a68e4da8ull, 0x0a872a7dcull, 0x04c7d9326ull,
        0x093d7bcfeull, 0x1a4fb49afull, 0x0a233f6e9ull, 0x076318789ull,
        0x11f42a5d7ull, 0x171f90f00ull, 0x0f591e77full, 0x071a41841ull,
        0x1bf4a715dull, 0x0193f4d5dull, 0x0c4e5a75dull, 0x067784141ull,
        0x08fd2f57full
    };
    return qrTestPattern(rows,scale);
}
