#include "stitch.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>

#define CHECK(test) do { if (!(test)) throw std::runtime_error(#test); } while (0)

namespace {
using R = StitchResult;

uint32_t color(unsigned x, unsigned y) {
    unsigned v = x * 0x47433e47u + y * 0xeaa17687u;
    v = (v ^ (v >> 16)) * 0x45d9f3bu;
    return 0xff101010u + ((v ^ (v >> 16)) & 0x00dfdfdfu);
}

enum class Pattern { Photo, Text, Periodic };

struct Page {
    int width = 320, height = 240;
    int header = 0, footer = 0, margin = 0;
    Pattern pattern = Pattern::Photo;

    Frame view(int offset, int extra = 0) const {
        const int h = height + extra;
        Frame f{width, h, {}};
        f.pixels.resize(size_t(width) * h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < width; ++x) {
                auto& p = f.pixels[size_t(y)*width + x];
                const int line = y-header+offset;
                if (y < header) p = color(x + 5000, y);
                else if (y >= h-footer) p = color(x + 7000, h-y);
                else if (x < margin || x >= width-margin) p = 0xffe8e8e8;
                else if (pattern == Pattern::Photo) p = color(x, line);
                else if (pattern == Pattern::Periodic) p = color(x, line % 24);
                else {
                    // Sparse, repeated, mostly white text rows. Only the last
                    // few glyphs vary between consecutive lines.
                    p = 0xfff0f0f0;
                    if (line%23 < 7 && x%8 < 6 &&
                        (color(x, line%23 + (x > width/2 ? 71*(line/23) : 0)) & 2))
                        p = 0xff202020;
                }
            }
        }
        return f;
    }
};

void exact(const Page& page, std::initializer_list<int> steps) {
    Stitch s;
    s.start(page.view(0));
    int offset = 0, count = 1;
    CHECK(s.count() == count);
    for (int dy : steps) {
        offset += dy;
        const auto next = page.view(offset);
        CHECK(s.append(next) == R::Added);
        CHECK(s.count() == ++count);
        CHECK(s.image().height == page.height + offset);
        CHECK(s.image().pixels == page.view(0,offset).pixels);
        CHECK(s.append(next) == R::Same && s.count() == count);
    }
    const auto image = s.take();
    CHECK(image.pixels == page.view(0,offset).pixels);
    CHECK(!s.count() && !s.image().pixels.capacity());
}

void noise() {
    const Page page{680,440,38,36,70};
    Stitch s;
    s.start(page.view(0));
    auto jitter = [](Frame& f) {
        for (size_t i=0; i<f.pixels.size(); ++i)
            f.pixels[i] += i%2 ? 0x00020301 : 0x00010203;
        for (int y=115; y<133; ++y)
            for (int x=158; x<172; ++x) f.pixels[size_t(y)*f.width+x] = 0xff010101;
    };
    auto a = page.view(0);
    jitter(a);
    CHECK(s.append(a) == R::Same);
    auto b = page.view(151);
    jitter(b);
    for (int y=88; y<173; ++y)
        for (int x=670; x<680; ++x) b.pixels[size_t(y)*680+x] = 0xff404040;
    CHECK(s.append(b) == R::Added);
    CHECK(s.append(page.view(277)) == R::Added);
    CHECK(s.image().height == page.height + 277);
    CHECK(s.count() == 3);

    auto blank = [](int top) {
        Frame f{320,240,{}};
        f.pixels.resize(320*240,0xffeeeeee);
        for (int y=top; y<top+20; ++y)
            for (int x=120; x<132; ++x) f.pixels[size_t(y)*320+x] = 0xff202020;
        return f;
    };
    s.start(blank(145));
    CHECK(s.append(blank(98)) == R::Same);
    CHECK(s.count() == 1 && s.image().height == 240);
}

void rejected() {
    Stitch s;
    const Page page{280,360,42,35,29};
    CHECK(s.append(page.view(0)) == R::Unmatched);
    s.start(page.view(0));
    CHECK(s.append(page.view(100)) == R::Added);
    const auto saved = s.image();
    CHECK(s.append(page.view(20)) == R::Unmatched);
    CHECK(s.append(page.view(580)) == R::Unmatched);
    CHECK(s.append(Frame{}) == R::Unmatched);
    CHECK(s.append(Page{}.view(160)) == R::Unmatched);
    auto broken = page.view(180);
    broken.pixels.pop_back();
    CHECK(s.append(broken) == R::Unmatched);
    CHECK(s.image().pixels == saved.pixels && s.count() == 2);
    CHECK(s.append(page.view(147)) == R::Added);
    CHECK(s.image().pixels == page.view(0,147).pixels);
    s.reset();
    CHECK(s.count() == 0 && s.image().pixels.capacity() == 0);
    const Page repeat{200,240,0,0,0,Pattern::Periodic};
    s.start(repeat.view(0));
    CHECK(s.append(repeat.view(11)) == R::Unmatched);
    s.start({-1,12,{}});
    CHECK(!s.count());
    s.start({4,30001,{}});
    CHECK(!s.count());
    s.start({1,1,{0xff222222}});
    CHECK(s.append(s.image()) == R::Same);
}

void wide() {
    // Independently generate a sideways page, including fixed left and right rails.
    const auto view=[](int pos,int width) {
        Frame f{width,165,{}};
        for(int y=0;y<f.height;++y)for(int x=0;x<width;++x)
            f.pixels.push_back(color(x<35?x:x>=width-26?9000+width-x:x+pos,y));
        return f;
    };
    Stitch s;
    Frame rows;
    for(int pos:{0,55,127,281}) {
        auto page=view(pos,337);
        transposeFrame(page,rows);
        if(!pos)s.start(rows);
        else CHECK(s.append(rows)==R::Added);
        CHECK(s.append(rows)==R::Same);
        Frame result;
        transposeFrame(s.image(),result);
        CHECK(result.width==337+pos && result.height==165 && result.pixels==view(0,337+pos).pixels);
        Frame strip{165,35,{}};
        strip.pixels.assign(rows.pixels.begin(),rows.pixels.begin()+35*165);
        Frame rest{302,165,{}};
        for(int i=0;i<165;++i)rest.pixels.insert(rest.pixels.end(),page.pixels.begin()+337*i+35,page.pixels.begin()+337*(i+1));
        transposeFrame(rest,strip,35);
        CHECK(strip.pixels==rows.pixels);
    }
    puts("Horizontal stitch, stationary frames, fixed rails and full-screen leading strip: PASS");
}

void limits() {
    Stitch s;
    const Page page{12,29998};
    s.start(page.view(0));
    CHECK(s.append(page.view(3)) == R::Limit);
    CHECK(s.count() == 1 && s.image().height == 29998);
    CHECK(s.append(page.view(2)) == R::Added);
    CHECK(s.count() == 2 && s.image().height == 30000);
}
}

int main() {
    try {
        exact({}, {1,2,7,90,180});
        exact({460,420,48,64,94}, {171,12,231,86});
        exact({300,480,22,17,80,Pattern::Text}, {23,93,167,257});
        exact({9,32}, {2,7,21});
        noise();
        rejected();
        limits();
        wide();
        std::puts("Stitch tests passed.");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Stitch test failed: %s\n", e.what());
        return 1;
    }
}
