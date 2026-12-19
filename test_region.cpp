// Synthetic geometry only. This test never enumerates the user's desktop.
#include "region.h"
#include <cstdio>
#include <stdexcept>

#define CHECK(test) do { if (!(test)) throw std::runtime_error(#test); } while (0)

namespace {
bool equal(RECT a, RECT b) { return EqualRect(&a, &b) != FALSE; }

void testWindows() {
    RegionPicker p;
    p.init({-600,-100,1000,800},
           {{100,80,500,360}, {-100,10,620,455}, {-660,500,-280,900},
            {0,760,1000,800}, {1100,20,1400,60}},
           {{-600,-100,0,700}, {0,0,1000,800}});
    p.hover({50,50});
    CHECK(equal(p.preview(), {0,0,600,800}));
    p.hover({1300,800});
    CHECK(equal(p.preview(), {600,100,1600,900}));
    p.hover({50,750});
    CHECK(equal(p.preview(), {0,600,320,900}));
    p.hover({810,880});
    CHECK(equal(p.preview(), {600,860,1600,900}));
    p.hover({1100,245});
    CHECK(equal(p.preview(), {500,110,1220,555}));
    p.hover({1099,245});
    const RECT front{700,180,1100,460};
    CHECK(equal(p.preview(), front));
    CHECK(!p.locked() && !p.selecting());
    CHECK(p.grip({700,180},1) == HTNOWHERE);
    p.begin({810,245},2);
    CHECK(p.selecting() && !p.locked());
    p.hover({50,50});
    CHECK(p.end({814,243}));
    CHECK(!p.selecting() && p.locked() && equal(p.preview(), front));
    p.hover({50,50});
    CHECK(equal(p.preview(), front));
    p.begin({810,245},1);
    CHECK(!p.selecting()); // The ink tool owns interior drags.
    p.begin({10,10},1);
    CHECK(p.selecting() && !p.locked());
    p.move({250,300});
    CHECK(equal(p.preview(), {10,10,250,300}));
    CHECK(p.cancel());
    CHECK(p.locked() && equal(p.preview(), front));
    CHECK(!p.cancel() && !p.end({0,0}));
    p.reset();
    p.begin({715,200},1);
    p.move({40,45});
    CHECK(p.cancel());
    CHECK(!p.locked() && equal(p.preview(), front));
    p.selectAll();
    CHECK(p.locked() && equal(p.preview(), {0,0,1600,900}));
    p.reset();
    p.hover({715,200});
    CHECK(equal(p.preview(), front));
}

void testGrips() {
    const RECT initial{100,100,500,300};
    struct Test { POINT start; int handle; RECT expected; };
    const Test cases[] = {
        {{100,100}, HTTOPLEFT,     {110,120,500,300}},
        {{300,100}, HTTOP,         {100,120,500,300}},
        {{500,100}, HTTOPRIGHT,    {100,120,510,300}},
        {{100,200}, HTLEFT,        {110,100,500,300}},
        {{500,200}, HTRIGHT,       {100,100,510,300}},
        {{100,300}, HTBOTTOMLEFT,  {110,100,500,320}},
        {{300,300}, HTBOTTOM,      {100,100,500,320}},
        {{500,300}, HTBOTTOMRIGHT, {100,100,510,320}},
        {{180,100}, HTCAPTION,     {110,120,510,320}},
        {{499,240}, HTCAPTION,     {110,120,510,320}},
    };
    RegionPicker p;
    p.init({0,0,1000,800}, {}, {});
    for (const auto& test : cases) {
        p.reset();
        p.begin({100,100},1);
        CHECK(p.end({500,300}));
        const auto a = test.start;
        const POINT b{a.x+10,a.y+20};
        CHECK(p.grip(a,1) == test.handle);
        CHECK(p.grip({103,110},2) == HTTOPLEFT);
        CHECK(p.grip({120,120},1) == HTNOWHERE);
        CHECK(p.grip({900,600},1) == HTNOWHERE);
        p.begin(a,1);
        CHECK(p.selecting() && p.locked());
        p.move(b);
        CHECK(equal(p.preview(), test.expected));
        CHECK(p.cancel() && p.locked() && equal(p.preview(), initial));
        p.begin(a,1);
        CHECK(p.end(b) && equal(p.preview(), test.expected));
    }
}

void testFocusPixel() {
    RegionPicker p;
    auto check = [&](POINT cursor, LONG x, LONG y) {
        const auto pixel = p.focusPixel(cursor);
        CHECK(pixel.x == x && pixel.y == y);
    };
    auto drag = [&](POINT cursor, LONG x, LONG y) {
        p.move(cursor);
        check(cursor, x, y);
    };
    check({12,35},0,0);
    p.init({-100,-100,900,700}, {{0,0,400,200}}, {});
    p.hover({100,100});
    check({100,100},100,100);
    check({-1,805},0,799);
    p.begin({100,100},2);
    drag({97,101},97,101); // A jittering click still follows the pointer.
    CHECK(!p.revealed());
    drag({500,300},499,299);
    drag({50,60},50,60);
    drag({80,300},80,299);
    drag({100,400},100,399);
    drag({100,100},100,100);
    drag({2000,1000},999,799);
    CHECK(p.end({500,300}));
    check({500,300},500,300);

    p.begin({496,297},1);
    drag({506,317},509,319);
    drag({70,60},100,100);
    CHECK(p.cancel());
    p.begin({104,105},1);
    drag({114,125},110,120);
    CHECK(p.cancel());
    p.begin({496,200},1);
    drag({520,214},523,214);
    drag({520,501},523,299);
    CHECK(p.cancel());
    p.begin({300,296},1);
    drag({50,342},100,345);
    CHECK(p.cancel());
    p.begin({200,98},1); // Whole-box move stays with the cursor.
    drag({220,148},220,148);
    CHECK(p.cancel());
}

void testBounds() {
    RegionPicker p;
    p.init({0,0,1000,800}, {}, {});
    p.begin({500,300},1);
    CHECK(p.end({100,100}) && equal(p.preview(), {100,100,500,300}));
    p.begin({200,100},1);
    p.move({-200,-300});
    CHECK(equal(p.preview(), {0,0,400,200}));
    p.move({1300,1200});
    CHECK(equal(p.preview(), {600,600,1000,800}));
    CHECK(p.end({200,100}) && equal(p.preview(), {100,100,500,300}));
    p.begin({98,101},1);
    p.move({101,105});
    CHECK(equal(p.preview(), {103,104,500,300}));
    p.move({600,700});
    CHECK(equal(p.preview(), {499,299,500,300}));
    CHECK(p.end({-500,-500}) && equal(p.preview(), {0,0,500,300}));
    p.begin({500,300},1);
    CHECK(p.end({2000,2000}) && equal(p.preview(), {0,0,1000,800}));
    p.reset();
    p.begin({900,100},1);
    CHECK(p.end({-10,810}) && equal(p.preview(), {0,100,900,800}));
    p.reset();
    p.begin({200,200},1);
    CHECK(p.end({200,300}) && equal(p.preview(), {200,200,201,300}));
    p.reset();
    p.begin({10,10},1);
    CHECK(p.end({10,10}) && equal(p.preview(), {0,0,1000,800}));
    p.init({}, {}, {});
    p.begin({0,0},1);
    CHECK(!p.selecting() && !p.locked());
}
}

int main() {
    try {
        testWindows();
        testGrips();
        testFocusPixel();
        testBounds();
        std::puts("Region selection tests passed.");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Region test failed: %s\n", e.what());
        return 1;
    }
}
